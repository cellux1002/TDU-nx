#include "shared.h"

#include "physics_vehicle.h"

#include "core/maths_helper.h"
#include "debug/ed_debug_text.h"
#include "render/draw_list.h"
#include "render/gs_render.h"

#include <limits>

extern float gVehicleAeroDragScale;

static constexpr float kMinBalanceSum =
    std::numeric_limits<float>::denorm_min();
static constexpr float kDomeLengthFactor = 3.5f; // FLOAT_00f7c818
static constexpr float kDomeWidthFactor = 3.5f;  // FLOAT_00f7c814
static constexpr float kDomeHeightFactor = 3.0f; // FLOAT_00f7c81c

static inline float Saturate( const float value ) {
    return Clamp( value, 0.0f, 1.0f );
}

static inline uint32_t ToColorChannel( const float value, const float scale ) {
    return static_cast<uint32_t>( static_cast<int32_t>( value * scale ) ) &
           0xff;
}

static inline uint32_t PackRGB( const Eigen::Vector3f &rgb ) {
    return 0xff000000 | ( ToColorChannel( rgb.x(), 255.0f ) << 16 ) |
           ( ToColorChannel( rgb.y(), 255.0f ) << 8 ) |
           ToColorChannel( rgb.z(), 255.0f );
}

static Eigen::Vector3f HeatColor( const float value ) {
    // FUN_0081c850
    if ( value < -1.0f ) {
        const float t = value + 2.0f;
        return Eigen::Vector3f( Saturate( 1.0f - t ), Saturate( t ), 0.0f );
    }
    if ( value < 0.0f ) {
        const float t = value + 1.0f;
        return Eigen::Vector3f( 0.0f, Saturate( 1.0f - t ), Saturate( t ) );
    }
    if ( value < 1.0f ) {
        return Eigen::Vector3f( 0.0f, Saturate( value ),
                                Saturate( 1.0f - value ) );
    }
    const float t = value - 1.0f;
    return Eigen::Vector3f( Saturate( t ), Saturate( 1.0f - t ), 0.0f );
}

static void DrawFlatArrow( DrawList &list,
                           const Eigen::Vector3f &direction,
                           const Eigen::Vector3f &refAxis,
                           const Eigen::Vector3f &origin,
                           const float length,
                           const float width,
                           const float r,
                           const float g,
                           const float b,
                           const float a ) {
    // FUN_0081fae0
    const Eigen::Vector3f side =
        direction.cross( refAxis ).normalized() * ( width * 0.5f );
    const Eigen::Vector3f tip = origin + direction.normalized() * length;
    const Eigen::Vector3f baseA = origin + side;
    const Eigen::Vector3f baseB = origin - side;

    list.setDiffuse( 0, ColorRGBA( ( ToColorChannel( a, 127.0f ) << 24 ) |
                                   ( ToColorChannel( r, 127.0f ) << 16 ) |
                                   ( ToColorChannel( g, 127.0f ) << 8 ) |
                                   ToColorChannel( b, 127.0f ) ) );
    if ( !list.beginPrimitive( ePrimitiveType::PT_TriangleStrip, 6 ) ) {
        return;
    }
    list.pushVertex( tip.x(), tip.y(), tip.z() );
    list.pushVertex( baseA.x(), baseA.y(), baseA.z() );
    list.pushVertex( baseB.x(), baseB.y(), baseB.z() );
    list.pushVertex( tip.x(), tip.y(), tip.z() );
    list.pushVertex( baseB.x(), baseB.y(), baseB.z() );
    list.pushVertex( baseA.x(), baseA.y(), baseA.z() );
    list.commitPrimitive();
}

static void PushCircle( DrawList &list,
                        const float cx,
                        const float cy,
                        const float radius,
                        const int32_t numSegments,
                        const float angleStart,
                        const float angleEnd ) {
    // FUN_00828ce0
    const float step = ( angleEnd - angleStart ) / numSegments;
    float lastX = cx;
    float lastY = cy;
    list.pushVertex( cx, cy, 0.0f );
    for ( float angle = angleStart; angle < angleEnd + step * 0.5f;
          angle += step ) {
        list.pushVertex( cx, cy, 0.0f );
        lastX = cx + std::cos( angle ) * radius;
        lastY = cy - std::sin( angle ) * radius;
        list.pushVertex( lastX, lastY, 0.0f );
    }
    list.pushVertex( lastX, lastY, 0.0f );
}

static inline void
PushRect( DrawList &list, float x0, float y0, float x1, float y1 ) {
    list.pushVertex( x0, y0, 0.0f );
    list.pushVertex( x0, y0, 0.0f );
    list.pushVertex( x1, y0, 0.0f );
    list.pushVertex( x0, y1, 0.0f );
    list.pushVertex( x1, y1, 0.0f );
    list.pushVertex( x1, y1, 0.0f );
}

