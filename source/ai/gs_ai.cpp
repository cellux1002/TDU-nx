#include "shared.h"
#include "gs_ai.h"
#include "core/frame_hitch_tracker.h"

#include "ai/ai_debug_draw.h"
#include "ai/ai_debug_race.h"
#include "ai/ai_path_optimiser.h"
#include "ai/ai_pool.h"
#include "ai/ai_veh_locomotion.h"
#include "ai/ai_vehicle.h"
#include "audio/vehicle/gs_vehicle_sound.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/vehicle/vehicle_base.h"
#include "ai/ai_road_query.h"
#include "ai/roadmap_upgrader.h"
#include "config/gs_config.h"
#include "core/random/bcpl.h"
#include "core/time.h"
#include "database/gs_database.h"
#include "filesystem/gs_file.h"
#include "game/game_object.h"
#include "game/scenaric/game_intro_tutorial.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/gm_base.h"
#include "game/gm_world.h"
#include "game/vehicle/car_state.h"
#include "gs_timer.h"
#include "input/ed_dev.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "player_data/gs_playerdata.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "filesystem/bank.h"

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

GSAI *gpAI = nullptr;

std::vector<std::string> gForcedCarModels; // DAT_010c4018

bool gbDisablePathOpt = false;        // DAT_010e73d2
bool gbDisableObstacleParser = false; // DAT_010e73d3
bool gbForceOptimWhenPaused = false;  // DAT_010e73c5

static constexpr int32_t kNumPathNodes = 0xc00;
static constexpr int32_t kNumRouteElems = 0x400;

static constexpr int32_t kSignalPhaseDurationMs = 20000; // DAT_00faa99c
static constexpr int32_t kSignalOrangeDurationMs = 5000; // DAT_00faa998

static float gSignalSyncTime = -1.0f; // DAT_00fa9094

static AiPool gAiPool;                         // DAT_01451070
static AiBotPersonalities gAiBotPersonalities; // DAT_014775a0
static RandomGen gAiRandom;                    // DAT_00fa9120
AiLODSorter gAiLODSorter;
static AiCullingShape gAiCullingShape = { 100.0f,     250.0f,   200.0f,
                                          kPI / 4.0f, 10000.0f, 62500.0f,
                                          40000.0f }; // DAT_00fa90a0

GSAI gGSAI; // DAT_013a70d0

GSAI::GSAI()
    : GameSystem(),
      roadBuckets(),
      pathPool(),
      pathSolver(),
      floodSolver(),
      pAIPool( &gAiPool ),
      pLODSorter( &gAiLODSorter ),
      pBotPersonalities( &gAiBotPersonalities ),
      pSimBubble( &gAiSimBubble ),
      pRandom( &gAiRandom ),
      roadMap(),
      pedestrianManager(),
      bRoadMapLoaded( false ),
      pRoadMapStream( nullptr ),
      pRoadDetailsStream( nullptr ),
      pUpgradedRoadMap( nullptr ),
      pUpgradedRoadDetails( nullptr ),
      bDisableCops( true ),
      bDisableBots( true ),
      bPauseTraffic( false ),
      pCopManager( &gAiCopMng ),
      pBotManager( &gAiBotManager ),
      bLocationsFromCarState( false ),
      pSignalSyncTime( &gSignalSyncTime ),
      pRace( nullptr ),
      gameSession( this ),
      pPathOptimiser( nullptr ),
      pCullingShape( &gAiCullingShape ),
      pDebugDraw( &gAiDebugDraw ) {
    OTDU_ASSERT( gpAI == nullptr );
    gpAI = this;
    gAiRandom.setSeed( 0x3039 );
}

GSAI::~GSAI() {
    if ( pUpgradedRoadMap != nullptr ) {
        TestDrive::FreeAligned( pUpgradedRoadMap );
    }
    if ( pUpgradedRoadDetails != nullptr ) {
        TestDrive::FreeAligned( pUpgradedRoadDetails );
    }
    if ( pReplayBuffer != nullptr ) {
        TestDrive::FreeAligned( pReplayBuffer );
    }
    gpAI = nullptr;
}

static constexpr uint32_t kAIReplayBufferSize = 0x8c0;

void GSAI::serializeForReplay() {
    // FUN_00968c00
    if ( pReplayBuffer == nullptr ) {
        replayBufferSize = kAIReplayBufferSize;
        pReplayBuffer = TestDrive::AllocAligned( kAIReplayBufferSize );
        if ( pReplayBuffer == nullptr ) {
            return;
        }
    }
    replayBufferSize = 0;
    gEdDev.writeToReplayBuffer(
        reinterpret_cast<uint8_t *>( &replayBufferSize ), sizeof( uint32_t ) );
    gEdDev.writeToReplayBuffer( static_cast<uint8_t *>( pReplayBuffer ),
                                replayBufferSize );
}

void GSAI::unserializeForReplay() {
    // FUN_00968b50
    if ( pReplayBuffer == nullptr ) {
        replayBufferSize = kAIReplayBufferSize;
        pReplayBuffer = TestDrive::AllocAligned( kAIReplayBufferSize );
        if ( pReplayBuffer == nullptr ) {
            return;
        }
    }
    gEdDev.readFromReplayBuffer(
        reinterpret_cast<uint8_t *>( &replayBufferSize ), sizeof( uint32_t ) );
    gEdDev.readFromReplayBuffer( static_cast<uint8_t *>( pReplayBuffer ),
                                 replayBufferSize );
}

uint32_t GetTrafficSignalState( int32_t synchro, float *pSyncTime ) {
    // FUN_0092c470
    const AiRoadMap &roadMap = gGSAI.getRoadMap();
    if ( roadMap.getSizeRoadmap() == 0 || !roadMap.isDetailInstalled() ||
         synchro < 0 || synchro >= roadMap.getNumTrafficSignalTypes() ) {
        return 0;
    }

    // Synchro packs (numPhases, phase): groups of 2, 3, 4... phases laid out
    // back to back.
    int32_t numPhases = 2;
    while ( numPhases <= synchro ) {
        synchro -= numPhases;
        numPhases++;
    }

    float syncTime = gpTimer->GameTotalTime;
    if ( gpCP2PGameService->isInSession() ) {
        const bool bFrozen = gpTimer->GameSpeed <= 0.0f && *pSyncTime >= 0.0f;
        syncTime = bFrozen ? *pSyncTime : GetSessionTime();
    }
    *pSyncTime = syncTime;

    const int32_t cycleTimeMs = static_cast<int32_t>( syncTime * 1000.0f ) %
                                ( kSignalPhaseDurationMs * numPhases );
    if ( cycleTimeMs / kSignalPhaseDurationMs != synchro ) {
        return 1;
    }

    const int32_t phaseTimeLeftMs =
        kSignalPhaseDurationMs - cycleTimeMs % kSignalPhaseDurationMs;
    return ( phaseTimeLeftMs > kSignalOrangeDurationMs ) ? 4 : 2;
}

