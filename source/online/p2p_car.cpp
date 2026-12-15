#include "shared.h"
#include "p2p_car.h"
#include "p2p_replication_stats.h"

#include "ai/ai_oriented_box.h"
#include "ai/ai_pool.h"
#include "core/maths_helper.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "game/avatar/avatar_configuration.h"
#include "game/scenaric/avatar_manager.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/vehicle/car_desc.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_car_state.h"
#include "game/vehicle/vehicle_base.h"
#include "game/vehicle/vehicle_car.h"
#include "online/gs_online.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_rpc.h"
#include "online/p2p_game_service.h"
#include "physics/gs_physics.h"
#include "player_data/gs_playerdata.h"

#include <algorithm>

static constexpr int32_t kBikeClotheSet = 1;
static constexpr uint32_t kDefaultCarNameHashcode = 0x35ed5fa;
static constexpr float kGhostPhantomDuration = 2.0f;
static constexpr float kNearBandSq = 40000.0f;           // DAT_f41c78
static constexpr float kCorrectionTooFarSq = 2500.0f;    // DAT_f41c5c
static constexpr float kExtrapolateMinSpeedSq = 4.0f;    // DAT_f418d4
static constexpr float kLatencySpeedClamp = 25.0f;       // DAT_f41834
static constexpr float kLatencySpeedFade = 0.04f;        // DAT_f41980
static constexpr float kLatencyRttScale = -500.0f;       // DAT_f420ac
static constexpr float kLinearCorrectionMinError = 0.3f; // DAT_f416bc
static constexpr uint32_t kMaxTransitLeadMs = 1000u;     // OTDU_ADDITION
static constexpr uint32_t kHonkIntervalMs = 150u;
static constexpr uint32_t kLightsResendIntervalMs = 2000u; // OTDU_ADDITION
static constexpr int32_t kCorrectionPatternLength = 10;
static constexpr float kMinimalUpdateIntervalS = 0.15f;
static constexpr float kWheelingToRad = 0.01745329238f;    // DAT_f41864
static constexpr float kWheelingToDeg = 57.2957763671875f; // DAT_f41b0c
static constexpr float kWheelingNew = 0.5f;                // DAT_f41674
static constexpr float kWheelingPrev = 0.35f;              // DAT_f419fc
static constexpr float kWheelingPrev2 = 0.15f;             // DAT_f41af8

static inline float GetNetTimeSeconds() {
    // FUN_00417040
    return float( gpCP2PGameService->getNetTimeMs() ) * 0.001f;
}

static inline Eigen::Vector4f GetRow( const Matrix4x4f_t &matrix,
                                      const int32_t row ) {
    return matrix.row( row ).transpose();
}

static inline float
GetDistanceToShiftOrigin( const Eigen::Vector4f &position ) {
    return ( position - GSPhysics::GetShiftOrigin() ).head<3>().norm();
}

static inline bool IsCorrectionTooFar( const Eigen::Vector4f &from,
                                       const Eigen::Vector4f &to ) {
    // FUN_0086a1b0
    return ( from - to ).squaredNorm() > kCorrectionTooFarSq;
}

static inline uint8_t EncodeInputCode( const float value ) {
    if ( value == 0.0f ) {
        return 0;
    }
    if ( value == 1.0f ) {
        return 1;
    }
    if ( value == -1.0f ) {
        return 3;
    }
    return 2;
}

static inline float DecodeInputCode( const uint8_t code, edStore &in ) {
    switch ( code & 3 ) {
    case 0:
        return 0.0f;
    case 1:
        return 1.0f;
    case 3:
        return -1.0f;
    default:
        return in.readFloat();
    }
}

static inline void WriteVector3( edStore &out, const Eigen::Vector4f &value ) {
    // FUN_0040a950
    out.writeFloat( value.x() );
    out.writeFloat( value.y() );
    out.writeFloat( value.z() );
}

static inline Eigen::Vector4f ReadVector3( edStore &in, const float w ) {
    const float x = in.readFloat();
    const float y = in.readFloat();
    const float z = in.readFloat();
    return Eigen::Vector4f( x, y, z, w );
}

static inline Matrix4x4f_t
MakeRotationEulerXYZ( const float x, const float y, const float z ) {
    // FUN_00503c80
    Matrix4x4f_t matrix = Matrix4x4f_t::Identity();
    MatrixRotateX( matrix, x );
    MatrixRotateY( matrix, y );
    MatrixRotateZ( matrix, z );
    return matrix;
}

static void ClampRemoteToStreaming( PhysicsVehicle &vehicle,
                                    const Eigen::Vector4f &position,
                                    const uint8_t flags ) {
    // FUN_00869c80
    if ( GetDistanceToShiftOrigin( position ) >
         CP2PCar::kPhysicsActiveRadius ) {
        if ( vehicle.getPhantomMode() != 1 ) {
            vehicle.requestPhantomMode( 1, kGhostPhantomDuration );
        }
        vehicle.setPostponedPause( 1 );
    }
    if ( ( flags & CSF_Paused ) != 0 && !vehicle.isPaused() ) {
        vehicle.setPostponedPause( 1 );
    }
}

static float GetCorrectionGain( const float error ) {
    // FUN_00852510
    if ( error < 2.2f ) {
        return 1.0f;
    }
    if ( error < 5.5f ) {
        return 0.9f;
    }
    if ( error < 7.0f ) {
        return 0.8f;
    }
    if ( error < 10.0f ) {
        return 0.7f;
    }
    return 0.5f;
}

uint8_t BuildCarStateFlags( CarState &car ) {
    // FUN_004180a0
    uint8_t flags = 0;
    PhysicsVehicle *pVehicle = car.getPhysicsVehicle();
    if ( pVehicle != nullptr && pVehicle->isSimulated() ) {
        if ( pVehicle->isPaused() ) {
            flags |= CSF_Paused;
        }
        if ( pVehicle->getPhantomMode() == 5 ) {
            flags |= CSF_PermanentGhost;
        }
        if ( pVehicle->getPhantomMode() == 2 ) {
            flags |= CSF_Ghost;
        }
        if ( pVehicle->isAutomaticGearbox() ) {
            flags |= CSF_Automatic;
        }
    }
    VehicleBase *pDisplay = car.getVehicleInstance();
    if ( pDisplay != nullptr && pDisplay->shouldDraw() ) {
        flags |= CSF_Displayed;
    }
    if ( gpCP2PGameService->getQoSConfig().CorrectionActive != 0 ) {
        flags |= CSF_CorrectionActive;
    }
    return flags;
}

void ClearReplicatedLeanWheeling( PhysicsVehicle &vehicle,
                                  P2PCarStateBlock &state ) {
    vehicle.setLean( 0.0f );
    vehicle.resetWheelieDisplay();
    state.clearWheeling();
}

void P2PCarStateBlock::buildFromPhysics( const PhysicsVehicle &vehicle ) {
    // FUN_0086b170
    Pose = vehicle.getChassisWorldMatrix();
    LinearVelocity = vehicle.getChassisVelocity();
    AngularVelocity = vehicle.getChassisAngularVelocity();
    const ReplayDriving driving = vehicle.captureReplayDriving();
    Accel = driving.Accelerate;
    Brake = driving.Brake;
    Handbrake = driving.Handbrake;
    Steer = driving.Steer;
    Clutch = driving.Clutch;
    Gear = vehicle.getRawCurrentGear();
    Lean = driving.Lean;
    Wheeling = vehicle.getDisplayPitch();
}

void P2PCarStateBlock::write( edStore &out ) const {
    // FUN_0086b650
    WriteVector3( out, GetRow( Pose, 3 ) );
    float eulerX = 0.0f;
    float eulerY = 0.0f;
    float eulerZ = 0.0f;
    ExtractEulerAnglesXYZ( Pose, eulerX, eulerY, eulerZ );
    out.writeFloat( eulerX );
    out.writeFloat( eulerY );
    out.writeFloat( eulerZ );
    WriteVector3( out, AngularVelocity );
    WriteVector3( out, LinearVelocity );

    const float inputs[4] = { Accel, Brake, Handbrake, Steer };
    uint8_t codes = 0;
    for ( int32_t i = 0; i < 4; i++ ) {
        codes |= uint8_t( EncodeInputCode( inputs[i] ) << ( i * 2 ) );
    }
    out.writeByte( codes );
    for ( const float value : inputs ) {
        if ( EncodeInputCode( value ) == 2 ) {
            out.writeFloat( value );
        }
    }

    const uint8_t clutchCode = EncodeInputCode( Clutch );
    const uint8_t leanCode = EncodeInputCode( Lean );
    out.writeByte( uint8_t( Gear << 4 ) | clutchCode |
                   uint8_t( leanCode << 2 ) );
    if ( clutchCode == 2 ) {
        out.writeFloat( Clutch );
    }
    if ( leanCode == 2 ) {
        out.writeFloat( Lean );
    }
    out.writeUShort(
        uint16_t( int16_t( int32_t( Wheeling * kWheelingToDeg ) ) ) );
}

void P2PCarStateBlock::read( edStore &in ) {
    // FUN_0086b230
    const Eigen::Vector4f position = ReadVector3( in, 1.0f );
    const float eulerX = in.readFloat();
    const float eulerY = in.readFloat();
    const float eulerZ = in.readFloat();
    const Eigen::Vector4f angular = ReadVector3( in, 0.0f );
    const Eigen::Vector4f linear = ReadVector3( in, 0.0f );

    const uint8_t codesA = in.readByte();
    Accel = DecodeInputCode( codesA, in );
    Brake = DecodeInputCode( codesA >> 2, in );
    Handbrake = DecodeInputCode( codesA >> 4, in );
    Steer = DecodeInputCode( codesA >> 6, in );
    const uint8_t codesB = in.readByte();
    Clutch = DecodeInputCode( codesB, in );
    Lean = DecodeInputCode( codesB >> 2, in );
    Gear = codesB >> 4;

    Pose = MakeRotationEulerXYZ( eulerX, eulerY, eulerZ );
    Pose.row( 3 ) = position.transpose();
    AngularVelocity = angular;
    LinearVelocity = linear;

    const float raw = float( in.readShort() ) * kWheelingToRad;
    WheelingHistory[0] = WheelingHistory[1];
    WheelingHistory[1] = WheelingHistory[2];
    WheelingHistory[2] = raw;
    Wheeling = raw * kWheelingNew + WheelingHistory[0] * kWheelingPrev2 +
               WheelingHistory[1] * kWheelingPrev;
}