static inline void PushRect( DrawList &list,
                             const uint32_t color,
                             float x0,
                             float y0,
                             float x1,
                             float y1 ) {
    list.setDiffuse( 0, ColorRGBA( color ) );
    PushRect( list, x0, y0, x1, y1 );
}

static inline void PushLevelBar( DrawList &list,
                                 const float x0,
                                 const float x1,
                                 const float top ) {
    list.pushVertex( x0, top, 0.0f );
    list.pushVertex( x1, top, 0.0f );
    list.pushVertex( x0, 1.0f, 0.0f );
    list.pushVertex( x1, 1.0f, 0.0f );
    list.pushVertex( x1, 1.0f, 0.0f );
}

static void PushDialNeedle( DrawList &list,
                            const float cx,
                            const float cy,
                            const float value,
                            const float length ) {
    constexpr float kDialSweep = 4.18879f;
    const float angle =
        Clamp( kDialSweep - value * kDialSweep, 0.0f, kDialSweep );
    const float s = -std::sin( angle );
    const float c = std::cos( angle );
    list.pushVertex( cx - s * 0.005f, cy + c * 0.005f, 0.0f );
    list.pushVertex( cx - s * 0.005f, cy + c * 0.005f, 0.0f );
    list.pushVertex( cx + s * 0.005f, cy - c * 0.005f, 0.0f );
    list.pushVertex( cx + c * length, cy + s * length, 0.0f );
    list.pushVertex( cx + c * length, cy + s * length, 0.0f );
}

static void DrawLineLoop( DrawList &list,
                          const float ( *pPoints )[2],
                          const int32_t numPoints ) {
    if ( !list.beginPrimitive( ePrimitiveType::PT_LineStrip, numPoints ) ) {
        return;
    }
    for ( int32_t i = 0; i < numPoints; i++ ) {
        list.pushVertex( pPoints[i][0], pPoints[i][1], 0.0f );
    }
    list.commitPrimitive();
}

static void DrawBox( DrawList &list, float x0, float y0, float x1, float y1 ) {
    const float points[5][2] = {
        {x0, y0},
        {x1, y0},
        {x1, y1},
        {x0, y1},
        {x0, y0}
    };
    DrawLineLoop( list, points, 5 );
}

static inline void UpdateSuspensionPeak( float &peak,
                                         const float compression,
                                         const float range ) {
    peak = std::min( peak, compression );
    peak += 0.002f;
    peak = std::min( peak, range );
}

static inline bool SelectSteerHelpColor( const int32_t state,
                                         uint32_t &outColor ) {
    switch ( state ) {
    case 0:
        outColor = 0xffffffff;
        return true;
    case 1:
        outColor = 0xff00ff00;
        return true;
    case 2:
        outColor = 0xff0000ff;
        return true;
    case 3:
        outColor = 0xffff0000;
        return true;
    default:
        return false;
    }
}