bool IsAIOnlineSessionWanted() {
    // FUN_00968d90
    static constexpr uint32_t kSoloSpotGameMechID = 0xc0c0;

    bool bOnline = gpPlayerData->isOnline() && gpConfig->bAutoConnectFreeride &&
                   !gpScenaric->isDemoModeActive() && gpOnline != nullptr &&
                   gpOnline->getServices().GameMaster.IP != 0u &&
                   gpPlayerData->getOnlineOp( 0 );
    if ( gpCP2PGameService->isInSession() &&
         gpCP2PGameService->getSessionPlayerCount() > 1 ) {
        bOnline = true;
    }
    const bool bSoloMission =
        gpActiveGameMode != nullptr &&
        gpActiveGameMode->getCurrentGameMode() == GM_Mission &&
        gpActiveGM != nullptr &&
        gpActiveGM->getGameMechID() == kSoloSpotGameMechID;
    return bOnline && !bSoloMission;
}

static Eigen::Quaternionf
NetInterpolationRotation( const Matrix4x4f_t &matrix ) {
    // FUN_00501ac0
    return Eigen::Quaternionf(
               Eigen::Matrix3f( matrix.block<3, 3>( 0, 0 ).transpose() ) )
        .normalized();
}

void AiNetInterpolation::release() {
    // FUN_00920e20
    if ( pCar->getPhysicsVehicle() != nullptr ) {
        pCar->getPhysicsVehicle()->setNetInterpolated( false );
    }
    pCar = nullptr;
}

void AiNetInterpolation::start( CarState *pCarState,
                                const Matrix4x4f_t &oldMatrix,
                                const Eigen::Vector4f &oldVelocity,
                                const Matrix4x4f_t &newMatrix,
                                const Eigen::Vector4f &newVelocity,
                                const int32_t method,
                                const float timeOffset ) {
    // FUN_00921af0
    if ( pCar != nullptr && pCar != pCarState ) {
        release();
    }
    Method = method;
    pCar = pCarState;
    if ( pCar->getPhysicsVehicle() != nullptr ) {
        pCar->getPhysicsVehicle()->setNetInterpolated( true );
    }
    ShiftOrigin = GSPhysics::GetShiftOrigin();
    StartVelocity = oldVelocity;
    StartPosition = oldMatrix.row( 3 ).transpose() - ShiftOrigin;
    StartRotation = NetInterpolationRotation( oldMatrix );

    const float frameStart = gpTimer->GameTotalTime - gpTimer->GameDeltaTime;
    StartTime = frameStart - timeOffset;
    EndTime = StartTime + gAIConfig.NetInterpolationTime;
    retarget( newMatrix, newVelocity, StartTime );
    update( gpTimer->GameDeltaTime, frameStart );
}

void AiNetInterpolation::retarget( const Matrix4x4f_t &matrix,
                                   const Eigen::Vector4f &velocity,
                                   const float time ) {
    // FUN_00921a20
    TargetVelocity = velocity;
    TargetPosition = matrix.row( 3 ).transpose() - ShiftOrigin;
    TargetRotation = NetInterpolationRotation( matrix );
    TargetMatrix = matrix;
    TargetMatrix.row( 3 ) -= ShiftOrigin.transpose();
    TargetTime = time;
    computeCoefficients();
}

void AiNetInterpolation::computeCoefficients() {
    // FUN_009214e0
    EndPosition = TargetMatrix.row( 3 ).transpose() +
                  TargetVelocity * ( EndTime - TargetTime );
    TargetDistance = ( EndPosition - StartPosition ).norm();
    if ( Method == 2 ) {
        // Quintic (minimum jerk) from p0/v0 to p1/v1, zero end accelerations
        const float duration = EndTime - StartTime;
        const float duration3 = duration * duration * duration;
        const float duration4 = duration3 * duration;
        const float duration5 = duration4 * duration;
        const Eigen::Vector4f delta = EndPosition - StartPosition;
        Coefs[0] =
            ( delta * 10.0f -
              ( TargetVelocity * 4.0f + StartVelocity * 6.0f ) * duration ) /
            duration3;
        Coefs[1] =
            ( ( TargetVelocity * 7.0f + StartVelocity * 8.0f ) * duration -
              delta * 15.0f ) /
            duration4;
        Coefs[2] = ( delta * 6.0f -
                     ( TargetVelocity + StartVelocity ) * 3.0f * duration ) /
                   duration5;
    }

    RotationSpline.NumKeys = 2;
    TCBKeyQuat &startKey = RotationSpline.pKeys[0];
    startKey.Position = 0.0f;
    startKey.Quat = StartRotation;
    startKey.T = 0.0f;
    startKey.C = 0.0f;
    startKey.B = 0.0f;
    TCBKeyQuat &endKey = RotationSpline.pKeys[1];
    endKey.Position = 1.0f;
    endKey.Quat = TargetRotation;
    endKey.T = 1.0f;
    endKey.C = 0.0f;
    endKey.B = 0.0f;
    RotationSpline.compute();
}