float P2PTransitTracker::addSample( const int32_t sampleMs,
                                    const uint32_t nowMs ) {
    if ( !bValid ) {
        CurrentMinMs = sampleMs;
        PreviousMinMs = sampleMs;
        BucketStartMs = nowMs;
        AverageLateMs = 0.0f;
        bValid = true;
    }
    if ( nowMs - BucketStartMs >= kBucketLengthMs ) {
        PreviousMinMs = CurrentMinMs;
        CurrentMinMs = sampleMs;
        BucketStartMs = nowMs;
    }
    CurrentMinMs = std::min( CurrentMinMs, sampleMs );
    const float lateMs =
        float( sampleMs - std::min( CurrentMinMs, PreviousMinMs ) );
    const float relativeLateMs = lateMs - AverageLateMs;
    AverageLateMs += relativeLateMs * kAverageWeight;
    return relativeLateMs;
}

void P2PMailbox::store( const edStore &message, const uint32_t nowMs ) {
    // FUN_00853a60
    Size = std::min( message.getWrittenSize(), kCapacity );
    memcpy( Buffer.data(), message.getBuffer(), Size );
    ArrivalMs = nowMs;
}

void P2PPositionHistory::push( const Eigen::Vector4f &position,
                               const uint32_t nowMs ) {
    // FUN_00868f50
    Index = ( Index + 1 ) % kNumSamples;
    Positions[Index] = position;
    Times[Index] = float( nowMs ) * 0.001f;
    Count = std::min( Count + 1, kNumSamples );
}

static FILE *gpFilterLog = nullptr; // DAT_010e75ec

static FILE *GetFilterLog() {
    if ( gpFilterLog == nullptr ) {
        gpFilterLog = fopen( "filterlog.txt", "wt" );
    }
    return gpFilterLog;
}

void P2PPositionHistory::fit() {
    // FUN_008692e0
    static constexpr double kInvNumSamples = 1.0 / 30.0; // DAT_00f419e8

    double t1 = 0.0;
    double t2 = 0.0;
    double t3 = 0.0;
    double t4 = 0.0;
    double x0 = 0.0;
    double x1 = 0.0;
    double x2 = 0.0;
    double z0 = 0.0;
    double z1 = 0.0;
    double z2 = 0.0;
    for ( int32_t i = 0; i < kNumSamples; i++ ) {
        const double t = double( Times[i] );
        const double x = double( Positions[i].x() );
        const double z = double( Positions[i].z() );
        t1 += t;
        t2 += t * t;
        t3 += t * t * t;
        t4 += t * t * t * t;
        x0 += x;
        x1 += x * t;
        x2 += x * t * t;
        z0 += z;
        z1 += z * t;
        z2 += z * t * t;
    }
    t1 *= kInvNumSamples;
    t2 *= kInvNumSamples;
    t3 *= kInvNumSamples;
    t4 *= kInvNumSamples;
    x0 *= kInvNumSamples;
    x1 *= kInvNumSamples;
    x2 *= kInvNumSamples;
    z0 *= kInvNumSamples;
    z1 *= kInvNumSamples;
    z2 *= kInvNumSamples;

    const double c00 = t4 * t2 - t3 * t3;
    const double c01 = t3 * t2 - t4 * t1;
    const double c02 = t3 * t1 - t2 * t2;
    const double c11 = t4 - t2 * t2;
    const double c12 = t2 * t1 - t3;
    const double c22 = t2 - t1 * t1;
    const double invDeterminant = 1.0 / ( c01 * t1 + c02 * t2 + c00 );
    FitX[0] = ( c00 * x0 + c01 * x1 + c02 * x2 ) * invDeterminant;
    FitX[1] = ( c01 * x0 + c11 * x1 + c12 * x2 ) * invDeterminant;
    FitX[2] = ( c02 * x0 + c12 * x1 + c22 * x2 ) * invDeterminant;
    FitZ[0] = ( c00 * z0 + c01 * z1 + c02 * z2 ) * invDeterminant;
    FitZ[1] = ( c01 * z0 + c11 * z1 + c12 * z2 ) * invDeterminant;
    FitZ[2] = ( c02 * z0 + c12 * z1 + c22 * z2 ) * invDeterminant;

    if ( gpCP2PGameService->getQoSConfig().DebugMode != 1 ) {
        return;
    }
    FILE *pLog = GetFilterLog();
    if ( pLog == nullptr ) {
        return;
    }
    fprintf( pLog, "Parameters = %f %f %f %f %f %f %f\n",
             double( float( uint32_t( MonotonicToMs( GetTimeMonotonic() ) ) ) *
                     0.001f ),
             FitX[0], FitX[1], FitX[2], FitZ[0], FitZ[1], FitZ[2] );
    for ( int32_t i = 0; i < kNumSamples; i++ ) {
        fprintf( pLog, "   %d %f %f %f\n", i, double( Times[i] ),
                 double( Positions[i].x() ), double( Positions[i].z() ) );
    }
}

const Eigen::Vector4f &P2PPositionHistory::evaluateFit( const uint32_t nowMs ) {
    // FUN_0086a2d0
    static constexpr uint32_t kRefitIntervalMs = 500u;

    if ( Count < kNumSamples ) {
        return Positions[Index];
    }
    LastSampleMs = std::max( LastSampleMs, nowMs );
    if ( LastFitMs + kRefitIntervalMs < LastSampleMs ) {
        LastFitMs = LastSampleMs;
        fit();
    }

    const float t = float( LastSampleMs ) * 0.001f;
    FitOutput.x() =
        ( t * float( FitX[2] ) + float( FitX[1] ) ) * t + float( FitX[0] );
    FitOutput.y() = Positions[Index].y();
    FitOutput.z() =
        ( t * float( FitZ[2] ) + float( FitZ[1] ) ) * t + float( FitZ[0] );
    if ( gpCP2PGameService->getQoSConfig().DebugMode == 1 ) {
        FILE *pLog = GetFilterLog();
        if ( pLog != nullptr ) {
            const Eigen::Vector4f &latest = Positions[Index];
            fprintf( pLog, "In/Out = %f %f %f %f %f \n", double( t ),
                     double( latest.x() ), double( latest.z() ),
                     double( FitOutput.x() ), double( FitOutput.z() ) );
        }
    }
    return FitOutput;
}

const Eigen::Vector4f &P2PPositionHistory::sample( const uint32_t nowMs ) {
    // FUN_0086b140
    evaluateFit( nowMs );

    // FUN_0086a420
    const Eigen::Vector4f &latest = Positions[Index];
    const Eigen::Vector4f delta = latest - Output;
    const float range = gpCP2PGameService->getQoSConfig().CorrectionRange;
    if ( delta.squaredNorm() >= range * range ) {
        Output = latest - delta / delta.norm() * range;
    }
    return Output;
}

bool P2PCorrectionRecord::startLinear( const Eigen::Vector4f &from,
                                       const Eigen::Vector4f &to,
                                       const float duration ) {
    // FUN_0086b070
    if ( IsCorrectionTooFar( from, to ) ) {
        Time = -1.0f;
        return false;
    }
    From = from;
    Delta = to - from;
    Delta.w() = 1.0f;
    To = to;
    Time = 0.0f;
    Duration = duration;
    return true;
}

bool P2PCorrectionRecord::startHermite( const Eigen::Vector4f &from,
                                        const Eigen::Vector4f &to,
                                        const Eigen::Vector4f &fromVelocity,
                                        const Eigen::Vector4f &toVelocity,
                                        const Eigen::Quaternionf &fromRotation,
                                        const Eigen::Quaternionf &toRotation,
                                        const float duration ) {
    // FUN_0086c480
    if ( !startHermitePosition( from, to, fromVelocity, toVelocity,
                                duration ) ) {
        return false;
    }
    RotationFrom = fromRotation;
    RotationTo = toRotation;
    return true;
}

bool P2PCorrectionRecord::startHermitePosition(
    const Eigen::Vector4f &from,
    const Eigen::Vector4f &to,
    const Eigen::Vector4f &fromVelocity,
    const Eigen::Vector4f &toVelocity,
    const float duration ) {
    // FUN_0086ae60
    if ( IsCorrectionTooFar( from, to ) ) {
        Time = -1.0f;
        return false;
    }

    Offset = Eigen::Vector4f::Zero();
    From = from;
    To = to;
    VelocityFrom = fromVelocity;
    VelocityTo = toVelocity;
    const float duration2 = duration * duration;
    const float duration3 = duration2 * duration;
    const float deltaX = -( to.x() - from.x() );
    const float deltaZ = -( to.z() - from.z() );
    HermiteX[0] =
        ( ( fromVelocity.x() + toVelocity.x() ) * duration + deltaX * 2.0f ) *
        ( 1.0f / duration3 );
    HermiteX[1] = ( ( fromVelocity.x() * 2.0f + toVelocity.x() ) * duration +
                    deltaX * 3.0f ) *
                  ( -1.0f / duration2 );
    HermiteX[2] = fromVelocity.x();
    HermiteX[3] = 0.0f;
    HermiteZ[0] =
        ( ( fromVelocity.z() + toVelocity.z() ) * duration + deltaZ * 2.0f ) *
        ( 1.0f / duration3 );
    HermiteZ[1] = ( ( fromVelocity.z() * 2.0f + toVelocity.z() ) * duration +
                    deltaZ * 3.0f ) *
                  ( -1.0f / duration2 );
    HermiteZ[2] = fromVelocity.z();
    HermiteZ[3] = 0.0f;
    Time = 0.0f;
    Duration = duration;
    return true;
}