void PhysicsVehicle::drawDebugForces( DrawList &list ) const {
    // FUN_008370a0
    list.setIdentityTransform();

    const Matrix4x4f_t &M = physicsMatrix;
    const auto toWorldDir = [&]( float x, float y, float z ) {
        return Eigen::Vector3f(
            TDUMat4x4MulVec( M, Eigen::Vector4f( x, y, z, 0.0f ) ).head<3>() );
    };
    const auto toWorldPoint = [&]( float x, float y, float z ) {
        return Eigen::Vector3f(
            TDUMat4x4MulVec( M, Eigen::Vector4f( x, y, z, 1.0f ) ).head<3>() );
    };
    const Eigen::Vector3f axisX = Eigen::Vector3f::UnitX();
    const Eigen::Vector3f axisY = Eigen::Vector3f::UnitY();
    const Eigen::Vector3f axisZ = Eigen::Vector3f::UnitZ();

    const float vForward = vehicle.ForwardSpeed;
    const float dynamicPressure =
        ( std::fabs( vForward ) > 1.0f )
            ? aeroDensity * vForward * std::fabs( vForward )
            : 0.0f;
    const float aeroLift = -aeroDownArea * dynamicPressure;
    const float aeroDrag =
        -aeroDragArea * gVehicleAeroDragScale * dynamicPressure;

    const Eigen::Vector3f liftDir = toWorldDir( 0.0f, aeroLift, 0.0f );
    const Eigen::Vector3f liftOrigin =
        toWorldPoint( 0.0f, bodyHeight - aeroLift * 0.001f, 0.0f );
    const float liftLength = std::fabs( aeroLift * 0.001f );
    DrawFlatArrow( list, liftDir, axisX, liftOrigin, liftLength, 0.2f, 0.0f,
                   1.0f, 1.0f, 1.0f );
    DrawFlatArrow( list, liftDir, axisZ, liftOrigin, liftLength, 0.2f, 0.0f,
                   1.0f, 1.0f, 1.0f );

    const Eigen::Vector3f dragDir = toWorldDir( 0.0f, 0.0f, aeroDrag );
    const Eigen::Vector3f dragOrigin =
        toWorldPoint( 0.0f, bodyHeight, aeroDrag * -0.001f );
    const float dragLength = std::fabs( aeroDrag * 0.001f );
    DrawFlatArrow( list, dragDir, axisX, dragOrigin, dragLength, 0.2f, 0.0f,
                   1.0f, 1.0f, 1.0f );
    DrawFlatArrow( list, dragDir, axisY, dragOrigin, dragLength, 0.2f, 0.0f,
                   1.0f, 1.0f, 1.0f );

    const float yawRate = getChassisAngularVelocity().y();
    const Eigen::Vector3f yawDir = toWorldDir( yawRate, 0.0f, 0.0f );
    DrawFlatArrow( list, yawDir, axisX, dragOrigin, yawDir.norm(), 0.2f, 1.0f,
                   0.0f, 0.0f, 1.0f );

    for ( int32_t i = 0; i < vehicle.NumWheels; i++ ) {
        const PhysicsWheelState &w = vehicle.Wheels[i];

        if ( w.bGroundContact ) {
            const Eigen::Vector3f contact = w.ContactPoint.head<3>();
            const Eigen::Vector3f force = w.SuspForce.head<3>();
            const float forceLength = force.norm() * 0.001f;
            DrawFlatArrow( list, force, axisX, contact, forceLength, 0.2f, 0.0f,
                           1.0f, 0.0f, 1.0f );
            DrawFlatArrow( list, force, axisZ, contact, forceLength, 0.2f, 0.0f,
                           1.0f, 0.0f, 1.0f );
        }

        const float hubY = wheelAttach[i].y() - prevSuspLength[i];
        Eigen::Vector3f wheelCenter =
            toWorldPoint( wheelAttach[i].x(), hubY, wheelAttach[i].z() );
        const Eigen::Vector3f hub = wheelCenter;
        wheelCenter.y() += 0.1f;

        const Eigen::Vector3f longForce =
            w.ContactLongAxis.head<3>() * ( w.TireForceLong + w.DragLong );
        const Eigen::Vector3f longHeat = HeatColor( w.NormLongClamped );
        DrawFlatArrow( list, longForce, axisY, wheelCenter,
                       std::fabs( w.TireForceLong ) * 0.001f, 0.2f,
                       longHeat.x(), longHeat.y(), longHeat.z(), 1.0f );

        const Eigen::Vector3f latForce =
            w.ContactLatAxis.head<3>() * ( w.TireForceLat + w.DragLat );
        const Eigen::Vector3f latHeat = HeatColor( w.NormLatClamped );
        DrawFlatArrow( list, latForce, axisY, wheelCenter,
                       std::fabs( w.TireForceLat ) * 0.001f, 0.2f, latHeat.x(),
                       latHeat.y(), latHeat.z(), 1.0f );

        DrawFlatArrow( list, toWorldDir( 1.0f, 0.0f, 0.0f ), axisY, hub, 0.5f,
                       0.1f, 0.0f, 1.0f, 1.0f, 1.0f );
        DrawFlatArrow( list, toWorldDir( -1.0f, 0.0f, 0.0f ), axisY, hub, 0.5f,
                       0.1f, 0.0f, 1.0f, 1.0f, 1.0f );
        DrawFlatArrow( list, toWorldDir( 0.0f, 0.0f, 1.0f ), axisY, hub, 0.5f,
                       0.1f, 0.0f, 1.0f, 1.0f, 1.0f );
        DrawFlatArrow( list, toWorldDir( 0.0f, 0.0f, -1.0f ), axisY, hub, 0.5f,
                       0.1f, 0.0f, 1.0f, 1.0f, 1.0f );

        if ( !bIsBike ) {
            const float antiRoll = w.AntiRollForce;
            const Eigen::Vector3f antiRollDir =
                toWorldDir( 0.0f, antiRoll, 0.0f );
            const float antiRollLength = std::fabs( antiRoll ) * 0.001f;
            DrawFlatArrow( list, antiRollDir, axisX, hub, antiRollLength, 0.2f,
                           1.0f, 1.0f, 1.0f, 1.0f );
            DrawFlatArrow( list, antiRollDir, axisZ, hub, antiRollLength, 0.2f,
                           1.0f, 1.0f, 1.0f, 1.0f );
        }
    }
}