void AiNetInterpolation::update( const float deltaTime,
                                 const float totalTime ) {
    // FUN_00920e90
    const float time = std::min( totalTime + deltaTime, EndTime );
    const float u = time - StartTime;
    if ( Method == 1 ) {
        // sic: u is in seconds, not normalised by the blend duration
        Position = StartPosition * ( 1.0f - u ) + EndPosition * u;
        Position.w() = 1.0f;
    } else if ( Method == 2 ) {
        const float u3 = u * u * u;
        Position = StartPosition + StartVelocity * u + Coefs[0] * u3 +
                   Coefs[1] * ( u3 * u ) + Coefs[2] * ( u3 * u * u );
        Position.w() = 1.0f;
    }

    // sic: evaluated with u in seconds against keys at 0 and 1
    const Eigen::Quaternionf rotation = RotationSpline.evaluate( u );
    DisplayMatrix = Matrix4x4f_t::Identity();
    DisplayMatrix.block<3, 3>( 0, 0 ) = rotation.toRotationMatrix().transpose();
    DisplayMatrix.row( 3 ) =
        ( Position + ( ShiftOrigin - GSPhysics::GetShiftOrigin() ) )
            .transpose();

    PhysicsVehicle *pPhysics = pCar->getPhysicsVehicle();
    if ( pPhysics != nullptr ) {
        pPhysics->setNetDisplaySourceMatrix( DisplayMatrix );
    }
    if ( deltaTime + time >= EndTime ) {
        release();
    }
}

void AiNetInterpolationPool::initialize() {
    // FUN_00921310
    for ( AiNetInterpolation &slot : Slots ) {
        slot = AiNetInterpolation();
        slot.RotationSpline.initialize( 4 );
    }
    bInitialized = true;
}

void AiNetInterpolationPool::terminate() {
    // FUN_00921290
    for ( AiNetInterpolation &slot : Slots ) {
        if ( slot.pCar != nullptr ) {
            slot.release();
        }
    }
    bInitialized = false;
}

void AiNetInterpolationPool::tick( const float deltaTime,
                                   const float totalTime ) {
    // FUN_00921240
    if ( !bInitialized ) {
        return;
    }
    const bool bAnyActive = std::any_of(
        std::begin( Slots ), std::end( Slots ),
        []( const AiNetInterpolation &slot ) { return slot.pCar != nullptr; } );
    if ( !bAnyActive ) {
        return;
    }
    PhysicsLock lock; // OpenTDU: the display source is read by the physics
                      // thread
    for ( AiNetInterpolation &slot : Slots ) {
        if ( slot.pCar != nullptr ) {
            slot.update( deltaTime, totalTime );
        }
    }
}

int32_t AiNetInterpolationPool::getNumActive() const {
    return int32_t( std::count_if( std::begin( Slots ), std::end( Slots ),
                                   []( const AiNetInterpolation &slot ) {
                                       return slot.pCar != nullptr;
                                   } ) );
}

AiNetInterpolation *
AiNetInterpolationPool::acquire( CarState *pCarState,
                                 const Matrix4x4f_t &oldMatrix,
                                 const Eigen::Vector4f &oldVelocity,
                                 const Matrix4x4f_t &newMatrix,
                                 const Eigen::Vector4f &newVelocity,
                                 const float timeOffset ) {
    // FUN_00921c40
    AiNetInterpolation *pSlot = nullptr;
    for ( AiNetInterpolation &slot : Slots ) {
        if ( slot.pCar != nullptr && slot.pCar == pCarState ) {
            pSlot = &slot;
            break;
        }
    }
    if ( pSlot == nullptr ) {
        for ( AiNetInterpolation &slot : Slots ) {
            if ( slot.pCar == nullptr ) {
                pSlot = &slot;
                break;
            }
        }
    }
    if ( pSlot == nullptr ) {
        pSlot = &Slots[0];
    }
    pSlot->start( pCarState, oldMatrix, oldVelocity, newMatrix, newVelocity,
                  gAIConfig.NetInterpolationMethod, timeOffset );
    return pSlot;
}

void AiDistribution::initialize() {
    // FUN_00916280
    if ( bInitialized ) {
        return;
    }
    LastRunTime = gpTimer->GameTotalTime;
    bInitialized = true;
}

void AiDistribution::tick( const float deltaTime, const float totalTime ) {
    // FUN_00916ad0
    if ( deltaTime <= 0.0f || gpCP2PGameService->getLocalPlayer() == nullptr ) {
        return;
    }
    if ( LastRunTime > totalTime ||
         totalTime - LastRunTime > gAIConfig.NetDistributionPeriod ) {
        distribute( totalTime );
        LastRunTime = totalTime;
    }
}

static void MergeAIGroups( const int32_t from, const int32_t into ) {
    // FUN_00916070
    CP2PGameService *pService = gpCP2PGameService;
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer != nullptr && pPlayer->getAIGroup() == from ) {
            pPlayer->setAIGroup( into );
            pPlayer->setAIGroupLeader( false );
        }
    }
}

static void UniteAIGroups( const int32_t first, const int32_t second ) {
    // FUN_00916440
    CP2PGameService *pService = gpCP2PGameService;
    const int32_t firstGroup = pService->getPlayer( first )->getAIGroup();
    const int32_t secondGroup = pService->getPlayer( second )->getAIGroup();
    if ( secondGroup >= firstGroup ) {
        MergeAIGroups( secondGroup, firstGroup );
    } else {
        MergeAIGroups( firstGroup, secondGroup );
    }
}

static void ResetAIGroups() {
    // FUN_00916220
    CP2PGameService *pService = gpCP2PGameService;
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer != nullptr ) {
            pPlayer->setAIGroup( i );
            pPlayer->setAIGroupLeader( true );
        }
    }
}

static void CountAIGroups() {
    // FUN_00916130
    CP2PGameService *pService = gpCP2PGameService;
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer != nullptr ) {
            pPlayer->setAIGroupLeader( false );
            pPlayer->setAIGroupMemberCount( 0 );
        }
    }
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer == nullptr ) {
            continue;
        }
        if ( pPlayer->getAIGroup() == i ) {
            pPlayer->setAIGroupMemberCount( pPlayer->getAIGroupMemberCount() +
                                            1 );
            pPlayer->setAIGroupLeader( true );
        } else {
            P2PPlayer *pLeader = pService->getPlayer( pPlayer->getAIGroup() );
            pLeader->setAIGroupMemberCount( pLeader->getAIGroupMemberCount() +
                                            1 );
        }
    }
}

static bool IsLocalAIGroupLeader() {
    CP2PGameService *pService = gpCP2PGameService;
    return pService->getLocalPlayer()->getAIGroup() ==
           pService->getLocalPlayerIndex();
}

