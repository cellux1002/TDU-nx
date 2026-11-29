#include "shared.h"
#include "game_mech_out_of_zone.h"

#include "ai/ai_road_query.h"
#include "core/maths_helper.h"
#include "flash/gs_flash.h"
#include "flash/implementation/flash_player.h"
#include "flash/mng_fade.h"
#include "game/game_mechanism_player.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/vehicle/car_state.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/achievements_data.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/mng_sector_name.h"
#include "world/mng_world.h"
#include "world/streaming_manager.h"

GameMechOutOfZone *gpGameMechOutOfZone = nullptr; // DAT_010e7d38

static constexpr float kOutOfZoneDuration = 5.0f;       // DAT_00f41750
static constexpr float kTeleportFadeDuration = 0.5f;    // FLOAT_00f41674
static constexpr float kTeleportRoadAdvance = 20.0f;    // 0x41a00000
static constexpr float kTeleportSpeed = 2.777778f;      // 10 km/h
static constexpr float kTeleportAngularVelocity = 1.0f; // FLOAT_00f4165c
static constexpr float kPhantomModeDuration = 2.0f;     // 0x40000000
static constexpr int32_t kTeleportLane = 0;

static PhysicsVehicle *GetLocalPhysicsVehicle() {
    CarState *pCarState = gpScenaric->getLocalPlayer().getCarState();
    return ( pCarState != nullptr ) ? pCarState->getPhysicsVehicle() : nullptr;
}

static void ClearZoneMessage( FlashPlayer *pPlayer ) {
    pPlayer->setVariableValueNonLinked( "/:demo_zone_txt", "" );
    pPlayer->setVariableValueNonLinked( "/:demo_zone_timer", "" );
}

static void ComputeTeleportFrame( const Eigen::Vector4f &position,
                                  Matrix4x4f_t &outFrame ) {
    // FUN_007287a0
    Matrix4x4f_t searchFrame = Matrix4x4f_t::Identity();
    searchFrame.row( 3 ) = position.transpose();

    AiRoadIt it;
    FindNearestRoadEntityInZones( searchFrame, it, kLockedRoadZones, 2, false );
    if ( it.pRoad == nullptr ) {
        outFrame = searchFrame;
        return;
    }

    AiRoadIt forwardIt = it;
    forwardIt.setWay( true );
    forwardIt.advanceByDistance( kTeleportRoadAdvance, false );
    Eigen::Vector4f roadPosition = forwardIt.computePosition( kTeleportLane );

    AiRoadIt backwardIt = it;
    backwardIt.setWay( false );
    backwardIt.advanceByDistance( kTeleportRoadAdvance, false );
    roadPosition = backwardIt.computePosition( kTeleportLane );

    it.advanceByDistance( kTeleportRoadAdvance, false );
    roadPosition = it.computePosition( kTeleportLane );

    Eigen::Vector4f direction = it.computeDirection();
    direction /= std::sqrt( direction.dot( direction ) );
    Eigen::Vector4f right( direction.z(), 0.0f, -direction.x(), 0.0f );
    right /= std::sqrt( right.dot( right ) );
    const Eigen::Vector4f up = Vector4DCross( direction, right );

    outFrame.row( 0 ) = Vector4DCross( up, direction ).transpose();
    outFrame.row( 1 ) = up.transpose();
    outFrame.row( 2 ) = direction.transpose();
    outFrame.row( 3 ) = roadPosition.transpose();
}

GameMechOutOfZone::GameMechOutOfZone( GameMechanism *pOwnerMech )
    : GameMechComponent( pOwnerMech ),
      timeOutOfZone( 0.0f ),
      carPosBeforeTeleportation( Eigen::Vector4f::Zero() ),
      outOfZoneString{},
      bEnableDistrictNames( false ),
      bNeedUpdateDistrictNames( false ) {
    // FUN_00728690
    gpPlayerData->getLoadedSave()
        ->getAchievements()
        ->refreshLockedZoneRewards();
    gpGameMechOutOfZone = this;
    outOfZoneString[0] = '\0';
}

GameMechOutOfZone::~GameMechOutOfZone() {
    // FUN_0042e320
    gpGameMechOutOfZone = nullptr;
    bNeedUpdateDistrictNames = false;
}