void PhysicsVehicle::drawDebugWheelCrosses( DrawList &list ) const {
    // FUN_0084b650 (inlined, flag 0x02)
    const Matrix4x4f_t &M = physicsMatrix;
    const auto drawSegment = [&]( const Eigen::Vector3f &a,
                                  const Eigen::Vector3f &b ) {
        if ( !list.beginPrimitive( ePrimitiveType::PT_LineStrip, 2 ) ) {
            return;
        }
        const Eigen::Vector3f wa = TDUMat4x4MulVec( M, a );
        const Eigen::Vector3f wb = TDUMat4x4MulVec( M, b );
        list.pushVertex( wa.x(), wa.y(), wa.z() );
        list.pushVertex( wb.x(), wb.y(), wb.z() );
        list.commitPrimitive();
    };

    list.setDiffuse( 0, ColorRGBA( 0xffff0000 ) );
    for ( int32_t i = 0; i < vehicle.NumWheels; i++ ) {
        const PhysicsWheelState &w = vehicle.Wheels[i];
        const float radius = w.Radius;
        const float hubY = wheelAttach[i].y() - prevSuspLength[i];
        const float wheelX = wheelAttach[i].x();
        const float wheelZ = wheelAttach[i].z();
        const float outerX = ( w.SideFlag == 0 )
                                 ? wheelX + wheelWidth[i] * 0.5f
                                 : wheelX - wheelWidth[i] * 0.5f;

        drawSegment( Eigen::Vector3f( outerX, hubY - radius, wheelZ ),
                     Eigen::Vector3f( outerX, hubY + radius, wheelZ ) );
        drawSegment( Eigen::Vector3f( outerX, hubY, wheelZ - radius ),
                     Eigen::Vector3f( outerX, hubY, wheelZ + radius ) );
        drawSegment( Eigen::Vector3f( outerX, hubY, wheelZ ),
                     Eigen::Vector3f( 0.0f, hubY, wheelZ ) );
        drawSegment(
            Eigen::Vector3f( wheelX, hubY - radius, wheelZ - radius ),
            Eigen::Vector3f( wheelX, hubY - radius, wheelZ + radius ) );
    }
}

void PhysicsVehicle::drawDebugCameraDome( DrawList &list ) const {
    // FUN_0084b650 (inlined, flag 0x80)
    const float px = physicsMatrix( 3, 0 );
    const float py = physicsMatrix( 3, 1 );
    const float pz = physicsMatrix( 3, 2 );

    const auto pushDomeVertex = [&]( const float x, const float z ) {
        const float y = getCameraDomeHeight(
            Eigen::Vector4f( x, py, z, 1.0f ), kDomeLengthFactor,
            kDomeWidthFactor, kDomeHeightFactor );
        const float delta = y - py;
        const uint32_t red = static_cast<uint32_t>(
            Clamp( 255.0f + delta * -255.0f / 2.0f, 0.0f, 255.0f ) );
        const uint32_t green = static_cast<uint32_t>(
            Clamp( delta * 255.0f / 2.0f, 0.0f, 255.0f ) );
        list.setDiffuse(
            0, ColorRGBA( 0xff000000 | ( red << 16 ) | ( green << 8 ) ) );
        list.pushVertex( x, y, z );
    };

    for ( float x = px - 5.0f; x < px + 5.0f - 0.25f; x += 0.5f ) {
        if ( !list.beginPrimitive( ePrimitiveType::PT_LineStrip, 22 ) ) {
            return;
        }
        for ( float z = pz - 5.0f; z < pz + 5.0f - 0.25f; z += 0.5f ) {
            pushDomeVertex( x, z );
        }
        list.commitPrimitive();
    }

    for ( float z = pz - 5.0f; z < pz + 5.0f - 0.25f; z += 0.5f ) {
        if ( !list.beginPrimitive( ePrimitiveType::PT_LineStrip, 22 ) ) {
            return;
        }
        for ( float x = px - 5.0f; x < px + 5.0f - 0.25f; x += 0.5f ) {
            pushDomeVertex( x, z );
        }
        list.commitPrimitive();
    }
}