static int32_t GetLocalAIGroupMemberCount() {
    // FUN_00915f20
    CP2PGameService *pService = gpCP2PGameService;
    if ( pService == nullptr ) {
        return 0;
    }
    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return 0;
    }
    P2PPlayer *pLeader = pService->getPlayer( pLocal->getAIGroup() );
    return ( pLeader != nullptr ) ? pLeader->getAIGroupMemberCount() : 0;
}

static int32_t GetGroupTrafficRoom() {
    // FUN_00918010
    AiPool *pPool = gpAI->getAIPool();
    const int32_t numTraffic =
        pPool
            ->getList( AiPool::AVL_FirstCategory +
                       static_cast<int32_t>( eAiVehicleCategory::AVC_Traffic ) )
            .Count;
    return std::max( pPool->getMaxTraffic() - numTraffic, 0 );
}

P2PPlayer *AiDistribution::nextGroupMember() {
    // FUN_00915fa0
    CP2PGameService *pService = gpCP2PGameService;
    if ( pService == nullptr ) {
        return nullptr;
    }
    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal == nullptr ) {
        return nullptr;
    }
    if ( pService->getMaxPlayers() <= 0 ) {
        return pLocal;
    }
    const int32_t start = MemberCursor;
    while ( true ) {
        P2PPlayer *pCandidate = pService->getPlayer( MemberCursor );
        if ( pCandidate != nullptr &&
             pCandidate->getAIGroup() != pLocal->getAIGroup() ) {
            pCandidate = nullptr;
        }
        MemberCursor = ( MemberCursor + 1 ) % pService->getMaxPlayers();
        if ( MemberCursor == start ) {
            return pLocal;
        }
        if ( pCandidate != nullptr ) {
            return pCandidate;
        }
    }
}

void AiDistribution::sendSpawnCredits() {
    // FUN_009166f0
    if ( !IsLocalAIGroupLeader() ) {
        return;
    }
    int32_t remaining = GetGroupTrafficRoom();
    const int32_t numMembers = GetLocalAIGroupMemberCount();
    if ( remaining <= 0 || numMembers <= 0 ) {
        return;
    }
    const int32_t share = remaining / numMembers;
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    do {
        P2PPlayer *pMember = nextGroupMember();
        if ( pMember == nullptr ) {
            return;
        }
        int32_t credits = remaining;
        if ( remaining > 1 && share + 1 <= remaining ) {
            credits = share + 1;
        }
        if ( pMember == pLocal ) {
            gpAI->getSimBubble().setOnlineSpawnCredits( credits );
            OTDU_LOG_DEBUG( "credits=%d (leader)\n", credits );
        } else {
            edStore &message = gGameObjectDico.beginNetMessage();
            message.writeInteger(
                int32_t( GameObjectDico::kGroupActionNetID ) );
            message.writeByte( GameObjectDico::NA_SpawnCredits );
            message.writeByte( uint8_t( credits ) );
            gGameObjectDico.sendNetMessage( pMember );
        }
        remaining -= credits;
    } while ( remaining > 0 );
}

void AiDistribution::sendTemplates() {
    // FUN_009164b0
    if ( !IsLocalAIGroupLeader() ) {
        return;
    }
    edStore &message = gGameObjectDico.beginNetMessage();
    message.writeInteger( int32_t( GameObjectDico::kGroupActionNetID ) );
    message.writeByte( GameObjectDico::NA_TrafficTemplates );
    gpAI->getAIPool()->getTraffic().writeLoadedTemplates( message );
    gGameObjectDico.sendNetMessage( nullptr );
}

void AiDistribution::sendOwnership() {
    // FUN_00916820
    if ( !IsLocalAIGroupLeader() ) {
        return;
    }
    edStore &message = gGameObjectDico.beginNetMessage();
    message.writeInteger( int32_t( GameObjectDico::kGroupActionNetID ) );
    message.writeByte( GameObjectDico::NA_Ownership );
    gpAI->getAIPool()->writeOwnershipTable( message );
    gGameObjectDico.sendNetMessage( nullptr );
}

bool AiDistribution::IsNearGroupMember( const int32_t senderIndex,
                                        const Eigen::Vector4f &position ) {
    // FUN_009162a0
    static constexpr float kGroupRadiusScaleSq = 4.0f; // DAT_00f418d4

    CP2PGameService *pService = gpCP2PGameService;
    const float bubbleRadius = gpAI->getSimBubble().getRadius();
    const float groupRadiusSq =
        bubbleRadius * bubbleRadius * kGroupRadiusScaleSq;
    P2PPlayer *pSender = pService->getPlayer( senderIndex );
    if ( pSender == nullptr ) {
        return false;
    }
    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal != nullptr && pLocal->getAIGroup() != pSender->getAIGroup() ) {
        return false;
    }
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pPlayer = pService->getPlayer( i );
        if ( pPlayer == nullptr ||
             pPlayer->getAIGroup() != pSender->getAIGroup() ||
             pPlayer->getCarState() == nullptr ) {
            continue;
        }
        const Eigen::Vector4f carPosition =
            pPlayer->getCarState()->getWorldMatrix().row( 3 ).transpose();
        if ( ( carPosition - position ).squaredNorm() <= groupRadiusSq ) {
            return true;
        }
    }
    return false;
}

void AiDistribution::distribute( const float totalTime ) {
    // FUN_009168a0
    static constexpr float kGroupRadiusScaleSq = 4.0f; // DAT_00f418d4

    (void)totalTime;
    CP2PGameService *pService = gpCP2PGameService;
    ResetAIGroups();
    const float bubbleRadius = gpAI->getSimBubble().getRadius();
    const float groupRadiusSq =
        bubbleRadius * bubbleRadius * kGroupRadiusScaleSq;
    for ( int32_t i = 0; i < pService->getMaxPlayers(); i++ ) {
        P2PPlayer *pFirst = pService->getPlayer( i );
        if ( pFirst == nullptr || !pFirst->isActive() ||
             pFirst->getCarState() == nullptr ) {
            continue;
        }
        const Eigen::Vector4f firstPosition =
            pFirst->getCarState()->getWorldMatrix().row( 3 ).transpose();
        for ( int32_t j = 0; j < i; j++ ) {
            P2PPlayer *pSecond = pService->getPlayer( j );
            if ( pSecond == nullptr || !pSecond->isActive() ||
                 pSecond->getCarState() == nullptr ) {
                continue;
            }
            const Eigen::Vector4f secondPosition =
                pSecond->getCarState()->getWorldMatrix().row( 3 ).transpose();
            if ( ( firstPosition - secondPosition ).squaredNorm() <
                 groupRadiusSq ) {
                UniteAIGroups( j, i );
            }
        }
    }
    CountAIGroups();

    P2PPlayer *pLocal = pService->getLocalPlayer();
    if ( pLocal != nullptr ) {
        const int32_t leader = pLocal->getAIGroup();
        P2PPlayer *pLeader = pService->getPlayer( leader );
        const int32_t members =
            ( pLeader != nullptr ) ? pLeader->getAIGroupMemberCount() : 0;
        if ( leader != LastLeader || members != LastMembers ) {
            LastLeader = leader;
            LastMembers = members;
            OTDU_LOG_DEBUG( "AI group leader=%d members=%d\n", leader,
                            members );
        }
    }

    sendTemplates();
    sendOwnership();
    sendSpawnCredits();
}