const Eigen::Vector4f *
P2PCorrectionRecord::advanceLinear( const Eigen::Vector4f &input,
                                    const float deltaTime ) {
    // FUN_00869220
    if ( Time < 0.0f ) {
        return &input;
    }
    if ( Time >= Duration ) {
        Time = -1.0f;
        return &input;
    }
    const float ratio = Time / Duration;
    Output = From + Delta * ratio;
    Output.w() = 1.0f;
    Time += deltaTime;
    return &Output;
}

const Eigen::Vector4f *
P2PCorrectionRecord::advanceHermite( const Eigen::Vector4f &input,
                                     const float deltaTime ) {
    // FUN_00869fc0
    if ( Time < 0.0f ) {
        return &input;
    }
    if ( Time >= Duration ) {
        Time = -1.0f;
        return &input;
    }
    const float t = Time;
    const float ratio = Time / Duration;
    Output.x() = ( ( HermiteX[0] * t + HermiteX[1] ) * t + HermiteX[2] ) * t +
                 HermiteX[3] + From.x();
    Output.y() = input.y();
    Output.z() = ( ( HermiteZ[0] * t + HermiteZ[1] ) * t + HermiteZ[2] ) * t +
                 HermiteZ[3] + From.z();
    Output += Offset * ratio;
    Output.w() = 1.0f;
    Time += deltaTime;
    return &Output;
}

void P2PCorrectionRecord::advanceSlerp() {
    // FUN_00869f40
    if ( Time < 0.0f ) {
        return;
    }
    if ( Time >= Duration ) {
        Time = -1.0f;
        return;
    }
    RotationOutput =
        SlerpNoFlip( RotationFrom, RotationTo, Time / Duration ).normalized();
}

void P2PCorrectionRecord::advanceVelocity() {
    // FUN_00869180
    if ( Time < 0.0f ) {
        return;
    }
    if ( Time >= Duration ) {
        Time = -1.0f;
        return;
    }
    const float ratio = Time / Duration;
    VelocityOutput = VelocityFrom + ( VelocityTo - VelocityFrom ) * ratio;
}

int32_t P2PPoseRing::pickSlot() const {
    // FUN_00868e50
    int32_t best = 0;
    for ( int32_t i = 0; i < kNumEntries; i++ ) {
        if ( Entries[i].bInvalid ) {
            return i;
        }
        if ( Entries[i].TimeMs < QueryTimeMs &&
             Entries[i].TimeMs < Entries[best].TimeMs ) {
            best = i;
        }
    }
    return best;
}

void P2PPoseRing::push( const Eigen::Vector4f &position,
                        const Eigen::Vector4f &velocity,
                        const uint32_t timeMs ) {
    // FUN_008690c0
    Entry &entry = Entries[pickSlot()];
    entry.bInvalid = false;
    entry.Position = position;
    entry.Velocity = velocity;
    entry.TimeMs = timeMs;
}

bool P2PPoseRing::clampToCurrent( const Eigen::Vector4f &current ) {
    // FUN_00869d60
    const float range = gpCP2PGameService->getQoSConfig().CorrectionRange;
    const Eigen::Vector4f delta = current - Output;
    if ( delta.squaredNorm() >= range * range ) {
        Output = current - delta / delta.norm();
    }
    return ( current - Output ).squaredNorm() < 4.0f * range * range;
}

const Eigen::Vector4f &P2PPoseRing::sample( const Eigen::Vector4f &current,
                                            const uint32_t timeMs ) {
    // FUN_0086a960
    QueryTimeMs = timeMs;
    bValid = false;
    Output = Eigen::Vector4f::UnitW();

    const Entry *pBefore = nullptr;
    const Entry *pAfter = nullptr;
    for ( const Entry &entry : Entries ) {
        if ( entry.bInvalid ) {
            continue;
        }
        if ( entry.TimeMs <= timeMs ) {
            if ( pBefore == nullptr || entry.TimeMs > pBefore->TimeMs ) {
                pBefore = &entry;
            }
        } else if ( pAfter == nullptr || entry.TimeMs < pAfter->TimeMs ) {
            pAfter = &entry;
        }
    }

    if ( pBefore != nullptr && pAfter != nullptr ) {
        const float ratio = float( timeMs - pBefore->TimeMs ) /
                            float( pAfter->TimeMs - pBefore->TimeMs );
        Output =
            pBefore->Position * ( 1.0f - ratio ) + pAfter->Position * ratio;
    } else if ( pBefore != nullptr || pAfter != nullptr ) {
        const Entry &entry = ( pAfter != nullptr ) ? *pAfter : *pBefore;
        Output = entry.Position + entry.Velocity * 0.001f *
                                      float( int32_t( timeMs - entry.TimeMs ) );
    } else {
        return Output;
    }

    bValid = clampToCurrent( current );
    Output.y() = current.y();
    return Output;
}

void GhostMode::setGhost( const bool bValue ) {
    // FUN_00864780
    bGhost = bValue;
    bChanging = false;
    CurTransparency = bValue ? MaxTransparency : 0u;
}

void GhostMode::startGhost() {
    // FUN_00864800
    const bool bWasGhost = bGhost;
    bGhost = true;
    if ( !bWasGhost && bChanging ) {
        Progress = 1.0f - Progress;
        StartTime = CP2PGameService::GetTimeMs() -
                    uint32_t( float( TransitionLength ) * Progress );
        return;
    }

    Progress = 0.0f;
    bChanging = true;
    StartTime = CP2PGameService::GetTimeMs();
}

void GhostMode::stopGhost() {
    // FUN_008647a0
    if ( !bGhost ) {
        return;
    }

    bGhost = false;
    if ( !bChanging ) {
        bChanging = true;
        Progress = 0.0f;
        StartTime = CP2PGameService::GetTimeMs();
        return;
    }

    Progress = 1.0f - Progress;
    StartTime = CP2PGameService::GetTimeMs() -
                uint32_t( float( TransitionLength ) * Progress );
}

void GhostMode::refresh() {
    // FUN_00864690
    if ( !bChanging ) {
        return;
    }

    if ( TransitionLength == 0u ) {
        bChanging = false;
        CurTransparency = bGhost ? MaxTransparency : 0u;
        return;
    }

    const float elapsed = float( CP2PGameService::GetTimeMs() - StartTime );
    Progress = std::min( elapsed / float( TransitionLength ), 1.0f );

    const uint8_t faded = uint8_t( float( MaxTransparency ) * Progress );
    CurTransparency = bGhost ? faded : uint8_t( MaxTransparency - faded );
    bChanging = Progress < 1.0f;
}

CP2PCar::CP2PCar()
    : pOwner( nullptr ),
      transformMatrix( Matrix4x4f_t::Identity() ),
      windowsState( 1 ),
      state( S_Unused ),
      dbCarID( -1 ),
      dbTireID( -1 ),
      paintIndex( -1 ),
      rimID( -1 ),
      interiorID( -1 ),
      deluxePaintType( 0 ),
      deluxeColors{},
      packHashcode( ~0ull ),
      bHonking( false ),
      honkEndTime( 0u ),
      avatarDesc(),
      pAvatarDescBuffer{},
      bHasAvatar( false ),
      timelineMs( 0ull ),
      timelineRemainderMs( 0.0f ),
      bKnownCar( true ),
      pCar( nullptr ),
      pResource( nullptr ),
      ghost(),
      carStateFlags( 0 ),
      pCarName{},
      pCarGroup{},
      packLevel( 0 ),
      poseSnapshot( Matrix4x4f_t::Identity() ),
      bPhysicsEnabled( false ),
      distantCarVisibility{},
      bBudgetDeferred( false ) {
    // FUN_00864970
    avatarDesc.bindExternalBuffer( pAvatarDescBuffer, kAvatarDescBufferSize );
}

void CP2PCar::setCarName( const char *pName ) {
    // FUN_00418270
    strncpy( pCarName, pName, kCarNameLength );
    pCarName[kCarNameLength - 1] = '\0';
}

void CP2PCar::setCarGroup( const char *pGroup ) {
    // FUN_00418290
    strncpy( pCarGroup, pGroup, kCarGroupLength );
    pCarGroup[kCarGroupLength - 1] = '\0';
}

bool CP2PCar::getDistantCarVisibility( const int32_t id,
                                       float &outValue ) const {
    // FUN_00864430
    for ( const DistantCarVisibility &entry : distantCarVisibility ) {
        if ( entry.bValid && entry.ID == id ) {
            outValue = entry.Value;
            return true;
        }
    }
    return false;
}

void CP2PCar::setDistantCarVisibility( const int32_t id, const float value ) {
    // FUN_00864470
    for ( DistantCarVisibility &entry : distantCarVisibility ) {
        if ( entry.bValid && entry.ID == id ) {
            entry.Value = value;
            return;
        }
    }
    for ( DistantCarVisibility &entry : distantCarVisibility ) {
        if ( !entry.bValid ) {
            entry.bValid = true;
            entry.Value = value;
            entry.ID = id;
            return;
        }
    }

    int32_t leastVisible = -1;
    for ( int32_t i = 0; i < kNumDistantCars; i++ ) {
        const DistantCarVisibility &entry = distantCarVisibility[i];
        if ( entry.bValid &&
             ( leastVisible == -1 ||
               distantCarVisibility[leastVisible].Value > entry.Value ) ) {
            leastVisible = i;
        }
    }
    if ( leastVisible >= 0 &&
         value > distantCarVisibility[leastVisible].Value ) {
        distantCarVisibility[leastVisible].Value = value;
        distantCarVisibility[leastVisible].ID = id;
    }
}

void CP2PCar::readDistantCarVisibility( edStore &message ) {
    // FUN_008648d0
    for ( DistantCarVisibility &entry : distantCarVisibility ) {
        const uint8_t bValid = message.readByte();
        entry.ID = static_cast<int32_t>( message.readUInteger() );
        entry.Value = message.readFloat();
        entry.bValid = bValid != 0;
    }
}