void PhysicsVehicle::drawDebugPanel2D( DrawList &list, const bool bCompact ) {
    // FUN_0082a5a0
    static float sPanelState[5] = { 99.0f, 99.0f, 99.0f, 99.0f, 0.9f };
    static float sFilteredLongG = 0.0f;
    static float sFilteredLatG = 0.0f;

    list.setIdentityTransform();

    const int32_t numWheels = vehicle.NumWheels;
    const int32_t axleShift = numWheels / 2 - 1;
    const PhysicsEngineSim &engine = vehicle.Engine;

    if ( list.beginPrimitive( ePrimitiveType::PT_TriangleStrip, 5000 ) ) {
        list.setDiffuse(
            0,
            ColorRGBA( vehicle.bThrottleFloored ? 0xffffc800 : 0xff40ff40 ) );
        PushLevelBar( list, 0.98f, 1.0f, 1.0f - engine.Throttle * 0.1f );

        float top = 1.0f - inputBrake * 0.1f;
        list.pushVertex( 0.96f, top, 0.0f );
        list.setDiffuse(
            0, ColorRGBA( vehicle.bBrakeFloored ? 0xffff0080 : 0xffff4040 ) );
        PushLevelBar( list, 0.96f, 0.98f, top );

        top = 1.0f - vehicle.Clutch.Engagement * 0.1f;
        list.pushVertex( 0.94f, top, 0.0f );
        list.setDiffuse( 0, ColorRGBA( 0xff4040ff ) );
        PushLevelBar( list, 0.94f, 0.96f, top );

        top = 1.0f - getAppliedHandbrake() * 0.1f;
        list.pushVertex( 0.92f, top, 0.0f );
        list.setDiffuse( 0, ColorRGBA( 0xff808080 ) );
        PushLevelBar( list, 0.92f, 0.94f, top );

        const float steerX = 0.5f - filteredSteer * 0.35f;
        uint32_t color = 0;
        if ( SelectSteerHelpColor( steerHelpState, color ) ) {
            list.setDiffuse( 0, ColorRGBA( color ) );
        }
        PushRect( list, steerX - 0.005f, 0.9f, steerX + 0.005f, 0.95f );

        static constexpr uint32_t kShiftStateColors[6] = {
            0xffff0000, 0xff00ff00, 0xff4040ff,
            0xff0000ff, 0xff40ffff, 0xff00ffff };
        const int32_t shiftState = vehicle.GearBox.ShiftState;
        if ( shiftState >= 0 && shiftState < 6 ) {
            list.setDiffuse( 0, ColorRGBA( kShiftStateColors[shiftState] ) );
        }
        PushRect( list, 0.49f, 0.8f, 0.51f, 0.85f );

        static constexpr uint32_t kClutchStateColors[4] = {
            0xffff0000, 0xff0000ff, 0xffffff00, 0xff00ff00 };
        const int32_t clutchState = vehicle.Clutch.State;
        if ( clutchState >= 0 && clutchState < 4 ) {
            list.setDiffuse( 0, ColorRGBA( kClutchStateColors[clutchState] ) );
        }
        PushRect( list, 0.51f, 0.8f, 0.53f, 0.85f );
        PushRect( list, 0.53f, 0.8f, 0.55f, 0.85f );

        float xBase = 0.54f;
        float yBase = 0.8f;
        if ( !bCompact ) {
            const float filter = 1.0f - sPanelState[4];
            sFilteredLongG +=
                ( localAccelerationG.z() - sFilteredLongG ) * filter;
            sFilteredLatG +=
                ( localAccelerationG.x() - sFilteredLatG ) * filter;

            PushRect( list,
                      ( sFilteredLongG <= 0.0f ) ? 0xffff0000 : 0xff00ff00,
                      0.6616667f, 0.6666667f, 0.6716667f,
                      0.6666667f - sFilteredLongG * 0.06666667f );
            PushRect( list, 0xff0000ff, 0.6666667f, 0.6616667f,
                      0.6666667f - sFilteredLatG * 0.06666667f, 0.6716667f );

            if ( numWheels >= 4 ) {
                const auto drawBalanceRow = [&]( const float center,
                                                 const float rowY,
                                                 const float a,
                                                 const float b ) {
                    const float sum = std::fabs( a ) + std::fabs( b );
                    const float x1 =
                        ( sum > 0.0f ) ? center + ( a - b ) * -0.05f /
                                                      Max( sum, kMinBalanceSum )
                                       : center;
                    PushRect( list, center, rowY, x1, rowY + 0.02f );
                };
                const auto setDiffColor = [&]( const int32_t type ) {
                    switch ( type ) {
                    case 1:
                        list.setDiffuse( 0, ColorRGBA( 0xffffffff ) );
                        break;
                    case 2:
                        list.setDiffuse( 0, ColorRGBA( 0xffffff00 ) );
                        break;
                    case 3:
                        list.setDiffuse( 0, ColorRGBA( 0xffff0000 ) );
                        break;
                    default:
                        list.setDiffuse( 0, ColorRGBA( 0xff0000ff ) );
                        break;
                    }
                };
                const PhysicsWheelState *pW = vehicle.Wheels;

                setDiffColor( vehicle.DiffFront.Type );
                drawBalanceRow( 0.15f, 0.0f, pW[0].AngularVel,
                                pW[1].AngularVel );
                drawBalanceRow( 0.15f, 0.02f, pW[0].DriveTorque,
                                pW[1].DriveTorque );
                drawBalanceRow( 0.15f, 0.04f, pW[0].NetTorque,
                                pW[1].NetTorque );

                setDiffColor( vehicle.DiffCenter.Type );
                drawBalanceRow(
                    0.35f, 0.0f, ( pW[0].AngularVel + pW[1].AngularVel ) * 0.5f,
                    ( pW[2].AngularVel + pW[3].AngularVel ) * 0.5f );
                drawBalanceRow( 0.35f, 0.02f,
                                pW[0].DriveTorque + pW[1].DriveTorque,
                                pW[2].DriveTorque + pW[3].DriveTorque );

                setDiffColor( vehicle.DiffRear.Type );
                drawBalanceRow( 0.55f, 0.0f, pW[2].AngularVel,
                                pW[3].AngularVel );
                drawBalanceRow( 0.55f, 0.02f, pW[2].DriveTorque,
                                pW[3].DriveTorque );
                drawBalanceRow( 0.55f, 0.04f, pW[2].NetTorque,
                                pW[3].NetTorque );
            }

            xBase = 0.7f;
            yBase = 0.0f;
        }

        const float loadScale = vehicle.Mass * 5.0f;
        for ( int32_t i = 0; i < numWheels; i++ ) {
            const PhysicsWheelState &w = vehicle.Wheels[i];
            const float x = w.SideFlag * 0.08f + xBase;
            const float y = w.AxleIndex * 0.16f + yBase + 0.04f;
            const float radius =
                Clamp( w.NormalLoad * 0.04f / loadScale, 0.0f, 0.04f );

            list.setDiffuse(
                0, ColorRGBA( PackRGB( HeatColor( w.NormLongClamped ) ) ) );
            PushCircle( list, x, y, radius, 16, 0.0f, kTwoPI );
            list.setDiffuse(
                0, ColorRGBA( PackRGB( HeatColor( w.NormLatClamped ) ) ) );
            PushCircle( list, x, y, radius, 16, 0.0f, kPI );

            constexpr float kTempOptimal = 0.0f;
            constexpr float kTempMin = 0.0f;
            constexpr float kTempMax = 0.0f;
            const float temperature = w.TireTemp;
            Eigen::Vector3f tempColor;
            if ( kTempOptimal > temperature ) {
                const float t =
                    ( temperature - kTempMin ) / ( kTempOptimal - kTempMin );
                tempColor = Eigen::Vector3f( 0.0f, Saturate( t ),
                                             Saturate( 1.0f - t ) );
            } else {
                const float t =
                    ( temperature - kTempMax ) / ( kTempOptimal - kTempMax );
                tempColor = Eigen::Vector3f( Saturate( 1.0f - t ),
                                             Saturate( t ), 0.0f );
            }
            PushRect( list, PackRGB( tempColor ), x - 0.06f, y - 0.025f,
                      x - 0.05f, y + 0.025f );
        }

        constexpr float kBarWidth = 0.0066667f;
        const float xBars = xBase + 0.2f;
        const auto wheelBarHeight = []( const float value ) {
            return Clamp( std::fabs( value ) * 0.04f * 0.00033333f, 0.0f,
                          0.04f );
        };
        for ( int32_t i = 0; i < numWheels; i++ ) {
            const PhysicsWheelState &w = vehicle.Wheels[i];
            const float bx = w.SideFlag * 0.04f + xBars;
            const float yb = w.AxleIndex * 0.08f + yBase + 0.04f;
            const float reactionTorque = ComputeWheelReactionTorque( w, 0.0f );

            PushRect( list, 0xff0000ff, bx,
                      yb - wheelBarHeight( w.DriveTorque ), bx + kBarWidth,
                      yb );
            PushRect( list, 0xffff0000, bx + kBarWidth,
                      yb - wheelBarHeight( reactionTorque ),
                      bx + kBarWidth * 2.0f, yb );
            PushRect( list, 0xff00ff00, bx + 0.013333f,
                      yb - wheelBarHeight( w.BrakeCmdTorque ),
                      bx + 0.013333f + kBarWidth, yb );
            PushRect( list, 0xffffff00, bx + 0.02f,
                      yb - wheelBarHeight( w.EspTorqueOut ),
                      bx + 0.02f + kBarWidth, yb );
        }

        const auto engineBarHeight = []( const float value ) {
            return Clamp( std::fabs( value ) * 0.04f * 0.002f, 0.0f, 0.04f );
        };
        const float ex = ( axleShift & 3 ) * 0.02f + xBars;
        const float eyb = ( 3 >> axleShift ) * 0.04f + yBase + 0.04f;
        constexpr float kEngineBar2 = 0.0f;
        PushRect( list, 0xff0000ff, ex,
                  eyb - engineBarHeight( engine.TorqueOut ), ex + kBarWidth,
                  eyb );
        PushRect( list, 0xffff0000, ex + kBarWidth,
                  eyb - engineBarHeight( kEngineBar2 ), ex + kBarWidth * 2.0f,
                  eyb );

        if ( !bCompact ) {
            for ( int32_t i = 0; i < numWheels; i++ ) {
                const float remaining = prevSuspLength[i] - suspMinLength[i];
                const float range = suspDroopStop[i] - suspMinLength[i];
                UpdateSuspensionPeak( sPanelState[i], remaining, range );

                const float x0 = ( axleShift & i ) * 0.0266667f + 0.01f;
                const float x1 = x0 + 0.0133333f;
                const float yb = ( i >> axleShift ) * 0.2f + 0.2f;
                const float yt = yb - 0.05f;
                PushRect( list, 0xff0000ff, x0, yt, x1, yb );
                PushRect( list, 0xffff0000, x0,
                          yb - ( 1.0f - sPanelState[i] / range ) * 0.1f, x1,
                          yb );
                PushRect( list, 0xff00ff00, x0,
                          yb - ( 1.0f - remaining / range ) * 0.1f, x1, yb );
            }
        }

        PushRect( list, 0xff0000ff, 0.79999995f, 0.405f, 1.0f, 0.545f );

        constexpr float kDialValue = 0.0f;
        list.setDiffuse( 0, ColorRGBA( 0xffffffff ) );
        PushCircle( list, 0.85f, 0.5f, 0.04f, 16, 0.0f, kTwoPI );
        list.setDiffuse( 0, ColorRGBA( 0xffff0000 ) );
        PushDialNeedle( list, 0.85f, 0.5f, kDialValue, 0.04f );
        list.setDiffuse( 0, ColorRGBA( 0xffffffff ) );
        PushCircle( list, 0.95f, 0.5f, 0.04f, 16, 0.0f, kTwoPI );
        list.setDiffuse( 0, ColorRGBA( 0xffff0000 ) );
        PushDialNeedle( list, 0.95f, 0.5f, kDialValue, 0.04f );
        list.setDiffuse( 0, ColorRGBA( 0xffffffff ) );
        PushCircle( list, 0.9f, 0.44f, 0.02f, 16, 0.0f, kTwoPI );
        list.setDiffuse( 0, ColorRGBA( 0xffff0000 ) );
        PushDialNeedle( list, 0.9f, 0.44f, kDialValue * ( 1.0f / 120.0f ),
                        0.02f );

        list.commitPrimitive();
    }

    if ( !bCompact ) {
        list.setDiffuse( 0, ColorRGBA( 0xff40ff40 ) );
        DrawBox( list, 0.98f, 0.9f, 1.0f, 1.0f );
        list.setDiffuse( 0, ColorRGBA( 0xffff4040 ) );
        DrawBox( list, 0.96f, 0.9f, 0.98f, 1.0f );
        list.setDiffuse( 0, ColorRGBA( 0xff4040ff ) );
        DrawBox( list, 0.94f, 0.9f, 0.96f, 1.0f );
        list.setDiffuse( 0, ColorRGBA( 0xff808080 ) );
        DrawBox( list, 0.92f, 0.9f, 0.94f, 1.0f );

        uint32_t color = 0;
        if ( SelectSteerHelpColor( steerHelpState, color ) ) {
            list.setDiffuse( 0, ColorRGBA( color ) );
        }
        DrawBox( list, 0.49f, 0.9f, 0.51f, 0.95f );
        DrawBox( list, 0.14f, 0.9f, 0.86f, 0.95f );

        list.setDiffuse( 0, ColorRGBA( 0xffffff00 ) );
        const float longFrame[5][2] = {
            {0.6616667f, 0.7333333f},
            {0.6716667f, 0.7333333f},
            {0.6716667f, 0.6f      },
            {0.6616667f, 0.6f      },
            {0.6616667f, 0.7333333f}
        };
        DrawLineLoop( list, longFrame, 5 );
        const float latFrame[5][2] = {
            {0.7333333f, 0.6616667f},
            {0.7333333f, 0.6716667f},
            {0.6f,       0.6716667f},
            {0.6f,       0.6616667f},
            {0.7333333f, 0.6616667f}
        };
        DrawLineLoop( list, latFrame, 5 );

        if ( numWheels >= 4 ) {
            const auto drawGroupFrame =
                [&]( const float left, const float center, const float right,
                     const float rowY ) {
                    const float frame[7][2] = {
                        {left,   rowY        },
                        {right,  rowY        },
                        {right,  rowY + 0.02f},
                        {left,   rowY + 0.02f},
                        {left,   rowY        },
                        {center, rowY        },
                        {center, rowY + 0.02f}
                    };
                    DrawLineLoop( list, frame, 7 );
                };
            drawGroupFrame( 0.1f, 0.15f, 0.2f, 0.0f );
            drawGroupFrame( 0.1f, 0.15f, 0.2f, 0.02f );
            drawGroupFrame( 0.1f, 0.15f, 0.2f, 0.04f );
            drawGroupFrame( 0.3f, 0.35f, 0.4f, 0.0f );
            drawGroupFrame( 0.3f, 0.35f, 0.4f, 0.02f );
            drawGroupFrame( 0.5f, 0.55f, 0.6f, 0.0f );
            drawGroupFrame( 0.5f, 0.55f, 0.6f, 0.02f );
            drawGroupFrame( 0.5f, 0.55f, 0.6f, 0.04f );
        }
    }

    const Eigen::Vector4f localVelocity =
        TDUMat4x4MulVec( invChassisMatrix, getChassisVelocity() );
    const Eigen::Vector3f velocityDir = localVelocity.head<3>().normalized();
    if ( list.beginPrimitive( ePrimitiveType::PT_LineStrip, 2 ) ) {
        list.pushVertex( 0.5f, 0.5f, 0.0f );
        list.pushVertex( ( std::sqrt( velocityDir.x() * velocityDir.x() +
                                      velocityDir.z() * velocityDir.z() ) +
                           1.0f ) *
                             0.5f,
                         ( velocityDir.y() + 1.0f ) * 0.5f, 0.0f );
        list.commitPrimitive();
    }

    gEdDebugText.setPosition( 50, 50 );
    gEdDebugText.drawText( " Time no Col= %4.4f", timeSinceHardImpact );
    gEdDebugText.setPosition( 600, 600 );
    gEdDebugText.setColor( DDC_Yellow );
    gEdDebugText.drawText( " G_ Long         = %4.4f", sFilteredLongG );
    gEdDebugText.drawText( " G_ Lat          = %4.4f", sFilteredLatG );
}