void AiDistribution::forceDistribute() {
    // FUN_00916a80
    const float time = static_cast<float>( CP2PGameService::GetTimeSeconds() );
    if ( gpCP2PGameService != nullptr &&
         gpCP2PGameService->getLocalPlayer() != nullptr ) {
        distribute( time );
        LastRunTime = time;
    }
}

void GSAI::scheduleTrafficResume( const uint32_t delayMs ) {
    // FUN_00968b30
    TrafficResumeDelayMs = delayMs;
    TrafficResumeStartMs = GetTickCountMs();
    bTrafficResumePending = true;
}

void GSAI::onRemotePlayerJoined() {
    // FUN_00969210
    const float now = static_cast<float>( CP2PGameService::GetTimeSeconds() );
    pSimBubble->setOnlineSpawnCredits( 0 );
    distribution.tick( 1.0f, now );
    claimTrafficAndDistribute();
}

void GSAI::claimTrafficAndDistribute() {
    // FUN_00969110
    pAIPool->claimUnownedTraffic();
    const float now = static_cast<float>( CP2PGameService::GetTimeSeconds() );
    if ( gpCP2PGameService != nullptr &&
         gpCP2PGameService->getLocalPlayer() != nullptr ) {
        distribution.distribute( now );
        distribution.LastRunTime = now;
    }
}

bool GSAI::initialize( TestDriveGameInstance * ) {
    // FUN_00969900
    loadAIConfig();
    loadBotPersonalities();
    pAIPool->initialize();
    pathPool.initialize( kNumPathNodes, kNumRouteElems );
    roadBuckets.initialize( &roadMap, &gpPhysics->getRoadPhantomManager() );
    pLODSorter->Nodes.fill( AiLODSorter::Node{ nullptr, 0.0f, nullptr } );
    pLODSorter->LastLODTime = -1.0f;
    pDebugDraw->createBackground();
    pathSolver.initialize( &pathPool );
    floodSolver.initialize( &pathPool );
    pCopManager->initialize();
    pBotManager->initialize();
    gAiPathOptimiser.initialize();
    pPathOptimiser = &gAiPathOptimiser;
    pSimBubble->initialize();
    distribution.initialize();
    netInterpolationPool.initialize();
    pedestrianManager.initialize();
    return true;
}

void GSAI::tick( float totalTime, float deltaTime ) {
    // FUN_00969e70
    static constexpr float kMaxDeltaTime = 0.06f; // DAT_00f41e08

    const bool bWasOnlineSession = bOnlineSession;
    bOnlineSession = IsAIOnlineSessionWanted();
    if ( bOnlineSession != bWasOnlineSession ) {
        OTDU_LOG_DEBUG( "GSAI online session=%d\n", bOnlineSession ? 1 : 0 );
    }
    const float dt = std::min( deltaTime, kMaxDeltaTime );
    if ( !bRoadMapLoaded || bLocationsFromCarState ) {
        return;
    }

    if ( bTrafficResumePending &&
         TrafficResumeStartMs + TrafficResumeDelayMs < GetTickCountMs() ) {
        pAIPool->setTrafficPaused( false );
        pAIPool->setField0x7C( true );
        distribution.forceDistribute();
        bTrafficResumePending = false;
    }
    const bool bCopsWanted = !bDisableCops && !bOnlineSession && !bPauseTraffic;
    if ( bCopsWanted ) {
        pCopManager->setEnabled( true );
    } else if ( pCopManager->isEnabled() ) {
        pCopManager->setEnabled( false );
        pAIPool->removeCops();
    }

    const bool bBotsWanted =
        ( !bDisableBots && !bOnlineSession && !bPauseTraffic ) ||
        gbForceBotsEnabled;
    if ( bBotsWanted ) {
        pBotManager->setActive( true );
    } else if ( pBotManager->isActive() ) {
        pBotManager->setActive( false );
        pAIPool->removeBots();
    }

    {
        ScopedHitchTrace tracePool( "ai.pool", 2.0 );
        pAIPool->tick( dt, totalTime );
    }
    TickAiDebugOverlay( dt, totalTime );
    DrawList *pGameObjectsDebugDrawList = nullptr;
    if ( gDistributionZoneDebugDraw && gDisplayGameObjects ) {
        pGameObjectsDebugDrawList = pDebugDraw->pDrawList;
    }
    {
        ScopedHitchTrace traceDico( "ai.gamedico", 2.0 );
        gGameObjectDico.updateLocations( dt, pGameObjectsDebugDrawList );
    }
    {
        ScopedHitchTrace traceBubble( "ai.bubble", 2.0 );
        pSimBubble->tick( dt, totalTime );
    }
    {
        ScopedHitchTrace traceDistrib( "ai.distrib", 2.0 );
        distribution.tick( dt, totalTime );
    }
    gAiDebugRace.tick();
    netInterpolationPool.tick( dt, totalTime );
    if ( gpTimer->GameSpeed != 0.0f && dt != 0.0f ) {
        ScopedHitchTrace traceCops( "ai.cops", 2.0 );
        pCopManager->tick();
        ScopedHitchTrace traceBots( "ai.bots", 2.0 );
        pBotManager->tick();
    }
    if ( ( dt > 0.0f || gbForceOptimWhenPaused ) &&
         pPathOptimiser != nullptr ) {
        ScopedHitchTrace traceOpt( "ai.pathopt", 2.0 );
        pPathOptimiser->tick();
    }
}