void CP2PCar::writeDistantCarVisibility( edStore &message ) const {
    // FUN_00864910
    for ( const DistantCarVisibility &entry : distantCarVisibility ) {
        message.writeByte( entry.bValid ? 1 : 0 );
        message.writeInteger( entry.ID );
        message.writeFloat( entry.Value );
    }
}

bool CP2PCar::asyncInstallCar( const int32_t carID,
                               const int32_t tireID,
                               const int32_t paint,
                               const int32_t rim,
                               const int32_t interior,
                               const uint8_t paintType,
                               const ColorRGBA &mainColor,
                               const ColorRGBA &logoColor,
                               const ColorRGBA &secondColor,
                               const ColorRGBA &secondColor2,
                               const Matrix4x4f_t &transform,
                               const uint64_t hashcode ) {
    // FUN_00864c70
    const int32_t playerIndex = pOwner->getSlotIndex();
    gpCP2PGameService->resetCorrection( playerIndex );
    OTDU_LOG_DEBUG( "at %.3f in CP2PCar::AsyncInstallcar idCar %d name %s for "
                    "player %d pack_hcode=%llu\n",
                    GetNetTimeSeconds(), carID, pOwner->getName(), playerIndex,
                    static_cast<unsigned long long>( hashcode ) );

    if ( state == S_Loading ) {
        state = S_WaitingForUnload;
    }

    if ( !gpCP2PGameService->isRemoteCarInstallAllowed() ) {
        OTDU_LOG_DEBUG( "CP2PCar::AsyncInstallcar() => Not installed because "
                        "install of remote cars forbidden\n" );
        return false;
    }

    const bool bDeferred =
        !pOwner->isLocal() &&
        playerIndex != gpCP2PGameService->getLocalPlayerIndex() &&
        state != S_WaitingForUnload && pCar == nullptr &&
        !gpCP2PGameService->hasRemoteCarBudget();
    if ( state != S_WaitingForUnload && !bDeferred ) {
        pResource = gpCarState->loadVehicleResources(
            carID, tireID, rim, hashcode, 1, 0,
            eVehicleResourceType::VRT_Traffic );
    }

    rimID = rim;
    dbTireID = tireID;
    interiorID = interior;
    dbCarID = carID;
    paintIndex = paint;

    const Matrix4x4f_t installTransform = transform;
    transformMatrix = installTransform;
    poseSnapshot = installTransform;

    deluxePaintType = paintType;
    deluxeColors[0] = ColorRGBA( mainColor.R, mainColor.G, mainColor.B, 0xff );
    deluxeColors[1] =
        ColorRGBA( secondColor.R, secondColor.G, secondColor.B, 0xff );
    deluxeColors[2] = ColorRGBA( logoColor.R, logoColor.G, logoColor.B, 0xff );
    deluxeColors[3] =
        ColorRGBA( secondColor2.R, secondColor2.G, secondColor2.B, 0xff );
    packHashcode = hashcode;

    if ( state != S_WaitingForUnload ) {
        state = ( pResource != nullptr ) ? S_Loading : S_Unused;
    }
    bBudgetDeferred = bDeferred;
    if ( bDeferred ) {
        OTDU_LOG_DEBUG( "CP2PCar::AsyncInstallcar() => player %d deferred "
                        "(remote car budget full)\n",
                        playerIndex );
    }

    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( localIndex != -1 && playerIndex != localIndex ) {
        ghost.MaxTransparency = 0xff;
        ghost.setGhost( true );
    }
    return true;
}

bool CP2PCar::installDeferred() {
    if ( !bBudgetDeferred || dbCarID == -1 ) {
        return false;
    }
    bBudgetDeferred = false;
    return asyncInstallCar( dbCarID, dbTireID, paintIndex, rimID, interiorID,
                            deluxePaintType, deluxeColors[0], deluxeColors[2],
                            deluxeColors[1], deluxeColors[3], transformMatrix,
                            packHashcode );
}

bool CP2PCar::evictToBudget() {
    if ( state != S_Loaded || pCar == nullptr ) {
        return false;
    }
    transformMatrix = poseSnapshot;
    pOwner->setLastKnownPosition( GetRow( poseSnapshot, 3 ) );
    unloadCar();
    bBudgetDeferred = true;
    return true;
}

void CP2PCar::trackUninstalledPose( P2PReplicationState &replication ) {
    std::lock_guard<std::mutex> lock( replication.Mutex );
    Matrix4x4f_t pose;
    edStore message;
    if ( replication.RetimeMailbox.ArrivalMs != 0u ) {
        replication.RetimeMailbox.bind( message );
        replication.RetimeMailbox.ArrivalMs = 0u;
        replication.MinimalMailbox.ArrivalMs = 0u;
        if ( message.compareStreamCRC( edNetRPC::RRetimePhysicVariable() ) !=
             0 ) {
            return;
        }
        message.readByte();
        message.readUInteger();
        message.readByte();
        P2PCarStateBlock block;
        block.read( message );
        pose = block.Pose;
    } else if ( replication.MinimalMailbox.ArrivalMs != 0u ) {
        replication.MinimalMailbox.bind( message );
        replication.MinimalMailbox.ArrivalMs = 0u;
        if ( message.compareStreamCRC( edNetRPC::RMinimalUpdate() ) != 0 ) {
            return;
        }
        message.readByte();
        message.readByte();
        const Eigen::Vector4f position = ReadVector3( message, 1.0f );
        const float rotationX = message.readFloat();
        const float rotationY = message.readFloat();
        const float rotationZ = message.readFloat();
        const float rotationW = message.readFloat();
        pose = BuildRotationMatrix(
            Eigen::Quaternionf( rotationW, rotationX, rotationY, rotationZ ) );
        pose.row( 3 ) = position.transpose();
    } else {
        return;
    }
    if ( message.getStatus() != 0 ) {
        return;
    }
    transformMatrix = pose;
    poseSnapshot = pose;
    pOwner->setLastKnownPosition( GetRow( pose, 3 ) );
}

void CP2PCar::refreshCarName( const bool bLocal ) {
    // FUN_00864ee0 (car name / pack level)
    int32_t nameID = dbCarID;
    const CarConfig *pConfig = FindCarConfig( dbCarID );
    bKnownCar = true;
    if ( pConfig == nullptr || pResource->bDefault ) {
        const bool bBike = dbCarID >= CarDesc::kFirstBikeConfigID &&
                           dbCarID < CarDesc::kFirstAfterBikeConfigID;
        nameID = bBike ? CarDesc::kDefaultBikeConfigID
                       : CarDesc::kDefaultCarConfigID;
        pConfig = FindCarConfig( nameID );
        bKnownCar = false;
    } else if ( bLocal ) {
        DBEntryCarPhysicsData *pCarEntry = gpDatabase->getCarDBEntry( dbCarID );
        if ( pCarEntry != nullptr ) {
            setCarGroup( pCarEntry->CarGroup.pAsString );
            int32_t maxPackLevel = 0;
            packLevel = uint8_t( gpDatabase->getPackLevel(
                pCarEntry, packHashcode, &maxPackLevel ) );
        }
    }

    if ( pConfig == nullptr ) {
        setCarName( "" );
        bKnownCar = false;
    } else if ( nameID == CarDesc::kDefaultBikeConfigID ||
                nameID == CarDesc::kDefaultCarConfigID ) {
        const char *pName =
            gpDatabase->getStringByHashcode( 0, kDefaultCarNameHashcode );
        setCarName( ( pName != nullptr ) ? pName : "" );
    } else {
        setCarName( pConfig->FullName.c_str() );
    }
}