void PhysicsVehicle::drawDebugSuspension2D( DrawList &list ) {
    // FUN_00829f70
    static float sPeakRemaining[PhysicsVehicleState::kMaxWheels] = {
        99.0f, 99.0f, 99.0f, 99.0f };
    static float sMaxCompression[PhysicsVehicleState::kMaxWheels] = {};

    constexpr float kBarHeight = 1.0f / 3.0f;
    constexpr float kBarWidth = 1.0f / 60.0f;
    constexpr float kHalfHeight = kBarHeight * 0.5f;
    constexpr float kHalfWidth = kBarWidth * 0.5f;

    list.setIdentityTransform();

    const int32_t numWheels =
        std::min( vehicle.NumWheels, PhysicsVehicleState::kMaxWheels );
    const auto wheelCenterX = [&]( const PhysicsWheelState &w ) {
        return ( w.SideFlag * 2 - 1 ) * 0.25f + 0.5f;
    };
    const auto wheelCenterY = [&]( const PhysicsWheelState &w ) {
        return ( w.AxleIndex * 2 - 1 ) * 0.25f + 0.5f;
    };

    if ( list.beginPrimitive( ePrimitiveType::PT_TriangleStrip, 5000 ) ) {
        for ( int32_t i = 0; i < numWheels; i++ ) {
            const PhysicsWheelState &w = vehicle.Wheels[i];
            const float remaining = prevSuspLength[i] - suspMinLength[i];
            const float range = suspDroopStop[i] - suspMinLength[i];
            UpdateSuspensionPeak( sPeakRemaining[i], remaining, range );

            const float cx = wheelCenterX( w );
            const float cy = wheelCenterY( w );
            const float yTop = cy - kHalfHeight;
            const float yBottom = cy + kHalfHeight;
            const float invRange = 1.0f / range;

            PushRect( list, 0xff0000ff, cx - kBarWidth, yTop, cx + kBarWidth,
                      yBottom );
            PushRect( list, 0xffff0000, cx - kHalfWidth, yTop, cx + kHalfWidth,
                      yBottom - ( 1.0f - invRange * sPeakRemaining[i] ) *
                                    kBarHeight );
            PushRect( list, 0xff00ff00, cx - kHalfWidth * 0.5f, yTop,
                      cx + kHalfWidth * 0.5f,
                      yBottom - ( 1.0f - invRange * remaining ) * kBarHeight );
        }
        list.commitPrimitive();
    }

    const float screenWidth = ( gpRender != nullptr )
                                  ? static_cast<float>( gpRender->getWidth() )
                                  : 0.0f;
    const float screenHeight = ( gpRender != nullptr )
                                   ? static_cast<float>( gpRender->getHeight() )
                                   : 0.0f;

    gEdDebugText.setColor( DDC_White_NoAlpha );
    for ( int32_t i = 0; i < numWheels; i++ ) {
        const PhysicsWheelState &w = vehicle.Wheels[i];
        const float remaining = prevSuspLength[i] - suspMinLength[i];
        const float range = suspDroopStop[i] - suspMinLength[i];
        UpdateSuspensionPeak( sPeakRemaining[i], remaining, range );

        const float compression = suspDroopStop[i] - prevSuspLength[i];
        sMaxCompression[i] = std::max( sMaxCompression[i], compression );
        const float travel = range;

        const float cx = wheelCenterX( w );
        const float cy = wheelCenterY( w );
        gEdDebugText.setPosition(
            static_cast<int32_t>( ( cx + kBarWidth * 1.1f ) * screenWidth ),
            static_cast<int32_t>( ( cy - kHalfHeight ) * screenHeight ) );
        gEdDebugText.drawText( "Spring    %4.0f", suspStiffness[i] );
        gEdDebugText.drawText( "Damper    %4.0f", suspDamping[i] );
        gEdDebugText.drawText( "Length    %4.0fcm", travel * 100.0f );
        gEdDebugText.drawText( "Comp. Len %4.0fcm (%4.0fcm)",
                               compression * 100.0f,
                               sMaxCompression[i] * 100.0f );
        gEdDebugText.drawText( "Comp. Len %3.0f (%3.0f)",
                               compression / travel * 100.0f,
                               sMaxCompression[i] / travel * 100.0f );
    }
}