void GSAI::draw( float deltaTime ) {
    // FUN_00969260
    (void)deltaTime;
    if ( bRoadMapLoaded ) {
        SubmitAiDebugDrawLists();
    }
}

void GSAI::terminate() {
    if ( pPathOptimiser != nullptr ) {
        pPathOptimiser->release();
        pPathOptimiser = nullptr;
    }
    pedestrianManager.terminate();
    netInterpolationPool.terminate();
    pCopManager->terminate();
    pDebugDraw->release();
    pDebugDraw->releaseBackground();
    roadBuckets.terminate();
}

void GSAI::reset() {
    // FUN_00969c10
    setTrafficCategories( true, 0u );
    pAIPool->setTrafficPaused( true );
    pCopManager->reset();
    CarState *pPlayerCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pPlayerCar != nullptr ) {
        pPlayerCar->clearAILockFlags( CarState::kAILockArrest );
    }
}

void GSAI::pause() {
    // FUN_00968ea0
    pAIPool->setTrafficPaused( true );
}

void GSAI::broadcastRaceMessage( const AiRaceMessage &message ) {
    // FUN_00968ed0
    auto dispatch = [&message]( AiVehicle *pVehicle ) {
        if ( pVehicle->getBehaviour() != nullptr ) {
            pVehicle->getBehaviour()->onRaceMessage( message );
        }
        if ( pVehicle->getController() != nullptr ) {
            pVehicle->getController()->onRaceMessage( message );
        }
    };

    AiVehicleList &opponents = pAIPool->getList(
        AiPool::AVL_FirstCategory +
        static_cast<int32_t>( eAiVehicleCategory::AVC_Opponent ) );
    for ( int32_t i = 0; i < opponents.Count; i++ ) {
        dispatch( opponents.Items[i] );
    }

    AiVehicleList &network = pAIPool->getList(
        AiPool::AVL_FirstCategory +
        static_cast<int32_t>( eAiVehicleCategory::AVC_Network ) );
    if ( network.Count != 0 ) {
        dispatch( network.Items[0] );
    }
}

void GSAI::setOpponentsHidden( const bool bHidden ) {
    // FUN_00968f60
    pLODSorter->bNoOpponentPhysics = bHidden;

    AiVehicleList &opponents = pAIPool->getList(
        AiPool::AVL_FirstCategory +
        static_cast<int32_t>( eAiVehicleCategory::AVC_Opponent ) );
    for ( int32_t i = 0; i < opponents.Count; i++ ) {
        AiVehicle *pOpponent = opponents.Items[i];
        if ( pOpponent == nullptr ) {
            continue;
        }
        CarState *pCarState = pOpponent->getCarState();
        VehicleBase *pVehicle = ( pCarState != nullptr )
                                    ? pCarState->getVehicleInstance()
                                    : nullptr;
        EntityDriver *pDriver =
            ( pCarState != nullptr ) ? pCarState->getDriver() : nullptr;
        VehicleSoundInstance *pSound =
            ( pCarState != nullptr ) ? pCarState->getVehicleSound() : nullptr;

        if ( bHidden ) {
            if ( pOpponent->getLocomotion() != nullptr ) {
                pOpponent->getLocomotion()->setPhysicsActive( false, false );
            }
            if ( pVehicle != nullptr ) {
                pVehicle->setShouldDraw( false );
            }
            if ( pDriver != nullptr ) {
                pDriver->removeInstanceReference();
            }
            if ( pSound != nullptr ) {
                pSound->Model.pause();
            }
        } else {
            if ( pVehicle != nullptr ) {
                pVehicle->setShouldDraw( true );
            }
            if ( pDriver != nullptr ) {
                pDriver->addInstanceReference();
            }
            if ( pSound != nullptr ) {
                pSound->Model.resume();
            }
        }
    }
}

void GSAI::loadBotPersonalities() {
    // FUN_00969610
    char path[256];
    snprintf( path, sizeof( path ), "%sDataBase/AIBotPers.xml",
              gpConfig->getResRootPath() );

    void *pContent = nullptr;
    uint32_t contentSize = 0;
    if ( gpFile->loadFile( path, &pContent, &contentSize ) ) {
        uint32_t remainingBytes = 0;
        Bank::DecryptTEA( pContent, contentSize, &remainingBytes );
        const int32_t numPatterns =
            pBotPersonalities->parse( static_cast<const char *>( pContent ) );
        OTDU_LOG_INFO( "AI bot personalities loaded (%d patterns)\n",
                       numPatterns );
    }
    if ( pContent != nullptr ) {
        TestDrive::Free( pContent );
    }
}

void GSAI::loadAIConfig() {
    // FUN_009696f0
    char path[256];
    snprintf( path, sizeof( path ), "%sDataBase/AIConfig.xml",
              gpConfig->getResRootPath() );

    void *pContent = nullptr;
    uint32_t contentSize = 0;
    if ( gpFile->loadFile( path, &pContent, &contentSize ) ) {
        uint32_t remainingBytes = 0;
        Bank::DecryptTEA( pContent, contentSize, &remainingBytes );
        gAIConfig.parse( static_cast<const char *>( pContent ) );
        OTDU_LOG_INFO( "AI config loaded (%d zones, %d vehicle physics)\n",
                       gAIConfig.NumZones, gAIConfig.NumVehiclePhysics );
    }
    if ( pContent != nullptr ) {
        TestDrive::Free( pContent );
    }

    if ( gForcedCarModels.empty() ) {
        return;
    }

    for ( AIZone &zone : gAIConfig.Zones ) {
        for ( AIZoneVehicle &vehicle : zone.Vehicles ) {
            vehicle.Frequency = 0.0f;
        }
    }

    for ( const std::string &forcedModel : gForcedCarModels ) {
        if ( forcedModel.empty() ) {
            continue;
        }

        // The last character of the model name is the version
        const std::string model =
            forcedModel.substr( 0, forcedModel.size() - 1 );
        const std::string version =
            forcedModel.substr( forcedModel.size() - 1 );
        const int32_t vehicleId = gpDatabase->getVehicleId(
            "TRAFFIC", model.c_str(), version.c_str(), nullptr );
        for ( AIZone &zone : gAIConfig.Zones ) {
            for ( AIZoneVehicle &vehicle : zone.Vehicles ) {
                if ( vehicle.DatabaseId == vehicleId ) {
                    vehicle.Frequency = 1.0f;
                }
            }
        }
    }
}