void CP2PCar::installLoadedCar( const int32_t playerIndex ) {
    // FUN_00864ee0 (Loading, resource loaded)
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    const bool bLocal = playerIndex == localIndex;
    const eVehicleInstallType installType = bLocal ? VIT_Player : VIT_Network;

    int32_t slot = -1;
    for ( int32_t i = 0; i < int32_t( AiPool::kFirstCarStateSlot ); i++ ) {
        if ( !gpCarState->isCarStateUsed( i ) ) {
            slot = i;
            break;
        }
    }
    if ( slot == -1 && gMaxVisiblePlayers > 0 ) {
        for ( int32_t i = int32_t( kFirstExtraPlayerCarSlot );
              i < int32_t( kMaxNumVehicles ); i++ ) {
            if ( !gpCarState->isCarStateUsed( i ) ) {
                slot = i;
                break;
            }
        }
    }

    VehicleSpawnParams params;
    params.Transform = transformMatrix;
    params.bSetPosition = true;
    params.bCastToGround = true;
    params.bResetCar = true;
    params.PhantomMode = 1;
    if ( GetDistanceToShiftOrigin( GetRow( transformMatrix, 3 ) ) <=
         kPhysicsActiveRadius ) {
        params.PhantomMode = 2;
    } else {
        params.bAddPhysicsPaused = true;
    }

    pCar = gpCarState->installVehicle( pResource, params, installType, slot );
    if ( bLocal ) {
        gpScenaric->getLocalPlayer().setCarState( pCar );
    }

    if ( pCar == nullptr ) {
        return;
    }

    refreshCarName( bLocal );

    if ( bHasAvatar ) {
        EntityAvatar *pAvatar = nullptr;
        AvatarConfiguration config;
        if ( config.deserializePacked( avatarDesc ) ) {
            DBEntryCarPhysicsData *pCarEntry =
                gpDatabase->getCarDBEntry( pResource->CarID );
            const int32_t clotheSet =
                ( pCarEntry != nullptr && gpDatabase->isBike( pCarEntry ) )
                    ? kBikeClotheSet
                    : 0;
            pAvatar = gpScenaric->getAvatarManager().createAvatar(
                &config, clotheSet, true, uint64_t( int64_t( slot ) ), false,
                installType );
        }

        if ( pAvatar != nullptr ) {
            if ( gpScenaric->placeDriver( pCar, pAvatar->getDriver() ) ) {
                pAvatar->addInstanceReference();
            } else {
                gpScenaric->getAvatarManager().releaseAvatar( pAvatar );
            }
        }
    }

    const int32_t installedCarID = pCar->getResource()->CarID;
    if ( paintIndex == -1 && gpDatabase->getNumColors( installedCarID ) > 0 ) {
        paintIndex = 0;
    }

    VehicleBase *pDisplay = pCar->getVehicleInstance();
    if ( pDisplay != nullptr ) {
        pDisplay->applyPaint( uint32_t( installedCarID ),
                              ePaintType( deluxePaintType ), paintIndex, rimID,
                              interiorID, &deluxeColors[0], &deluxeColors[1],
                              &deluxeColors[2], &deluxeColors[3] );
    }

    state = S_Loaded;

    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    if ( bLocal ) {
        registerSender( playerIndex );
        if ( pDisplay != nullptr &&
             ( pDisplay->getType() == VehicleBase::eType::VBT_Car ||
               pDisplay->getType() == VehicleBase::eType::VBT_Bike ) ) {
            pDisplay->loadInterior();
        }
        if ( pVehicle != nullptr ) {
            pVehicle->setGearboxMode( gpPlayerData->isAutomaticGearbox() );
            pVehicle->setSteerSensitivity( gpPlayerData->getPadSensitivity() );
            pVehicle->setDrivingHelpLevel(
                gpPlayerData->getDrivingHelpLevel() );
        }
    } else {
        registerReceiver( playerIndex );
        if ( pDisplay != nullptr &&
             pDisplay->getType() == VehicleBase::eType::VBT_Car ) {
            VehicleCar *pDisplayCar = static_cast<VehicleCar *>( pDisplay );
            pDisplayCar->setWindowOpenLeft( float( windowsState ) );
            pDisplayCar->setWindowOpenRight( float( windowsState ) );
        }
        if ( pVehicle != nullptr ) {
            pVehicle->setGearboxMode( true );
        }
    }

    pOwner->setLastKnownPosition( GetRow( transformMatrix, 3 ) );
    pCar->setP2POwner( pOwner );
    ghost.stopGhost();
    OTDU_LOG_DEBUG(
        "at %.3f in CP2PCar::Refresh AsyncInstallcar finished for player %d\n",
        GetNetTimeSeconds(), playerIndex );
}

void CP2PCar::refresh( const int32_t playerIndex ) {
    // FUN_00864ee0
    const int32_t localIndex = gpCP2PGameService->getLocalPlayerIndex();
    if ( state == S_Loading ) {
        if ( pResource == nullptr || !pResource->isLoaded() ) {
            if ( localIndex != -1 && playerIndex != localIndex ) {
                ghost.MaxTransparency = 0xff;
                ghost.setGhost( true );
            }
        } else {
            installLoadedCar( playerIndex );
        }
    } else if ( state == S_WaitingForUnload && pResource != nullptr &&
                pResource->isLoaded() ) {
        // FUN_008ad200
        pResource->unload();
        gpCarState->releaseResourceEntry( pResource );
        pResource = nullptr;

        state = S_Unused;
        P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
        if ( !pPlayer->isActive() ) {
            unloadCar();
            return;
        }

        asyncInstallCar( dbCarID, dbTireID, paintIndex, rimID, interiorID,
                         deluxePaintType, deluxeColors[0], deluxeColors[2],
                         deluxeColors[1], deluxeColors[3], transformMatrix,
                         packHashcode );
    }

    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( pCar != nullptr ) {
        VehicleBase *pDisplay = pCar->getVehicleInstance();
        EntityDriver *pDriver = pCar->getDriver();
        if ( pPlayer != pLocal && pDisplay != nullptr &&
             pDisplay->isInitialized() ) {
            pDisplay->setShouldDraw( ( carStateFlags & CSF_Displayed ) != 0 );
        }
        if ( pDisplay != nullptr && pDriver != nullptr && !ghost.bPhotoMode ) {
            if ( pDisplay->shouldDraw() ) {
                if ( pDriver->getInstanceRefCount() < 1 ) {
                    pDriver->setInstanceRefCount( 1 );
                }
            } else if ( pDriver->getInstanceRefCount() > 0 ) {
                pDriver->setInstanceRefCount( 0 );
            }
        }

        PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
        if ( pVehicle != nullptr && pVehicle->isSimulated() ) {
            {
                PhysicsLock lock;
                poseSnapshot = pVehicle->getChassisWorldMatrix();
            }

            const bool bPeerAutomatic = ( carStateFlags & CSF_Automatic ) != 0;
            if ( pPlayer != pLocal &&
                 pVehicle->isAutomaticGearbox() != bPeerAutomatic ) {
                PhysicsLock lock;
                pVehicle->setGearboxMode( bPeerAutomatic );
            }

            if ( pPlayer != nullptr && pPlayer->isInLobby() &&
                 !pVehicle->isPaused() &&
                 ( pVehicle->getPhantomMode() == 1 ||
                   pVehicle->getPhantomMode() == 0 ) ) {
                PhysicsLock lock;
                pVehicle->setPostponedPause( 1 );
            }

            const int32_t phantomMode = pVehicle->getPhantomMode();
            if ( pPlayer != nullptr &&
                 ( phantomMode == 1 || phantomMode == 0 ) ) {
                if ( pPlayer->isPaused() ) {
                    if ( !pPlayer->isPausedGhost() && pPlayer != pLocal ) {
                        gpCP2PGameService->resetCorrection( playerIndex );
                        {
                            PhysicsLock lock;
                            pVehicle->setPostponedPause( 1 );
                        }
                        ghost.MaxTransparency = GhostMode::kHalfTransparency;
                        pPlayer->setPausedGhost( true );
                        ghost.startGhost();
                        OTDU_LOG_DEBUG( "at %.3f P2PGameService::Refresh "
                                        "GhostMode::StartGhost %s %d\n",
                                        GetNetTimeSeconds(),
                                        ghost.bGhost ? "true" : "false",
                                        playerIndex );
                    }
                } else if ( pPlayer->isPausedGhost() ) {
                    {
                        PhysicsLock lock;
                        gpCP2PGameService->resetCorrection( playerIndex );
                        pVehicle->setPostponedPause( 2 );
                        pVehicle->requestPhantomMode( 2,
                                                      kGhostPhantomDuration );
                    }
                    pPlayer->setPausedGhost( false );
                    if ( pPlayer != pLocal ) {
                        ghost.stopGhost();
                    }
                }
            }
        }
    }

    if ( pCar != nullptr && pCar->getVehicleInstance() != nullptr ) {
        VehicleBase *pDisplay = pCar->getVehicleInstance();
        if ( playerIndex == localIndex ) {
            ghost.setGhost( false );
        }

        PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
        CarState *pLocalCar =
            ( pLocal != nullptr ) ? pLocal->getCar().getCarState() : nullptr;
        if ( localIndex != -1 && playerIndex != localIndex &&
             pVehicle != nullptr && pVehicle->getPhantomMode() != 1 &&
             !gpCP2PGameService->isGhostingDisabled() &&
             pVehicle->isSimulated() && pLocalCar != nullptr ) {
            PhysicsVehicle *pLocalVehicle = pLocalCar->getPhysicsVehicle();
            if ( pLocalVehicle != nullptr && pLocalVehicle->isSimulated() ) {
                Matrix4x4f_t localBox;
                Matrix4x4f_t remoteBox;
                pLocalCar->retrieveBoundingBox( localBox );
                pCar->retrieveBoundingBox( remoteBox );
                if ( TestOrientedBoxesOverlap( localBox, remoteBox ) ) {
                    ghost.fadeInFromHalfGhost();
                }
            }
        }

        pDisplay->setAlpha( ghost.getDisplayAlpha() );
    }

    if ( CP2PGameService::GetTimeMs() > honkEndTime ) {
        bHonking = false;
    }
    ghost.refresh();
}

bool CP2PCar::unloadCar() {
    // FUN_00864b20
    ghost.setGhost( false );

    CarState *pCarState = pCar;
    if ( pCarState != nullptr ) {
        EntityDriver *pDriver = pCarState->getDriver();
        if ( pDriver != nullptr ) {
            pDriver->removeInstanceReference();
            pCarState->unloadDriver();
            gpScenaric->getAvatarManager().releaseAvatar( pDriver );
        }

        VehicleBase *pDisplay = pCarState->getVehicleInstance();
        if ( pDisplay != nullptr &&
             ( pDisplay->getType() == VehicleBase::eType::VBT_Car ||
               pDisplay->getType() == VehicleBase::eType::VBT_Bike ) &&
             pDisplay->isInteriorLoaded() ) {
            pDisplay->unloadInterior();
        }

        if ( gpScenaric->getLocalPlayer().getCarState() == pCarState ) {
            gpScenaric->getLocalPlayer().setCarState( nullptr );
        }

        PhysicsVehicle *pVehicle = pCarState->getPhysicsVehicle();
        if ( pVehicle != nullptr ) {
            PhysicsLock lock;
            if ( pCarState->getSimulationType() ==
                 CarState::eSimulationType::CSST_ReplicatedFromNetwork ) {
                pVehicle->setDrivingControl( nullptr );
                pVehicle->setDrivingControlArgument( 0 );
            }
            if ( pCarState->getSimulationType() ==
                 CarState::eSimulationType::CSST_Local ) {
                pVehicle->setSecondaryDrivingControl( nullptr );
                pVehicle->setSecondaryDrivingControlArgument( 0 );
            }
        }

        gpCarState->unloadVehicle( pCarState, false, false );
    }

    pCar = nullptr;
    pResource = nullptr;
    bHonking = false;
    state = S_Unused;
    return false;
}