bool GameMechOutOfZone::stateProcess( const int32_t state,
                                      const float /*deltaTime*/,
                                      const eStateProcess process ) {
    // FUN_00728a60
    switch ( state ) {
    case OZS_OutOfZone:
        return processOutOfZone( process );
    case OZS_InZone:
        return processInZone( process );
    case OZS_Teleporting:
        return processTeleporting( process );
    default:
        return false;
    }
}

bool GameMechOutOfZone::processOutOfZone( const eStateProcess process ) {
    switch ( process ) {
    case SP_Init: {
        outOfZoneString[0] = '\0';
        FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pPlayer != nullptr ) {
            ClearZoneMessage( pPlayer );
            pPlayer->showFrame( "out_zone", "/avert", true );
        }
        return false;
    }
    case SP_Update: {
        PhysicsVehicle *pVehicle = GetLocalPhysicsVehicle();
        if ( pVehicle == nullptr ) {
            return false;
        }

        [[maybe_unused]] const Matrix4x4f_t carFrame =
            pVehicle->getChassisWorldMatrix();
        stateChange( OZS_InZone );

        outOfZoneString[0] = '\0';
        FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pPlayer != nullptr ) {
            pPlayer->setVariableValue( "/:demo_zone_txt", outOfZoneString );

            char timerString[4];
            snprintf( timerString, sizeof( timerString ), "%d",
                      (int32_t)floorf( kOutOfZoneDuration - timeOutOfZone ) );
            pPlayer->setVariableValueNonLinked( "/:demo_zone_timer",
                                                timerString );
        }

        if ( kOutOfZoneDuration <= timeOutOfZone ) {
            stateChange( OZS_Teleporting );
        }
        return false;
    }
    case SP_Term: {
        outOfZoneString[0] = '\0';
        FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
        if ( pPlayer != nullptr ) {
            ClearZoneMessage( pPlayer );
            pPlayer->showFrame( "default", "/avert", false );
        }
        return false;
    }
    default:
        return false;
    }
}

bool GameMechOutOfZone::processInZone( const eStateProcess process ) {
    if ( process == SP_Init ) {
        timeOutOfZone = 0.0f;
        return false;
    }

    if ( process == SP_Update ) {
        PhysicsVehicle *pVehicle = GetLocalPhysicsVehicle();
        if ( pVehicle != nullptr ) {
            [[maybe_unused]] const Matrix4x4f_t carFrame =
                pVehicle->getChassisWorldMatrix();
        }
    }
    return false;
}