void GSAI::loadRoadMap( Bank &levelBank ) {
    // FUN_00969060
    if ( bRoadMapLoaded ) {
        return;
    }

    uint32_t roadMapSize = 0;
    uint32_t roadDetailsSize = 0;
    pRoadMapStream = levelBank.getFirstEntry(
        AG_AIRoadMap, static_cast<eAssetType>( 0 ), &roadMapSize );
    pRoadDetailsStream = levelBank.getFirstEntry(
        AG_AIRoadMap, static_cast<eAssetType>( 1 ), &roadDetailsSize );
    if ( pRoadMapStream == nullptr || pRoadDetailsStream == nullptr ) {
        return;
    }

#if OTDU_64_BITS
    size_t upgradedRoadMapSize = 0;
    size_t upgradedRoadDetailsSize = 0;
    pUpgradedRoadMap = UpgradeRoadMapStream( pRoadMapStream, roadMapSize,
                                             &upgradedRoadMapSize );
    pUpgradedRoadDetails = UpgradeRoadDetailsStream(
        pRoadDetailsStream, roadDetailsSize, &upgradedRoadDetailsSize );
    if ( pUpgradedRoadMap == nullptr || pUpgradedRoadDetails == nullptr ) {
        OTDU_LOG_ERROR( "Failed to upgrade the AI roadmap!\n" );
        return;
    }
    pRoadMapStream = pUpgradedRoadMap;
    pRoadDetailsStream = pUpgradedRoadDetails;
    roadMapSize = static_cast<uint32_t>( upgradedRoadMapSize );
    roadDetailsSize = static_cast<uint32_t>( upgradedRoadDetailsSize );
#endif

    roadMap.reset();
    roadMap.load( pRoadMapStream, roadMapSize );
    roadMap.installDetails( pRoadDetailsStream, roadDetailsSize );
    bRoadMapLoaded = true;
    roadBuckets.build();

    OTDU_LOG_INFO( "AI roadmap loaded (%d roads)\n", roadMap.getNumRoads() );
}

void GSAI::resumeTraffic( const Eigen::Vector4f *pBubblePosition ) {
    // FUN_00968e40
    pAIPool->setTrafficPaused( false );
    pAIPool->setField0x7C( true );
    pAIPool->setField0x85( true );
    bPauseTraffic = false;

    if ( pBubblePosition != nullptr ) {
        pSimBubble->setPosition( *pBubblePosition );
    }
}

void GSAI::setCopsLevel( const float scale,
                         const bool bHighLevel,
                         const bool bMaxLevel ) {
    // FUN_00969540
    if ( scale <= 0.0f ) {
        bDisableCops = true;
        pCopManager->setEnabled( false );
        pAIPool->removeCops();
    } else {
        bDisableCops = false;
    }
    pAIPool->setPoliceScale( scale );
    pAIPool->setForceDensity( true );
    pCopManager->setLevel( bHighLevel, bMaxLevel );
}

void GSAI::setTrafficCategories( const bool bResetPool,
                                 const uint32_t categoryMask ) {
    // FUN_00969b50 / FUN_016adb51
    static constexpr uint32_t kCategoryOpponents = 1;
    static constexpr uint32_t kCategoryParked = 2;
    static constexpr uint32_t kCategoryCops = 4;
    static constexpr uint32_t kCategoryBots = 8;

    pAIPool->setField0x7C( false );
    if ( categoryMask == 0u ) {
        pAIPool->removeAllVehicles( bResetPool );
    } else {
        if ( ( categoryMask & kCategoryCops ) == 0u ) {
            pCopManager->setEnabled( false );
            pAIPool->removeCops();
            bPauseTraffic = true;
            pAIPool->setField0x85( false );
        }
        if ( ( categoryMask & kCategoryBots ) == 0u ) {
            pBotManager->setActive( false );
            pAIPool->removeBots();
            bPauseTraffic = true;
        }
        if ( ( categoryMask & kCategoryParked ) == 0u ) {
            pAIPool->removeParkedVehicles();
        }
        if ( ( categoryMask & kCategoryOpponents ) == 0u ) {
            pAIPool->removeOpponents();
        }
        pAIPool->removeTraffic();
    }
    pAIPool->setTrafficPaused( true );
}

bool GSAI::spawnDebugTraffic() {
    static constexpr float kSpawnAheadDistance = 80.0f;

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( !bRoadMapLoaded || pLocalCar == nullptr ) {
        return false;
    }

    const Matrix4x4f_t &carMatrix = pLocalCar->getWorldMatrix();
    const Eigen::Vector4f position =
        carMatrix.row( 3 ).transpose() +
        carMatrix.row( 2 ).transpose() * kSpawnAheadDistance;

    AiRoadLocation location;
    if ( !ProjectOnRoad( position, nullptr, nullptr, false, &location ) ||
         location.It.pRoad == nullptr ) {
        OTDU_LOG_WARN( "No road to spawn a traffic car on\n" );
        return false;
    }
    return pAIPool->spawnTrafficOnRoad( location.It, false );
}