void CP2PCar::registerReceiver( const int32_t playerIndex ) {
    // FUN_008534b0
    PhysicsVehicle *pVehicle =
        ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle == nullptr ) {
        return;
    }
    PhysicsDrivingControl &receiver = gpCP2PGameService->getCarReceiver();
    {
        PhysicsLock lock;
        pVehicle->setDrivingControl( &receiver );
        pVehicle->setDrivingControlArgument( playerIndex );
        receiver.setPhase( 0 );
    }
    OTDU_LOG_DEBUG(
        "=>InstallNetworkCarHandler_RemotePlayer() for player %d (%s)\n",
        playerIndex, pOwner->getName() );
}

void CP2PCar::registerSender( const int32_t playerIndex ) {
    // FUN_00853530
    PhysicsVehicle *pVehicle =
        ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle == nullptr ) {
        return;
    }
    PhysicsDrivingControl &sender = gpCP2PGameService->getCarSender();
    {
        PhysicsLock lock;
        pVehicle->setSecondaryDrivingControl( &sender );
        pVehicle->setSecondaryDrivingControlArgument( playerIndex );
        sender.setPhase( 0 );
    }
    OTDU_LOG_DEBUG(
        "=>InstallNetworkCarHandler_LocalPlayer() for player %d (%s)\n",
        playerIndex, pOwner->getName() );
}

static void HardSetRemoteCar( PhysicsVehicle &vehicle,
                              const Matrix4x4f_t &received ) {
    // FUN_0086c620
    vehicle.setPostponedMatrix( received );
    vehicle.setVelocity( Eigen::Vector3f::Zero(), nullptr, false, -1 );
    vehicle.requestPostponedMatrix( received, false );
    vehicle.requestPostponedAngularVelocity( Eigen::Vector3f::Zero() );
}

static void RetimeLinear( PhysicsVehicle &vehicle,
                          P2PCorrectionRecord &record,
                          const Matrix4x4f_t &received,
                          Eigen::Vector4f target,
                          const Eigen::Vector4f &velocity,
                          const Eigen::Vector4f &angular,
                          const float correctionDT ) {
    // FUN_0086c620
    const Eigen::Vector3f linearVelocity = velocity.head<3>();
    const Eigen::Vector3f angularVelocity = angular.head<3>();
    Matrix4x4f_t current = vehicle.getChassisWorldMatrix();
    const float error = ( target - GetRow( current, 3 ) ).norm();
    if ( !IsCorrectionTooFar( GetRow( current, 3 ), target ) &&
         error > kLinearCorrectionMinError ) {
        current( 3, 1 ) += ( target.y() - current( 3, 1 ) ) / 3.0f;
        vehicle.setPostponedMatrix( current );
        vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
    }

    const float duration = GetCorrectionGain( error ) * correctionDT;
    if ( gpCP2PGameService->getQoSConfig().DebugMode == 1 ) {
        target += velocity * duration;
    }
    if ( !record.startLinear( GetRow( current, 3 ), target, duration ) ) {
        if ( record.isBlending() ) {
            return;
        }
        vehicle.setPostponedMatrix( received );
        vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
        return;
    }

    current.row( 0 ) = received.row( 0 );
    current.row( 1 ) = received.row( 1 );
    current.row( 2 ) = received.row( 2 );
    vehicle.setPostponedMatrix( current );
    vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
    vehicle.requestPostponedMatrix( current, false );
}

static void RetimeHermitePosition( PhysicsVehicle &vehicle,
                                   P2PCorrectionRecord &record,
                                   const Matrix4x4f_t &received,
                                   Eigen::Vector4f target,
                                   const Eigen::Vector4f &velocity,
                                   const Eigen::Vector4f &angular,
                                   const float roundTripMean,
                                   const float correctionDT ) {
    // FUN_0086c620
    const Eigen::Vector3f linearVelocity = velocity.head<3>();
    const Eigen::Vector3f angularVelocity = angular.head<3>();
    Matrix4x4f_t current = vehicle.getChassisWorldMatrix();
    const float error = ( target - GetRow( current, 3 ) ).norm();
    if ( !IsCorrectionTooFar( GetRow( current, 3 ), target ) &&
         error > kLinearCorrectionMinError ) {
        current( 3, 1 ) += ( target.y() - current( 3, 1 ) ) / 3.0f;
        vehicle.setPostponedMatrix( current );
        vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
    }

    target += velocity * ( correctionDT + roundTripMean );
    const Eigen::Vector4f bodyVelocity = vehicle.getChassisVelocity();
    if ( !record.startHermitePosition( GetRow( current, 3 ), target,
                                       bodyVelocity, velocity,
                                       correctionDT ) ) {
        if ( record.isBlending() ) {
            return;
        }
        vehicle.setPostponedMatrix( received );
        vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
        return;
    }

    current.row( 0 ) = received.row( 0 );
    current.row( 1 ) = received.row( 1 );
    current.row( 2 ) = received.row( 2 );

    vehicle.setPostponedMatrix( current );
    vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
    vehicle.requestPostponedMatrix( current, false );
}

static void RetimeHermite( PhysicsVehicle &vehicle,
                           P2PCorrectionRecord &record,
                           const Matrix4x4f_t &received,
                           Eigen::Vector4f target,
                           const Eigen::Vector4f &velocity,
                           const Eigen::Vector4f &angular,
                           Eigen::Vector4f horizontalVelocity,
                           const uint8_t flags,
                           const float duration ) {
    // FUN_0086c620
    const Eigen::Vector3f linearVelocity = velocity.head<3>();
    const Eigen::Vector3f angularVelocity = angular.head<3>();
    Matrix4x4f_t current = vehicle.getChassisWorldMatrix();
    horizontalVelocity.y() = current( 2, 1 );
    target += horizontalVelocity * duration;
    if ( !IsCorrectionTooFar( GetRow( current, 3 ), target ) ) {
        current( 3, 1 ) += ( target.y() - current( 3, 1 ) ) / 5.0f;
    }

    const Eigen::Vector4f bodyVelocity = vehicle.getChassisVelocity();
    const Eigen::Quaternionf fromRotation =
        BuildQuaternionFromMatrix( current );
    const Eigen::Quaternionf toRotation = BuildQuaternionFromMatrix( received );
    if ( !record.startHermite( GetRow( current, 3 ), target, bodyVelocity,
                               velocity, fromRotation, toRotation,
                               duration ) ) {
        if ( record.isBlending() ) {
            return;
        }
        ClampRemoteToStreaming( vehicle, GetRow( received, 3 ), flags );
        vehicle.setPostponedMatrix( received );
        vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
        return;
    }

    current.row( 0 ) = received.row( 0 );
    current.row( 1 ) = received.row( 1 );
    current.row( 2 ) = received.row( 2 );
    ClampRemoteToStreaming( vehicle, GetRow( current, 3 ), flags );
    vehicle.setPostponedMatrix( current );
    vehicle.setVelocity( linearVelocity, &angularVelocity, false, -1 );
    vehicle.requestPostponedMatrix( current, false );
    vehicle.requestPostponedAngularVelocity( angularVelocity );
}

static void ApplyNetInputs( PhysicsVehicle &vehicle,
                            const P2PCarStateBlock &state ) {
    // FUN_00869b30
    if ( !vehicle.isSimulated() ) {
        return;
    }
    vehicle.setInput( state.Accel, state.Brake, state.Steer );
    vehicle.setRawHandbrake( state.Handbrake );
    vehicle.setClutchInput( state.Clutch );
    const int32_t gearDelta = state.Gear - vehicle.getRawCurrentGear();
    if ( !vehicle.isAutomaticGearbox() && vehicle.isGearboxShiftIdle() ) {
        vehicle.setLiveGearRequests( gearDelta > 0, gearDelta < 0 );
    }
    vehicle.setLean( state.Lean );
    vehicle.setWheelieDisplay( state.Wheeling, 0.0f );
}