bool GameMechOutOfZone::processTeleporting( const eStateProcess process ) {
    switch ( process ) {
    case SP_Init: {
        if ( gpMngFade != nullptr ) {
            gpMngFade->setTransitionColorRGB( 0, 0, 0 );
            gpMngFade->startTransition(
                ( gpMngFade->getTransitionFlags() & ~0xeu ) | 1u,
                kTeleportFadeDuration, &GameMechOutOfZone::OnTeleportFadedOut,
                nullptr, this );
        }

        PhysicsVehicle *pVehicle = GetLocalPhysicsVehicle();
        if ( pVehicle != nullptr ) {
            const Matrix4x4f_t carFrame = pVehicle->getChassisWorldMatrix();
            {
                PhysicsLock lock;
                pVehicle->setPostponedPause( 1 );
            }
            carPosBeforeTeleportation = carFrame.row( 3 ).transpose();
        }

        if ( gpMngWorld != nullptr ) {
            gpMngWorld->setDisableStreamingOnCar( true );
        }
        return false;
    }
    case SP_Update: {
        if ( gpMngFade != nullptr &&
             ( gpMngFade->getTransitionFlags() & 1u ) != 0 ) {
            return false;
        }

        Matrix4x4f_t teleportFrame = Matrix4x4f_t::Identity();
        ComputeTeleportFrame( carPosBeforeTeleportation, teleportFrame );
        Eigen::Vector4f teleportPosition = teleportFrame.row( 3 ).transpose();

        gpWorld->setStreamingPositionPtr( nullptr );
        gpWorld->setStreamingPosition( &teleportPosition );

        // FUN_007d6870
        if ( gpWorldStreaming->isStreamingActive() ) {
            gpWorldStreaming->setStreamCenter( nullptr );
            gpWorldStreaming->setStreamCenterPosition( teleportPosition );
            gpWorldStreaming->updateStreaming();
        }

        SectorManager &sectorManager =
            gpWorld->getStreamingManager()->sectorManager;
        sectorManager.bNeedStreamUpdate = true;
        sectorManager.bDrawSector = false;
        sectorManager.bStreamSector = true;
        gpWorldStreaming->updateStreaming();

        if ( !gpWorld->isStreamedAround( &teleportPosition, false, false ) ) {
            return false;
        }

        PhysicsVehicle *pVehicle = GetLocalPhysicsVehicle();
        if ( pVehicle != nullptr ) {
            PhysicsLock lock;
            pVehicle->resetToTransform( teleportFrame, true );

            const Eigen::Vector4f velocity =
                pVehicle->getChassisShiftedMatrix().row( 2 ).transpose() *
                kTeleportSpeed;
            const Eigen::Vector3f angularVelocity =
                Eigen::Vector3f::Constant( kTeleportAngularVelocity );
            pVehicle->setVelocity( velocity.head<3>(), &angularVelocity, true,
                                   -1 );
            pVehicle->setEngineState( eEngineState::ES_Running );
        }

        stateChange( OZS_InZone );
        return false;
    }
    case SP_Term: {
        PhysicsVehicle *pVehicle = GetLocalPhysicsVehicle();
        if ( pVehicle != nullptr ) {
            {
                PhysicsLock lock;
                pVehicle->setPostponedPause( 2 );
            }
            gpPhysics->requestPhantomModeOnNetVehicles( 2,
                                                        kPhantomModeDuration );
        }

        if ( gpMngFade != nullptr ) {
            gpMngFade->setTransitionColorRGB( 0, 0, 0 );
            gpMngFade->restartTransition(
                ( gpMngFade->getTransitionFlags() & ~0xau ) | 5u,
                kTeleportFadeDuration );
        }

        if ( gpMngWorld != nullptr ) {
            gpMngWorld->setDisableStreamingOnCar( false );
        }
        return false;
    }
    default:
        return false;
    }
}

void GameMechOutOfZone::OnTeleportFadedOut( void * /*pData*/,
                                            void * /*pSource*/ ) {
    // FUN_00728580
    if ( gpMngFade != nullptr ) {
        gpMngFade->clearTransitionCallback();
        gpMngFade->setTransitionFlags( gpMngFade->getTransitionFlags() | 8u );
    }
}

bool GameMechOutOfZone::initialize() {
    // FUN_00728610
    GameMechComponent::initialize();
    stateChange( OZS_InZone );
    return true;
}

bool GameMechOutOfZone::terminate() {
    // FUN_00728710
    outOfZoneString[0] = '\0';
    FlashPlayer *pPlayer = gpFlash->getFlashPlayer( "GENERAL" );
    if ( pPlayer != nullptr ) {
        ClearZoneMessage( pPlayer );
        pPlayer->showFrame( "default", "/avert", false );
    }
    return true;
}

bool GameMechOutOfZone::onMechStateProcess( const int32_t state,
                                            const float deltaTime,
                                            const eStateProcess process ) {
    // FUN_00728650
    switch ( state ) {
    case GameMechanism::MS_InstallingResources:
    case GameMechanism::MS_Running:
    case PlayerGameMech::MS_FR_Playing:
    case PlayerGameMech::MS_FR_LogginIn:
    case PlayerGameMech::MS_FR_LogginIn_Retrying:
        if ( process == SP_Update ) {
            stateProcess( curState, deltaTime, SP_Update );
        }
        return false;
    default:
        return false;
    }
}

void GameMechOutOfZone::drawMessage() {
    // FUN_007285a0
    if ( gpMngSectorName == nullptr ) {
        return;
    }

    if ( outOfZoneString[0] == '\0' ) {
        if ( bNeedUpdateDistrictNames ) {
            gpMngSectorName->bEnabled = bEnableDistrictNames;
            bNeedUpdateDistrictNames = false;
        }
        return;
    }

    bEnableDistrictNames = gpMngSectorName->bEnabled;
    if ( bEnableDistrictNames ) {
        bNeedUpdateDistrictNames = true;
        gpMngSectorName->bEnabled = false;
    }
}