void GSAI::drawDebug( float deltaTime ) {
    (void)deltaTime;

    AiPoolTraffic &traffic = pAIPool->getTraffic();
    ImGui::SeparatorText( "Traffic" );
    ImGui::Text(
        "Zone %d | templates %d loaded, %d loading, %d total",
        pSimBubble->getCurrentZoneIndex(), traffic.getNumLoadedTemplates(),
        traffic.getNumLoadingTemplates(), traffic.getNumTotalTemplates() );
    ImGui::Text(
        "AI vehicles %d | spawn request state %d", pAIPool->getVehicles().Count,
        static_cast<int32_t>( pAIPool->getSpawnRequest().getState() ) );

    if ( ImGui::Button( "Spawn traffic car ahead" ) ) {
        spawnDebugTraffic();
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Spawn parked car ahead" ) ) {
        spawnDebugParked();
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Remove traffic" ) ) {
        pAIPool->removeTraffic();
    }

    ImGui::SeparatorText( "Bots" );
    ImGui::Text( "Bots %d / wanted %d (max %d, limited %d) | manager %s",
                 pAIPool->getNumBots(), pBotManager->getWantedCount(),
                 gAIConfig.MaxNumBots, gAIConfig.MaxNumBotsLimited,
                 pBotManager->isActive() ? "active" : "inactive" );
    ImGui::Text( "EnableBots %d | disabled %d | traffic paused %d | tutorial "
                 "step %d | can spawn %d",
                 gAIConfig.bEnableBots ? 1 : 0, bDisableBots ? 1 : 0,
                 bPauseTraffic ? 1 : 0,
                 gpScenaric->getIntroTutorial().getStep(),
                 pBotManager->canSpawn() ? 1 : 0 );
    ImGui::Checkbox( "Force bots enabled", &gbForceBotsEnabled );
    ImGui::SameLine();
    if ( ImGui::Button( "Remove bots" ) ) {
        pAIPool->removeBots();
    }

    gAiDebugRace.drawDebug();

    ImGui::SeparatorText( "Network" );
    if ( ImGui::Button( "Start Network Test" ) ) {
        gGameObjectDico.resetNetTest( GameObjectDico::NTS_Sender );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Stop Network Test" ) ) {
        gGameObjectDico.resetNetTest( GameObjectDico::NTS_Stopped );
    }
    const GameObjectDico::NetTest &netTest = gGameObjectDico.getNetTest();
    ImGui::Text( "Net test state %d | clock %llu ms | sent %d", netTest.State,
                 static_cast<unsigned long long>( netTest.ClockMs ),
                 netTest.Counter );
    ImGui::Checkbox( "Pause on vehicle overlap", &gbPauseOnOverlap );

    if ( ImGui::TreeNode( "Debug overlay" ) ) {
        ImGui::Checkbox( "Enable 3D overlay", &gDistributionZoneDebugDraw );
        ImGui::Checkbox( "Road map", &gDisplayRoadMap );
        ImGui::SameLine();
        ImGui::Checkbox( "Traffic lights", &gDisplayTrafficLights );
        ImGui::Checkbox( "Sim bubble", &gDisplaySimBubble );
        ImGui::SameLine();
        ImGui::Checkbox( "Culling shapes", &gDisplayCullingShapes );
        ImGui::SliderFloat( "Bound box width", &gBoundBoxWidth, 100.0f,
                            5000.0f );
        ImGui::RadioButton( "No vehicle state", &gDebugAiVehicleState, 0 );
        ImGui::SameLine();
        ImGui::RadioButton( "Player road frame", &gDebugAiVehicleState, 4 );
        ImGui::Checkbox( "Junction IDs", &gDisplayJunctionsID );
        ImGui::SameLine();
        ImGui::Checkbox( "Entity names", &gDisplayEntitiesNames );
        ImGui::Checkbox( "PID steer graph", &gTogglePIDSteerGraph );
        ImGui::SameLine();
        ImGui::Checkbox( "PID speed graph", &gTogglePIDSpeedGraph );
        ImGui::SameLine();
        ImGui::Checkbox( "Speed graph", &gToggleSpeedGraph );
        ImGui::Checkbox( "Debug page", &gbAiDebugPageOpen );
        static const char *kDebugPageNames[] = {
            "None",      "Memory / counts", "Path optim",   "Police",
            "Templates", "Sim bubble",      "Net (online)", "Removed vehicles",
        };
        ImGui::Combo( "Page", &gAiDebugPage, kDebugPageNames,
                      IM_ARRAYSIZE( kDebugPageNames ) );
        if ( ImGui::Button( "Next handmade junction" ) ) {
            SelectNextHandmadeJunction();
        }
        ImGui::SameLine();
        ImGui::Checkbox( "Flush instanciation", &gFlushInstanciation );
        ImGui::TreePop();
    }

    if ( ImGui::TreeNode( "Templates" ) ) {
        ImGui::Text( "#   ID  L C #I #USE #TOT RATE" );
        for ( int32_t i = 0; i < traffic.getNumTotalTemplates(); i++ ) {
            const AiPoolTraffic::Template &entry = traffic.getTemplateAt( i );
            ImGui::Text( "%02d %4d %c %c %2d %4d %4d %0.2f", i, entry.IDCar,
                         entry.isLoaded() ? 'X' : ' ',
                         entry.bMarkedForChange ? 'X' : ' ',
                         entry.pResource ? entry.pResource->RefCount : 0,
                         entry.NumUsed, entry.NumTotalUsed, entry.Frequency );
        }
        ImGui::TreePop();
    }

    if ( ImGui::TreeNode( "Vehicles" ) ) {
        if ( ImGui::Button( "Stop debugging vehicle" ) ) {
            SetDebuggedAiVehicle( nullptr );
        }
        for ( AiVehicle *pVehicle : pAIPool->getVehicles() ) {
            CarState *pCarState = pVehicle->getCarState();
            const Eigen::Vector4f position =
                pVehicle->getInfos().GroundMatrix.row( 3 );
            ImGui::PushID( pVehicle );
            if ( ImGui::SmallButton( "Debug" ) ) {
                SetDebuggedAiVehicle( pVehicle );
            }
            ImGui::PopID();
            ImGui::SameLine();
            ImGui::Text( "slot %d car %d cat %d | %.1f %.1f %.1f | %s",
                         pVehicle->getCarStateIndex(),
                         pCarState ? pCarState->getCarID() : -1,
                         static_cast<int32_t>( pVehicle->getCategory() ),
                         position.x(), position.y(), position.z(),
                         pVehicle->isPhysicsDriven() ? "physics"
                                                     : "kinematic" );
        }
        ImGui::TreePop();
    }
}

void GSAI::spawnDebugParked() {
    // FUN_00971330
    static constexpr float kSpawnDistance = 5.0f; // DAT_00f41750

    CarState *pPlayerCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pPlayerCar == nullptr ) {
        return;
    }
    Matrix4x4f_t matrix = pPlayerCar->getWorldMatrix();
    Eigen::Vector4f forward = matrix.row( 2 );
    forward = forward / forward.norm() * kSpawnDistance;
    forward.w() = 0.0f;
    matrix.row( 3 ) += forward.transpose();
    pAIPool->requestParked( matrix, -1, nullptr );
}