static void RetimePhysics( edStore &message, const int32_t argumentIndex ) {
    // FUN_0086c620
    CP2PGameService &service = *gpCP2PGameService;
    int32_t playerIndex = message.readByte();
    const uint32_t stamp = message.readUInteger();
    const uint8_t flags = message.readByte();
    if ( argumentIndex != -1 ) {
        playerIndex = argumentIndex;
    }
    const int32_t localIndex = service.getLocalPlayerIndex();
    if ( localIndex != -1 && playerIndex == localIndex ) {
        return;
    }

    P2PPlayer *pPeer = service.getPlayer( playerIndex );
    if ( pPeer == nullptr ) {
        return;
    }
    CP2PCar &p2pCar = pPeer->getCar();
    p2pCar.lastCarStateFlags() = flags;
    CarState *pCar = p2pCar.getCarState();
    if ( pCar == nullptr ) {
        return;
    }

    P2PReplicationState &replication = pPeer->getReplication();
    const uint32_t nowMs = CP2PGameService::GetTimeMs();
    if ( replication.LastRetimeReceivedMs == 0u ) {
        replication.LastRetimeReceivedMs = nowMs;
    }
    const uint32_t lagMs = nowMs - replication.LastRetimeReceivedMs;
    if ( replication.LastReceivedStamp >= stamp ) {
        OTDU_LOG_DEBUG( "**INFOS** RetimePhysics() Frame skip detected "
                        "timestamp=%u next to=%u for (%s)\n",
                        stamp, replication.LastReceivedStamp,
                        pPeer->getName() );
        if ( P2PReplicationStats::IsEnabled() ) {
            P2PReplicationStats::OnRetimeStale( playerIndex );
        }
        return;
    }
    const uint32_t deltaStamp = ( replication.LastReceivedStamp == 0u )
                                    ? 0u
                                    : stamp - replication.LastReceivedStamp;
    P2PCorrectionRecord &record = service.getCorrection( playerIndex );
    P2PPoseRing &ring = service.getPoseRing( playerIndex );
    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    if ( pVehicle == nullptr || !pVehicle->isSimulated() ) {
        return;
    }

    P2PCarStateBlock &state = replication.StateBlock;
    state.read( message );
    ApplyNetInputs( *pVehicle, state );
    const Eigen::Vector4f velocity = state.LinearVelocity;
    const Eigen::Vector4f angular = state.AngularVelocity;
    Matrix4x4f_t received = state.Pose;

    const float speed =
        std::min( std::max( velocity.norm(), 0.0f ), kLatencySpeedClamp );
    uint32_t estimatedMs = 0u;
    if ( replication.bRelayed ) {
        // OTDU_ADDITION
        const float relativeLateMs = replication.Transit.addSample(
            int32_t( service.getNetTimeMs() - stamp ), nowMs );
        const float transitMs =
            service.getPeerRoundTripMean( playerIndex ) * 500.0f +
            relativeLateMs;
        estimatedMs =
            nowMs + uint32_t( std::clamp( transitMs, 0.0f,
                                          float( kMaxTransitLeadMs ) ) );
    } else {
        const int32_t latencyMs =
            int32_t( ( 1.0f - speed * kLatencySpeedFade ) *
                     service.getPeerRoundTripVariance( playerIndex ) *
                     kLatencyRttScale );
        estimatedMs = replication.LastRetimeReceivedMs - uint32_t( latencyMs ) +
                      deltaStamp;
    }
    replication.LastReceivedStamp = stamp;
    replication.LastRetimeReceivedMs = nowMs;

    Eigen::Vector4f horizontalVelocity( velocity.x(), 0.0f, velocity.z(),
                                        velocity.w() );
    const uint32_t laggyMs = uint32_t( gNetConfig.getInt( "P2P_LAGGY_DT" ) );
    if ( lagMs > laggyMs ) {
        const uint32_t laggyMaxMs =
            uint32_t( gNetConfig.getInt( "P2P_LAGGY_DT_MAX" ) );
        float fade = float( lagMs - laggyMs ) / float( laggyMaxMs - laggyMs );
        fade = ( fade < 0.0f ) ? 0.0f : std::min( fade, 1.0f );
        horizontalVelocity *= 1.0f - fade;
        if ( lagMs > uint32_t( gNetConfig.getInt( "P2P_LAGGY_DT_GHOST" ) ) &&
             ( p2pCar.lastCarStateFlags() & CSF_PermanentGhost ) == 0 ) {
            p2pCar.lastCarStateFlags() |= CSF_Ghost;
        }
    }

    Eigen::Vector4f target =
        GetRow( received, 3 ) +
        horizontalVelocity *
            ( float( int32_t( estimatedMs - nowMs ) ) / 1000.0f );
    received.row( 3 ) = target.transpose();
    ring.push( target, velocity, estimatedMs );
    record.History.push( target, nowMs );
    if ( velocity.squaredNorm() > kExtrapolateMinSpeedSq ) {
        target = record.History.sample( nowMs );
    }

    const bool bStats = P2PReplicationStats::IsEnabled();
    const int32_t correctionMode =
        gNetworkTimings[gActiveNetworkTimings].CorrectionActive;
    const bool bHardSet = ( flags & CSF_CorrectionActive ) == 0 ||
                          correctionMode < 1 || correctionMode > 3;
    const float correctionError =
        bStats ? ( target - GetRow( pVehicle->getChassisWorldMatrix(), 3 ) )
                     .head<3>()
                     .norm()
               : 0.0f;

    if ( ( flags & CSF_CorrectionActive ) == 0 ) {
        HardSetRemoteCar( *pVehicle, received );
    } else {
        const float correctionDT = service.getQoSConfig().CorrectionDT;
        switch ( correctionMode ) {
        case 1:
            RetimeLinear( *pVehicle, record, received, target, velocity,
                          angular, correctionDT );
            break;
        case 2:
            RetimeHermitePosition(
                *pVehicle, record, received, target, velocity, angular,
                service.getPeerRoundTripMean( playerIndex ), correctionDT );
            break;
        case 3:
            RetimeHermite( *pVehicle, record, received, target, velocity,
                           angular, horizontalVelocity, flags, correctionDT );
            break;
        default:
            HardSetRemoteCar( *pVehicle, received );
            break;
        }
    }

    if ( bStats ) {
        // A failed correction start (too far) leaves Time at -1 and snaps
        P2PReplicationStats::OnRetimeApplied(
            playerIndex, lagMs, int32_t( estimatedMs - nowMs ), correctionError,
            !bHardSet && !record.isBlending(), bHardSet );
    }
}

static void ApplyMinimalUpdate( edStore &message,
                                const int32_t argumentIndex ) {
    // FUN_0086a6e0
    CP2PGameService &service = *gpCP2PGameService;
    int32_t playerIndex = message.readByte();
    if ( argumentIndex != -1 ) {
        playerIndex = argumentIndex;
    }
    const int32_t localIndex = service.getLocalPlayerIndex();
    if ( localIndex != -1 && playerIndex == localIndex ) {
        return;
    }
    P2PPlayer *pPeer = service.getPlayer( playerIndex );
    if ( pPeer == nullptr ) {
        return;
    }
    CarState *pCar = pPeer->getCar().getCarState();
    if ( pCar == nullptr ) {
        return;
    }

    const uint8_t flags = message.readByte();
    const Eigen::Vector4f position = ReadVector3( message, 1.0f );
    const float rotationX = message.readFloat();
    const float rotationY = message.readFloat();
    const float rotationZ = message.readFloat();
    const float rotationW = message.readFloat();
    pPeer->getCar().lastCarStateFlags() = flags;
    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    if ( pVehicle == nullptr || !pVehicle->isSimulated() ) {
        return;
    }

    const Eigen::Quaternionf rotation( rotationW, rotationX, rotationY,
                                       rotationZ );
    Matrix4x4f_t pose = BuildRotationMatrix( rotation );
    pose.row( 3 ) = position.transpose();
    ClampRemoteToStreaming( *pVehicle, position, flags );
    ClearReplicatedLeanWheeling( *pVehicle,
                                 pPeer->getReplication().StateBlock );
    pVehicle->requestPostponedMatrix( pose, false );
    pVehicle->requestPostponedVelocity( Eigen::Vector3f::Zero() );
}

static void ConsumeMailboxes( P2PPlayer &peer, const int32_t playerIndex ) {
    // FUN_0086d400
    P2PReplicationState &replication = peer.getReplication();
    edStore message;
    if ( replication.RetimeMailbox.ArrivalMs != 0u ) {
        replication.RetimeMailbox.bind( message );
        if ( message.compareStreamCRC( edNetRPC::RRetimePhysicVariable() ) ==
             0 ) {
            RetimePhysics( message, playerIndex );
            replication.RetimeMailbox.ArrivalMs = 0u;
            replication.MinimalMailbox.ArrivalMs = 0u;
        }
        return;
    }
    if ( replication.MinimalMailbox.ArrivalMs != 0u ) {
        replication.MinimalMailbox.bind( message );
        if ( message.compareStreamCRC( edNetRPC::RMinimalUpdate() ) == 0 ) {
            ApplyMinimalUpdate( message, playerIndex );
            replication.MinimalMailbox.ArrivalMs = 0u;
        }
    }
}

void P2PCarReceiver::forwardInput( PhysicsVehicle &vehicle,
                                   float deltaTime,
                                   int32_t argument ) {
    // FUN_0086d400
    CP2PGameService &service = *gpCP2PGameService;
    std::lock_guard<std::recursive_mutex> replicationLock(
        service.getReplicationMutex() );
    P2PPlayer *pPeer = service.getPlayer( argument );
    if ( pPeer == nullptr ) {
        return;
    }
    CP2PCar &p2pCar = pPeer->getCar();
    CarState *pCar = p2pCar.getCarState();
    P2PReplicationState &replication = pPeer->getReplication();
    {
        std::lock_guard<std::mutex> lock( replication.Mutex );
        if ( !service.isGhostingDisabled() && pCar != nullptr &&
             pCar->getPhysicsVehicle() != nullptr ) {
            pCar->getPhysicsVehicle()->requestPhantomMode(
                2, kGhostPhantomDuration );
        }
        vehicle.setWheelieDisplayRate( 0.0f );
        ConsumeMailboxes( *pPeer, argument );

        p2pCar.advanceTimeline( deltaTime );

        const uint8_t flags = p2pCar.lastCarStateFlags();
        if ( pPeer->isPaused() ) {
            vehicle.requestPhantomMode( 2, kGhostPhantomDuration );
            vehicle.setVelocity( Eigen::Vector3f::Zero(), nullptr, false, -1 );
            service.resetCorrection( argument );
        } else if ( vehicle.getPhantomMode() == 1 ) {
            if ( ( flags & CSF_Ghost ) != 0 ) {
                vehicle.requestPhantomMode( 2, kGhostPhantomDuration );
            } else if ( ( flags & CSF_PermanentGhost ) != 0 ) {
                vehicle.requestPhantomMode( 5, 0.0f );
            }
        } else if ( vehicle.getPhantomMode() == 5 &&
                    ( flags & CSF_PermanentGhost ) == 0 ) {
            vehicle.requestPhantomMode( 1, 0.0f );
        }
    }

    pPeer->getNetStats().ReceivedStepCount++;
    if ( deltaTime == 0.0f || pCar == nullptr ||
         pCar->getPhysicsVehicle() == nullptr ||
         !gpCarState->isCarStateUsed( pCar->getCarInstanceID() ) ) {
        return;
    }
    vehicle.setHonkRequest( p2pCar.isHonking() );
    if ( !p2pCar.isPhysicsEnabled() && !vehicle.isPaused() ) {
        vehicle.setPostponedPause( 1 );
        vehicle.clearTireHeat();
    }

    P2PCorrectionRecord &record = service.getCorrection( argument );
    P2PPoseRing &ring = service.getPoseRing( argument );
    record.PatternIndex =
        ( record.PatternIndex + 1 ) % kCorrectionPatternLength;
    const char *pDistribution = gpOnline->getCorrectionDistribution();
    const bool bCorrect =
        pDistribution != nullptr &&
        int32_t( strnlen( pDistribution, kCorrectionPatternLength ) ) >
            record.PatternIndex &&
        pDistribution[record.PatternIndex] == 'C';
    const uint8_t flags = p2pCar.lastCarStateFlags();

    Matrix4x4f_t pose = vehicle.getChassisWorldMatrix();
    const Eigen::Vector4f sample =
        ring.sample( GetRow( pose, 3 ), uint32_t( p2pCar.timeline() ) );
    if ( ring.bValid && bCorrect && !vehicle.isPaused() ) {
        pose.row( 3 ) = sample.transpose();
        ClampRemoteToStreaming( vehicle, sample, flags );
        vehicle.setPostponedMatrix( pose );
    }

    if ( ( flags & CSF_CorrectionActive ) != 0 ) {
        switch ( gNetworkTimings[gActiveNetworkTimings].CorrectionActive ) {
        case 1: {
            pose = vehicle.getChassisWorldMatrix();
            const Eigen::Vector4f current = GetRow( pose, 3 );
            const Eigen::Vector4f output =
                *record.advanceLinear( current, deltaTime );
            if ( bCorrect ) {
                pose.row( 3 ) = output.transpose();
            }
            ClampRemoteToStreaming( vehicle, GetRow( pose, 3 ), flags );
            vehicle.setPostponedMatrix( pose );
            break;
        }
        case 2: {
            pose = vehicle.getChassisWorldMatrix();
            const Eigen::Vector4f current = GetRow( pose, 3 );
            Eigen::Vector4f output =
                *record.advanceHermite( current, deltaTime );
            if ( bCorrect ) {
                output.y() = current.y();
                pose.row( 3 ) = output.transpose();
            }
            ClampRemoteToStreaming( vehicle, GetRow( pose, 3 ), flags );
            vehicle.setPostponedMatrix( pose );
            break;
        }
        case 3: {
            pose = vehicle.getChassisWorldMatrix();
            const Eigen::Vector4f current = GetRow( pose, 3 );
            Eigen::Vector4f output =
                *record.advanceHermite( current, deltaTime );
            record.advanceSlerp();
            record.advanceVelocity();
            if ( bCorrect ) {
                output.y() = current.y();
                pose.row( 3 ) = output.transpose();
            }
            ClampRemoteToStreaming( vehicle, GetRow( pose, 3 ), flags );
            if ( record.isBlending() ) {
                vehicle.requestPostponedMatrix( pose, false );
            }
            break;
        }
        default:
            break;
        }
    }

    P2PPlayer *pLocal = service.getLocalPlayer();
    CarState *pLocalCar =
        ( pLocal != nullptr ) ? pLocal->getCar().getCarState() : nullptr;
    if ( pLocalCar == nullptr || pLocalCar->getPhysicsVehicle() == nullptr ||
         !pLocalCar->getPhysicsVehicle()->isSimulated() || pLocal == pPeer ) {
        return;
    }
    const Eigen::Vector4f remotePosition =
        GetRow( vehicle.getChassisWorldMatrix(), 3 );
    const Eigen::Vector4f deltaPose =
        GetRow( pLocal->getCar().getPoseSnapshot(), 3 ) - remotePosition;
    const Eigen::Vector4f deltaPosition =
        pLocal->getLastKnownPosition() - remotePosition;
    const Eigen::Vector4f &nearest =
        ( deltaPose.norm() > deltaPosition.norm() ) ? deltaPosition : deltaPose;
    if ( nearest.squaredNorm() < kNearBandSq ) {
        if ( vehicle.isPaused() && ( flags & CSF_Paused ) == 0 ) {
            service.resetCorrection( argument );
            vehicle.setPostponedPause( 2 );
        }
    } else if ( !vehicle.isPaused() ) {
        vehicle.setPostponedPause( 1 );
        vehicle.clearTireHeat();
    }
}

static void WriteMinimalUpdate( edStore &out,
                                const int32_t localIndex,
                                const uint8_t flags,
                                const Matrix4x4f_t &world ) {
    // FUN_0086ba10
    const Eigen::Quaternionf rotation = BuildQuaternionFromMatrix( world );
    out.updateCRC( edNetRPC::RMinimalUpdate() );
    out.writeByte( uint8_t( localIndex ) );
    out.writeByte( flags );
    WriteVector3( out, GetRow( world, 3 ) );
    out.writeFloat( rotation.x() );
    out.writeFloat( rotation.y() );
    out.writeFloat( rotation.z() );
    out.writeFloat( rotation.w() );
}

void P2PCarSender::forwardInput( PhysicsVehicle &vehicle,
                                 float deltaTime,
                                 int32_t argument ) {
    // FUN_0086ba10
    (void)deltaTime;
    CP2PGameService &service = *gpCP2PGameService;
    const uint32_t nowMs = CP2PGameService::GetTimeMs();
    std::lock_guard<std::recursive_mutex> replicationLock(
        service.getReplicationMutex() );

    P2PPlayer *pLocal = service.getPlayer( argument );
    CarState *pCar =
        ( pLocal != nullptr ) ? pLocal->getCar().getCarState() : nullptr;
    if ( pCar == nullptr || pCar->getPhysicsVehicle() == nullptr ) {
        return;
    }
    P2PReplicationState &localReplication = pLocal->getReplication();
    const uint8_t flags = BuildCarStateFlags( *pCar );
    pLocal->getCar().lastCarStateFlags() = flags;

    if ( vehicle.isHonkRequested() &&
         nowMs > localReplication.LastHonkSentMs + kHonkIntervalMs ) {
        localReplication.LastHonkSentMs = nowMs;
        service.sendHonk();
    }

    // OTDU_ADDITION: on change, and again now and then for late joiners
    const uint8_t lightSignals = vehicle.getLightSignals();
    if ( lightSignals != localReplication.LastLightSignalsSent ||
         nowMs > localReplication.LastLightsSentMs + kLightsResendIntervalMs ) {
        localReplication.LastLightSignalsSent = lightSignals;
        localReplication.LastLightsSentMs = nowMs;
        service.sendLightSignals( lightSignals );
    }

    ReplayServerManager &replayServer = service.getReplayServer();
    if ( replayServer.isStreaming() ) {
        // FUN_0086b170 + FUN_0086b650
        P2PCarStateBlock streamState;
        streamState.buildFromPhysics( vehicle );
        uint8_t streamBuffer[P2PMailbox::kCapacity];
        edStore streamMessage;
        streamMessage.bindExternalBuffer( streamBuffer,
                                          sizeof( streamBuffer ) );
        streamMessage.updateCRC( edNetRPC::RRetimePhysicVariable() );
        streamMessage.writeByte( uint8_t( argument ) );
        streamMessage.writeInteger( int32_t( service.getNetTimeMs() ) );
        streamMessage.writeByte( flags );
        streamState.write( streamMessage );
        replayServer.copyUnreliable( streamMessage );
    }

    const Matrix4x4f_t world = vehicle.getChassisWorldMatrix();
    if ( service.getSpectatedPlayerIndex() == -1 ) {
        pLocal->setLastKnownPosition( GetRow( world, 3 ) );
    }

    for ( int32_t i = 0; i < CP2PGameService::kMaxPlayers; i++ ) {
        P2PPlayer *pPeer = service.getPlayer( i );
        if ( !pPeer->isActive() || pPeer->isLocal() || pPeer == pLocal ) {
            continue;
        }
        P2PReplicationState &peerReplication = pPeer->getReplication();
        const Eigen::Vector4f deltaPosition =
            pPeer->getLastKnownPosition() - pLocal->getLastKnownPosition();
        const Eigen::Vector4f deltaPose =
            GetRow( pPeer->getCar().getPoseSnapshot(), 3 ) -
            pLocal->getLastKnownPosition();
        const Eigen::Vector4f &nearest =
            ( deltaPosition.norm() > deltaPose.norm() ) ? deltaPose
                                                        : deltaPosition;
        const float distanceSq = nearest.squaredNorm();
        P2PQoSBucket &bucket = pLocal->getNetStats().RetimeBuckets[i];

        uint8_t buffer[P2PMailbox::kCapacity];
        edStore message;
        message.bindExternalBuffer( buffer, sizeof( buffer ) );
        if ( distanceSq > kNearBandSq ) {
            const uint32_t intervalMs =
                uint32_t( kMinimalUpdateIntervalS * 1000.0f );
            if ( peerReplication.LastMinimalSentMs + intervalMs >= nowMs ) {
                continue;
            }
            peerReplication.LastMinimalSentMs = nowMs;
            WriteMinimalUpdate( message, argument, flags, world );
            const bool bMinimalSent =
                bucket.tryConsume( message.getWrittenSize(), nowMs );
            if ( bMinimalSent ) {
                service.queueUnreliableSend( i, message );
            }
            if ( P2PReplicationStats::IsEnabled() ) {
                P2PReplicationStats::OnSendAttempt( i, false, bMinimalSent,
                                                    nowMs );
            }
            continue;
        }

        P2PCarStateBlock &state = localReplication.StateBlock;
        state.buildFromPhysics( vehicle );
        if ( pLocal->isPaused() || ( flags & CSF_Paused ) != 0 ) {
            state.AngularVelocity.head<3>().setZero();
            state.LinearVelocity.head<3>().setZero();
        }
        message.updateCRC( edNetRPC::RRetimePhysicVariable() );
        message.writeByte( uint8_t( argument ) );
        message.writeInteger( int32_t( service.getNetTimeMs() ) );
        message.writeByte( flags );
        state.write( message );
        const bool bRetimeSent =
            bucket.tryConsume( message.getWrittenSize(), nowMs );
        if ( bRetimeSent ) {
            service.queueUnreliableSend( i, message );
            pLocal->getNetStats().SentRetimeCount++;
        }
        if ( P2PReplicationStats::IsEnabled() ) {
            P2PReplicationStats::OnSendAttempt( i, true, bRetimeSent, nowMs );
        }

        peerReplication.LastRetimeSentMs[0] = nowMs;
        peerReplication.LastRetimeSentMs[1] = nowMs;
    }
}
