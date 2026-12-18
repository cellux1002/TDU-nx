#include "shared.h"
#include "flash/mng_fade.h"
#include "gm_world.h"

#include "ai/ai_pool.h"
#include "ai/gs_ai.h"
#include "ai/ai_cop_manager.h"
#include "ai/ai_road_query.h"

#include "tdu_instance.h"
#include "core/arg_parser.h"

#include <cmath>
#include <iterator>

#include "gs_timer.h"
#include "game/scenaric/entity/entity_cinematic.h"
#include "game/scenaric/entity/entity_avatar.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/avatar/gs_avatar.h"
#include "game/scenaric/gs_scenaric.h"
#include "flash/gs_flash.h"
#include "flash/flash_mouse.h"
#include "flash/implementation/flash_sprite.h"
#include "flash/implementation/flash_resource.h"
#include "flash/implementation/flash_player.h"
#include "game/mng_hud.h"
#include "world/weather/gs_weather.h"
#include "render/camera/gs_camera.h"
#include "render/camera/camera_gps.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_save.h"
#include "player_data/achievement_checks.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/otdu_lights.h"
#include "physics/gs_physics.h"
#include "physics/replay.h"
#include "physics/vehicle/physics_vehicle.h"
#include "database/gs_database.h"
#include "database/db_aftermarket_pack.h"
#include "config/gs_config.h"
#include "input/ed_dev.h"
#include "input/input_device.h"
#include "input/gs_device.h"
#include "game/vehicle/bank_vehicle.h"
#include "game/vehicle/gs_car_state.h"
#include "game/game_cheats.h"
#include "game/scenaric/game_intro_tutorial.h"
#include "database/db_aftermarket_pack.h"
#include "core/arg_parser.h"
#include "game/vehicle/gs_car_display.h"
#include "game/vehicle/vehicle_base.h"
#include "game/vehicle/vehicle_car.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/car_desc.h"
#include "game/game_mechanism_player.h"

#include "render/mng_env_map.h"
#include "render/gs_render.h"
#include "render/postfx/gs_postfx.h"
#include "render/postfx/effects/postfx_glow_pause.h"
#include "render/postfx/effects/postfx_luminance_filter.h"
#include "render/postfx/effects/postfx_blur.h"
#include "render/postfx/effects/postfx_modulate.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/mng_ingame_menu.h"
#include "online/gs_online.h"
#include "online/p2p_game_service.h"
#include "audio/gs_audio.h"
#include "core/time.h"
#include "player_data/opentdu_settings.h"

float gFXPFadeInDelay = 0.5f;   // DAT_00f9c0f4
float gFXPFadeOutDelay = 0.5f;  // DAT_00f9c0f8
float gFXPLumThreshold = 0.99f; // DAT_00f9c0fc
float gFXPBlurSize = 1.0f;      // DAT_00f9c100
float gFXPModCoeff0 = 1.0f;     // DAT_00f9c104
float gFXPModCoeff1 = 0.125f;   // DAT_00f9c108

static constexpr int32_t kFXPFadeInBlurPassCount = 3; // DAT_00f9c10c
// DAT_00f416e0
static constexpr TimeOfDay kPauseExitWeatherTimer = { 0.0f, 30.0f, 0.0f };

GameModeWorld *gpActiveGM = nullptr; // DAT_010e7c6c

// Height above the sampled terrain surface at which the freeride spawn seats
// the car body origin (approximates the body-centre to wheel-contact offset).
static constexpr float kSpawnGroundClearance = 0.5f;

static constexpr float kCarHotReloadCooldown = 2.5f; // DAT_00f416c0
static constexpr int32_t kCarHotReloadDrawDelay = 0x3d;

// DAT_016a9780
static Matrix4x4f_t gCarHotReloadPose = Matrix4x4f_t::Identity();

static int32_t gPlayerCarConfigID = -1;           // DAT_00f91c6c
static float gCarHotReloadRequestTime = 0.0f;     // DAT_016a6a3c
static int32_t gCarHotReloadDelay = 0;            // DAT_016a6a44
static bool gbCarHotReloadPending = false;        // DAT_016a6a41
static bool gbCarHotReloadRestoreDraw = false;    // DAT_016a6a40
static bool gbCarHotReloadCooldownElapsed = true; // DAT_00fab8dc

static constexpr float kIgnitionAccelThreshold = 0.1f;

void PlaceLocalPlayerDriver( CarState *pCarState, const bool bAsync ) {
    VehicleBaseResources *pResource = pCarState->getResource();
    if ( pResource == nullptr || !pResource->bDriveResource ) {
        return;
    }

    int32_t clotheSet = 0;
    if ( gpDatabase != nullptr ) {
        DBEntryCarPhysicsData *pCarData =
            gpDatabase->getCarDBEntry( pResource->CarID );
        if ( pCarData != nullptr && gpDatabase->isBike( pCarData ) ) {
            clotheSet = 1;
        }
    }

    AvatarManager &avatarManager = gpScenaric->getAvatarManager();
    EntityAvatar *pAvatar = avatarManager.createAvatar(
        nullptr, clotheSet, bAsync, ~0ull, false, 1 );
    if ( pAvatar == nullptr ) {
        return;
    }

    if ( gpScenaric->placeDriver( pCarState, pAvatar->getDriver() ) ) {
        pAvatar->addInstanceReference();
        pAvatar->setEnvMap( true, nullptr );
    } else {
        avatarManager.releaseAvatar( pAvatar );
    }
}

void ReleaseLocalPlayerDriver( CarState *pCarState ) {
    EntityDriver *pDriver = pCarState->getDriver();
    if ( pDriver == nullptr ) {
        return;
    }

    pDriver->removeInstanceReference();
    pDriver->setEnvMap( false, nullptr );
    pCarState->unloadDriver();
    gpScenaric->getAvatarManager().releaseAvatar( pDriver );
}

GameModeWorldBase::GameModeWorldBase()
    : GameModeScene(),
      mngWorld(),
      mngCloudsPlane(),
      mngBackground(),
      mngOcean(),
      mngCarTireSkid(),
      mngSunFlare(),
      mngEnvMap(),
      mngImpostor(),
      mngImpostorSimple(),
      mngTallGrass(),
      mngElectricalNetwork(),
      mngCarAlpha(),
      mngSectorName() {
    // FUN_009d8dd0
    registerManager( &mngWorld );
    registerManager( &mngCloudsPlane );
    registerManager( &mngBackground );
    registerManager( &mngOcean );
    registerManager( &mngCarTireSkid );
    registerManager( &mngSunFlare );
    registerManager( &mngEnvMap );
    registerManager( &mngImpostor );
    registerManager( &mngImpostorSimple );
    registerManager( &mngTallGrass );
    registerManager( &mngElectricalNetwork );
    registerManager( &mngCarAlpha );
    registerManager( &mngSectorName );

    bWithWorld = true;
}

GameModeWorldBase::~GameModeWorldBase() {
    // FUN_0042b520
}

void GameModeWorldBase::initialize() {
    // FUN_009d9130
    GameModeScene::initialize();

    AiPool *pAIPool = gpAI->getAIPool();
    pAIPool->setTrafficPaused( false );
    pAIPool->setField0x7C( true );
    pAIPool->setField0x85( true );
    gpAI->setDisableCops( true );
    gpAI->setPauseTraffic( false );
    gpAI->setCopsActive( false );
    pAIPool->removeCops();

    cinematicTimer = 0.0f; // field48_0xfdc8
}

void GameModeWorldBase::destroy() {
    // FUN_009d90f0
    if ( gpAvatar != nullptr ) {
        gpAvatar->setEnvMap( false, nullptr );
    }

    GameModeScene::destroy();
}

GameModeWorld::GameModeWorld( uint32_t gameModeFlags )
    : GameModeWorldBase(),
      mngHudChallenge(),
      pGameMech( nullptr ),
      gameMechType( -1 ),
      gameMechID( 0xc0c3 ),
      flags( gameModeFlags ),
      bPaused( false ),
      bPauseMenuActive( false ),
      bPauseMenuLocked( false ),
      bCarPhysicsFlag( false ),
      carColorIndex( 0 ),
      carRimIndex( 0 ),
      carTireIndex( 0 ),
      lastOdometerKms( 0 ),
      lastDistance( 0.0f ),
      initializeTime( 0.0f ),
      pauseFadeTimer( 0.0f ) {
    // FUN_007be500
    registerManager( &mngHudChallenge );

    gpActiveGM = this;
}

GameModeWorld::~GameModeWorld() {
    // FUN_007be5d0
    gpActiveGM = nullptr;

    destroyGameMech();

    gpMngHud = nullptr;
}

void GameModeWorld::initialize() {
    // FUN_007bf6e0
    GameModeWorldBase::initialize();

    createGameMech( gameMechID, gameMechType );

    if ( pGameMech != nullptr && ( flags & 1 ) == 0 ) {
        mngActor.setGameMech( pGameMech );
        mngHudChallenge.setGameMech( pGameMech );
    }

    VehicleBase::bApplyWheelAttenuation = true;

    initializeTime = ( gpTimer != nullptr ) ? gpTimer->SystemTotalTime : 0.0f;
}

static int32_t GetLocalPlayerCarConfigID( const CarDesc *pCurrentCar );

void GameModeWorld::reset() {
    // FUN_007bf280
    GameModeScene::reset();

    gpFlash->getMouse()->field12_0x30 = true;
    bPaused = false;
    bPauseMenuLocked = false;
    lastDistance = 0.0f;
    gpCamera->setSeatPosition( gpPlayerData->getSeatPositionHeight(),
                               gpPlayerData->getSeatPositionPosition() );

    LocalPlayer &localPlayer = gpScenaric->getLocalPlayer();
    if ( ( flags & 4 ) == 0 ||
         gpScenaric->getIntroTutorial().getStep() == kTutorialStateAirplane ) {
        localPlayer.setCarState( nullptr );
    } else {
        CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
        int32_t rimID = -1;
        uint64_t packHashcode = kNoPackHashcode;
        gPlayerCarConfigID = GetLocalPlayerCarConfigID( pCurrentCar );
        if ( pCurrentCar != nullptr &&
             int32_t( pCurrentCar->getCarConfigID() ) == gPlayerCarConfigID ) {
            rimID = pCurrentCar->rimID;
            packHashcode = pCurrentCar->packHashcode;
        }

        CarState *pLocalCar = localPlayer.getCarState();
        if ( pLocalCar == nullptr ) {
            VehicleSpawnParams params;
            params.Transform = gpWorld->getPreviousTransform();
            params.bSetPosition = true;
            params.bCastToGround = true;
            params.bAddPhysicsPaused = true;
            params.PhantomMode = 1;
            pLocalCar = gpCarState->spawnVehicle( gPlayerCarConfigID, 0, rimID,
                                                  packHashcode, params, -1, 0,
                                                  VIT_Player );
            localPlayer.setCarState( pLocalCar );
            if ( gpMngInGameMenu != nullptr ) {
                gpMngInGameMenu->resetWindowsDirection();
            }
        } else {
            PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
            if ( pPhysicsVehicle != nullptr &&
                 gpTestDriveInstance->getActiveGameMode() != GM_Mission ) {
                PhysicsLock lock;
                pPhysicsVehicle->setPostponedPause( 2 );
            }

            VehicleBase *pVehicleBase = pLocalCar->getVehicleInstance();
            if ( pVehicleBase != nullptr &&
                 ( pVehicleBase->getType() == VehicleBase::eType::VBT_Car ||
                   pVehicleBase->getType() == VehicleBase::eType::VBT_Bike ) ) {
                GSCarDisplay::SetRealTimeEnvMappedCar( pVehicleBase );
            }
        }

        if ( pLocalCar != nullptr ) {
            lastDistance = pLocalCar->getBody()->Distance;
            PlaceLocalPlayerDriver( pLocalCar, false );
        }

        if ( pCurrentCar != nullptr ) {
            carColorIndex = pCurrentCar->paintIndex;
            if ( carColorIndex == -1 &&
                 gpDatabase->getNumColors( gPlayerCarConfigID ) > 0 ) {
                carColorIndex = 0;
            }
            carRimIndex = pCurrentCar->rimID;
            carTireIndex = pCurrentCar->interiorID;

            CarState *pPlayerCar = localPlayer.getCarState();
            if ( pPlayerCar != nullptr &&
                 pPlayerCar->getVehicleInstance() != nullptr ) {
                pPlayerCar->getVehicleInstance()->applyGaragePaint(
                    *pCurrentCar );
            }
        }

        mngHudChallenge.FUN_006e6a00( localPlayer.getCarState() );
        gpPlayerData->applyDrivingOptions();
        gpCamera->setDrivingOptions( gpPlayerData->getCameraShake(),
                                     gpPlayerData->getRadialBlurIntensity() );

        if ( pLocalCar != nullptr ) {
            pLocalCar->openConvertibleWindows();
        }
    }

    gpCamera->restoreCamera();

    CarState *pLocalCar = localPlayer.getCarState();
    pPlayerPhysicsVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
    if ( pLocalCar != nullptr ) {
        lastOdometerKms = pLocalCar->getBody()->OdometerKms;
    }
}

constexpr int32_t kDefaultPlayerCarID = 1030;
int32_t gRequestedPlayerCarID = kDefaultPlayerCarID;
int32_t gRequestedPlayerCarColorID = -1;
int32_t gRequestedPlayerCarRimID = -1;
int32_t gRequestedPlayerCarInteriorID = 0;
bool gRequestedCarChange = false;

static bool gbPlayerCarOverride = false;
static CmdLineArg CmdLineArgCar( "car", []( const char *pArg ) {
    gRequestedPlayerCarID = atoi( pArg );
    gbPlayerCarOverride = true;
} );

// Debug teleport request
bool gRequestedPlayerTeleport = false;
Eigen::Vector3f gRequestedPlayerTeleportPos = Eigen::Vector3f::Zero();

static int32_t GetLocalPlayerCarConfigID( const CarDesc *pCurrentCar ) {
    if ( gbPlayerCarOverride ) {
        for ( const CarConfig &car : gpDatabase->getCarList() ) {
            if ( car.Hash == gRequestedPlayerCarID ) {
                return gRequestedPlayerCarID;
            }
        }

        OTDU_LOG_WARN( "Car %d (from command line) does not exist; ignoring\n",
                       gRequestedPlayerCarID );
        gbPlayerCarOverride = false;
        gRequestedPlayerCarID = kDefaultPlayerCarID;
    }

    if ( pCurrentCar != nullptr ) {
        return int32_t( pCurrentCar->getCarConfigID() );
    }

    return ( !gDefaultGarageConfig.empty() && gDefaultGarageConfig[0] != -1 )
               ? gDefaultGarageConfig[0]
               : kDefaultPlayerCarID;
}

void GameModeWorld::uninstallLocalPlayerCar() {
    if ( gpCarState == nullptr || gpScenaric == nullptr ) {
        return;
    }
    CarState *pCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pCar == nullptr ) {
        return;
    }
    VehicleBaseResources *pRes = pCar->getResource();
    gpCarState->releaseCarState( pCar, false );
    if ( pRes != nullptr ) {
        pRes->unload(); // frees the streamed banks once RefCount < 1
        gpCarState->releaseResourceEntry( pRes );
    }
    pPlayerPhysicsVehicle = nullptr; // was destroyed by releaseCarState
    gpScenaric->getLocalPlayer().setCarState( nullptr );
    resetAutomaticGearbox();
}

void GameModeWorld::unloadLocalPlayerCar() {
    UnloadLocalPlayerCar();
    pPlayerPhysicsVehicle = nullptr;
}

void UnloadLocalPlayerCar() {
    // FUN_006d0040
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr ) {
        return;
    }

    if ( pLocalCar->getPhysicsVehicle() != nullptr ) {
        PhysicsLock lock;
        pLocalCar->getPhysicsVehicle()->setPostponedPause( 1 );
    }

    ReleaseLocalPlayerDriver( pLocalCar );
    gpCarState->unloadVehicle( pLocalCar, false, false );
    gpScenaric->getLocalPlayer().setCarState( nullptr );
}

void GameModeWorld::respawnLocalPlayerCar( const Matrix4x4f_t &transform ) {
    RespawnLocalPlayerCar( transform );
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    pPlayerPhysicsVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
}

void RespawnLocalPlayerCar( const Matrix4x4f_t &transform ) {
    // FUN_006d0140
    CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
    if ( pCurrentCar == nullptr ) {
        return;
    }

    VehicleSpawnParams params;
    params.Transform = transform;
    params.bSetPosition = true;
    params.bCastToGround = true;
    params.bResetCar = true;
    params.PhantomMode = 1;

    CarState *pLocalCar = nullptr;
    VehicleBaseResources *pResource = gpCarState->loadVehicleResources(
        int32_t( pCurrentCar->getCarConfigID() ), 0, -1,
        pCurrentCar->packHashcode, 0, 0, eVehicleResourceType::VRT_Exterior );
    if ( pResource != nullptr ) {
        pLocalCar =
            gpCarState->installVehicle( pResource, params, VIT_Player, 0 );
        if ( pLocalCar != nullptr ) {
            PlaceLocalPlayerDriver( pLocalCar, true );
        }
    }
    gpScenaric->getLocalPlayer().setCarState( pLocalCar );

    if ( gpMngHud != nullptr ) {
        gpMngHud->FUN_006e6a00( pLocalCar );
    }

    if ( gpCP2PGameService->FreeRideMgr.isActive() ) {
        gpCP2PGameService->changeSessionMode( CP2PGameService::SM_None );
        gpCP2PGameService->FreeRideMgr.reset();
        gpCP2PGameService->FreeRideMgr.activate();
    }

    if ( pLocalCar == nullptr ) {
        return;
    }

    VehicleBase *pVehicle = pLocalCar->getVehicleInstance();
    if ( pVehicle != nullptr ) {
        pVehicle->applyGaragePaint( *pCurrentCar );
    }

    gpPlayerData->applyDrivingOptions();
    pLocalCar->openConvertibleWindows();
}

#if OTDU_DEVBUILD
bool GameModeWorld::respawnLocalPlayerCarWithID( const Matrix4x4f_t &transform,
                                                 const int32_t carConfigID,
                                                 const int32_t rimID ) {
    VehicleSpawnParams params;
    params.Transform = transform;
    params.bSetPosition = true;
    params.bCastToGround = true;
    params.bResetCar = true;
    params.PhantomMode = 1;

    CarState *pLocalCar = nullptr;
    VehicleBaseResources *pResource = gpCarState->loadVehicleResources(
        carConfigID, 0, rimID, 0, 0, 0, eVehicleResourceType::VRT_Exterior );
    if ( pResource != nullptr ) {
        pLocalCar =
            gpCarState->installVehicle( pResource, params, VIT_Player, 0 );
        if ( pLocalCar != nullptr ) {
            PlaceLocalPlayerDriver( pLocalCar, true );
        }
    }
    gpScenaric->getLocalPlayer().setCarState( pLocalCar );
    pPlayerPhysicsVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
    gpCP2PGameService->sendCarHasChanged( carConfigID, 0, rimID, 0 );
    gpCP2PGameService->attachLocalCar( pLocalCar );

    if ( gpMngHud != nullptr ) {
        gpMngHud->FUN_006e6a00( pLocalCar );
    }

    if ( pLocalCar == nullptr ) {
        return false;
    }

    gpPlayerData->applyDrivingOptions();
    pLocalCar->openConvertibleWindows();
    return true;
}
#endif

void GameModeWorld::teleportLocalPlayerCar( const Eigen::Vector3f &worldPos ) {
    if ( gpScenaric == nullptr ) {
        return;
    }
    CarState *pCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pCar == nullptr ) {
        return;
    }

    // Keep the car's current orientation; only relocate its origin.
    Matrix4x4f_t pose = pCar->getBody()->WorldMatrix;
    if ( pPlayerPhysicsVehicle != nullptr &&
         pPlayerPhysicsVehicle->isActive() ) {
        PhysicsLock physLock;
        pose = pPlayerPhysicsVehicle->getChassisWorldMatrix();
    }
    pose( 3, 0 ) = worldPos.x();
    pose( 3, 1 ) = worldPos.y();
    pose( 3, 2 ) = worldPos.z();
    teleportLocalPlayerCarToPose( pose );
}

void GameModeWorld::teleportLocalPlayerCarToPose( const Matrix4x4f_t &pose ) {
    if ( gpScenaric == nullptr ) {
        return;
    }
    CarState *pCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pCar == nullptr ) {
        return;
    }
    const Eigen::Vector4f worldPos = pose.row( 3 ).transpose();

    if ( gpWorld != nullptr ) {
        Eigen::Vector4f center( worldPos.x(), 0.0f, worldPos.z(), 0.0f );
        gpWorld->setStreamingPosition( &center );
    }

    if ( pPlayerPhysicsVehicle != nullptr &&
         pPlayerPhysicsVehicle->isActive() && gpPhysics != nullptr ) {
        PhysicsLock lock;
        pPlayerPhysicsVehicle->resetToTransform( pose, true );
    }

    CarBodyState *pBody = pCar->getBody();
    pBody->WorldMatrix = pose;
    Matrix4x4f_t offseted = pose;
    if ( gpWorldStreaming != nullptr ) {
        const Eigen::Vector4f &shift = gpWorldStreaming->getPosition();
        offseted( 3, 0 ) -= shift.x();
        offseted( 3, 1 ) -= shift.y();
        offseted( 3, 2 ) -= shift.z();
    }
    pBody->OffsetedWorldMatrix = offseted;

    bCarGrounded = false;
    resetAutomaticGearbox();

    OTDU_LOG_INFO( "Debug: teleported local-player car to (%.1f, %.1f, %.1f)\n",
                   worldPos.x(), worldPos.y(), worldPos.z() );
}

static bool IsVehicleViewSwitchAllowed() {
    if ( gpActiveGM == nullptr || gpActiveGM->isPaused() ) {
        return false;
    }
    CameraGPS *pCameraGPS = static_cast<CameraGPS *>(
        gpCamera->findCameraWithMode( 3, gpCamera->getBoundCarState() ) );
    return pCameraGPS == nullptr || !pCameraGPS->isInTransition();
}

// OTDU_ADDITION
static uint8_t UpdatePlayerLightSignals( const PlayerConfiguration &config,
                                         uint8_t signals ) {
    if ( IsActionPressed( config.pCarHeadlights ) ) {
        const uint8_t mode = ( ( signals & LS_HeadlightModeMask ) + 1 ) %
                             uint8_t( eHeadlightMode::HM_Count );
        signals = uint8_t( ( signals & ~LS_HeadlightModeMask ) | mode );
    }

    if ( IsActionPressed( config.pCarIndicatorLeft ) ) {
        signals =
            uint8_t( ( signals ^ LS_IndicatorLeft ) & ~LS_IndicatorRight );
    }
    if ( IsActionPressed( config.pCarIndicatorRight ) ) {
        signals =
            uint8_t( ( signals ^ LS_IndicatorRight ) & ~LS_IndicatorLeft );
    }
    if ( IsActionPressed( config.pCarHazards ) ) {
        signals ^= LS_Hazards;
    }
    return signals;
}

void GameModeWorld::updateLocalPlayerDrivingInput( float deltaTime ) {
    // FUN_00849380
    if ( pPlayerPhysicsVehicle == nullptr ||
         !pPlayerPhysicsVehicle->isActive() ) {
        return;
    }
    if ( pPlayerPhysicsVehicle->isInCinematicMode() ||
         pPlayerPhysicsVehicle->getDrivingControl() == nullptr ) {
        return;
    }
    if ( gReplay.isPlayingBack() || IsCarTesterActive() ) {
        return;
    }
    CarState *pCar = ( gpScenaric != nullptr )
                         ? gpScenaric->getLocalPlayer().getCarState()
                         : nullptr;
    if ( pCar == nullptr ) {
        return;
    }

    CarBodyState *pBody = pCar->getBody();
    PlayerConfiguration *pCfg =
        ( gpConfig != nullptr && gpConfig->pPlayerConfig != nullptr &&
          gpConfig->NbMaxPlayers > 0 )
            ? &gpConfig->pPlayerConfig[0]
            : nullptr;

    if ( pCfg == nullptr || deltaTime <= 0.0f ) {
        // No device configuration (or a 0 dt)
        pBody->Throttle = 0.0f;
        pBody->Brake = 0.0f;
        PhysicsLock physLock;
        pPlayerPhysicsVehicle->setInput( 0.0f, 0.0f, 0.0f );
        pPlayerPhysicsVehicle->setLean( 0.0f );
        return;
    }

    const bool bIsBike = pBody->bIsBike;

    DeviceAction *pAccelAction = bIsBike ? pCfg->pBikeAccel : pCfg->pCarAccel;
    DeviceAction *pBrakeAction = bIsBike ? pCfg->pBikeBrake : pCfg->pCarBrake;
    DeviceAction *pLeftAction = bIsBike ? pCfg->pBikeLeft : pCfg->pCarLeft;
    DeviceAction *pRightAction = bIsBike ? pCfg->pBikeRight : pCfg->pCarRight;

    const float rawAccel = ReadActionAxis( pAccelAction );
    const float rawBrake = ReadActionAxis( pBrakeAction );

    const float throttle = ApplyInputDeadZone( rawAccel, gAccelDeadZone );
    const float brake = ApplyInputDeadZone( rawBrake, gBrakeDeadZone );

    const float steerDeadZone = pPlayerPhysicsVehicle->getSteerDeadZone();
    const float steer =
        ApplyInputDeadZone( ReadActionAxis( pLeftAction ), steerDeadZone ) -
        ApplyInputDeadZone( ReadActionAxis( pRightAction ), steerDeadZone );

    const PhysicsVehicle::DrivingGearbox gearbox =
        pPlayerPhysicsVehicle->getDrivingGearbox();
    DeviceAction *pIgnitionAction = pCfg->pCarIgnition;
    const bool bIgnitionBound =
        pIgnitionAction != nullptr && pIgnitionAction->NumAddedChannels != 0;
    const bool bIgnitionHeld = bIgnitionBound
                                   ? IsActionDown( pIgnitionAction )
                                   : ( rawAccel > kIgnitionAccelThreshold );
    const bool bIgnitionEdge = bIgnitionBound
                                   ? IsActionPressed( pIgnitionAction )
                                   : ( rawAccel > kIgnitionAccelThreshold );

    pBody->bIgnition = !gearbox.bEngineRunning && bIgnitionHeld;
    pBody->bIgnitionOnce =
        bIgnitionBound && gearbox.bEngineRunning && bIgnitionEdge;

    DeviceAction *pGearSelectActions[] = {
        pCfg->pCarGearReverse, // -> 0 (reverse)
        pCfg->pCarGear1,       // -> 2
        pCfg->pCarGear2,       // -> 3
        pCfg->pCarGear3,       // -> 4
        pCfg->pCarGear4,       // -> 5
        pCfg->pCarGear5,       // -> 6
        pCfg->pCarGear6,       // -> 7
        pCfg->pCarGear7,       // -> 8
    };
    static constexpr int32_t kGearSelectValues[] = { 0, 2, 3, 4, 5, 6, 7, 8 };
    int32_t gearSelect = 1;
    for ( size_t i = 0; i < std::size( pGearSelectActions ); ++i ) {
        DeviceAction *pAction = pGearSelectActions[i];
        if ( pAction == nullptr || pAction->NumAddedChannels == 0 ) {
            continue;
        }
        if ( ( pAction->Flags & 1 ) != 0 ) {
            gearSelect = kGearSelectValues[i];
        }
    }
    pBody->GearRequest = gearSelect;

    DeviceAction *pClutchAction = pCfg->pCarClutch;
    if ( pClutchAction == nullptr || pClutchAction->NumAddedChannels == 0 ) {
        pBody->Clutch = 0.0f;
    } else {
        pBody->Clutch =
            ReadActionAxis( bIsBike ? pCfg->pBikeClutch : pClutchAction );
    }

    if ( pCfg->pBikeLeanForward == nullptr ||
         pCfg->pBikeLeanBackward == nullptr ) {
        pBody->Lean = 0.0f;
    } else {
        pBody->Lean = ReadActionAxis( pCfg->pBikeLeanForward ) -
                      ReadActionAxis( pCfg->pBikeLeanBackward );
    }

    pBody->Handbrake = ReadActionAxis( pCfg->pCarHandbrake );

    DeviceAction *pGearUpAction =
        bIsBike ? pCfg->pBikeGearUp : pCfg->pCarGearUp;
    DeviceAction *pGearDownAction =
        bIsBike ? pCfg->pBikeGearDown : pCfg->pCarGearDown;
#ifdef OTDU_SWITCH
    if ( OpenTDUSettings::GetSwapGearButtons() ) {
        std::swap( pGearUpAction, pGearDownAction );
    }
#endif
    pBody->bGearUpEdge = ( gearbox.Gear < gearbox.NumGears - 1 ) &&
                         IsActionPressed( pGearUpAction );
    pBody->bGearDownEdge =
        ( gearbox.Gear > 0 ) && IsActionPressed( pGearDownAction );

    pCfg->bCarReset = false;
    pBody->bBackOnTrackRequest = IsActionPressed( pCfg->pBotPad );
    const bool bLightsRequest = IsActionDown( pCfg->pCarLight );
    const uint8_t lightSignals = UpdatePlayerLightSignals(
        *pCfg, pPlayerPhysicsVehicle->getLightSignals() );
    gbOTDUPlayerHighBeams =
        bLightsRequest ||
        eHeadlightMode( lightSignals & LS_HeadlightModeMask ) ==
            eHeadlightMode::HM_High;
    const bool bHonkRequest = IsActionDown( pCfg->pCarHorn );

    const bool bViewSwitchAllowed = IsVehicleViewSwitchAllowed();
    const bool bChangeViewRequest =
        IsActionReleased( pCfg->pCarCamera ) && bViewSwitchAllowed &&
        ( 0.0f < gCamViewLockHoldTime ) &&
        ( gCamViewLockHoldTime < kCamViewLockHoldThreshold );
    const bool bBackViewRequest =
        IsActionDown( pCfg->pCarBackview ) && bViewSwitchAllowed;

    const bool bChangeViewHeld = IsActionDown( pCfg->pCarCamera );
    if ( gCamViewLockHoldTime < 0.0f ) { // Camera lock (freeride)
        gCamViewLockHoldTime = bChangeViewHeld ? -1.0f : 0.0f;
    } else if ( bChangeViewHeld ) {
        gCamViewLockHoldTime += deltaTime;
    } else {
        gCamViewLockHoldTime = 0.0f;
    }

    const int8_t windowsDirection =
        ( gpMngInGameMenu != nullptr )
            ? static_cast<int8_t>( gpMngInGameMenu->getWindowsDirection() )
            : pPlayerPhysicsVehicle->getWindowsDirection();

    pBody->Throttle = throttle;
    pBody->Brake = brake;

    {
        PhysicsLock physLock;
        pPlayerPhysicsVehicle->setDrivingInputScripted(
            isDrivingInputScripted() );
        pPlayerPhysicsVehicle->setInput( throttle, brake, steer );
        pPlayerPhysicsVehicle->setHandbrake( pBody->Handbrake );
        pPlayerPhysicsVehicle->setLean( pBody->Lean );
        pPlayerPhysicsVehicle->setIgnition( pBody->bIgnition,
                                            pBody->bIgnitionOnce );
        const bool bShiftRequestsBlocked =
            gearbox.bAutomatic && !gearbox.bEngineRunning;
        pPlayerPhysicsVehicle->setClutchInput( pBody->Clutch );
        pPlayerPhysicsVehicle->setChangeView( bChangeViewRequest );
        pPlayerPhysicsVehicle->setBackView( bBackViewRequest );
        pPlayerPhysicsVehicle->setLightsRequest( bLightsRequest );
        pPlayerPhysicsVehicle->setHonkRequest( bHonkRequest );
        pPlayerPhysicsVehicle->setLightSignals( lightSignals,
                                                gpTimer->GameTotalTime );
        pPlayerPhysicsVehicle->setWindowsDirection( windowsDirection );
        pPlayerPhysicsVehicle->setGearRequests(
            !bShiftRequestsBlocked && pBody->bGearUpEdge,
            !bShiftRequestsBlocked && pBody->bGearDownEdge,
            pBody->GearRequest );
    }

    pBody->bGearUpEdge = false;
    pBody->bGearDownEdge = false;
}

void GameModeWorld::setBlockPauseByStart( const bool bBlock ) {
    // FUN_007bdd10
    if ( !bBlock ) {
        bPauseMenuLocked = false;
        return;
    }
    if ( bPaused ) {
        onMenuPauseExit( true );
        FlashPlayer *pHudPlayer =
            ( gpMngHud != nullptr ) ? gpMngHud->getHudPlayer() : nullptr;
        FlashClip menuClip;
        if ( pHudPlayer != nullptr &&
             ( pHudPlayer->getClipPlayer( "/menus", &menuClip ) ||
               pHudPlayer->getClipPlayer( "/menu", &menuClip ) ) ) {
            pHudPlayer->showFrame( "hud", "/", false );
            uint32_t menuFlags = 0;
            {
                ScopedMutexLock lock = gpFlash->scopedLock();
                menuFlags = menuClip.pSprite->getDisplayList()->getFlagsRW();
                gpPreviousActiveFlashResource = gpActiveFlashResource;
            }
            if ( ( menuFlags & 1 ) == 1 ) {
                menuClip.setProperty( eFlashProperty::FP_Visible, false );
                FlashClip helpClip;
                if ( pHudPlayer->getClipPlayer( "/help", &helpClip ) ) {
                    helpClip.setProperty( eFlashProperty::FP_Visible, false );
                }
            }
        }
        FlashPlayer *pGaugesPlayer = gpFlash->getFlashPlayer( "GAUGES" );
        if ( pGaugesPlayer != nullptr ) {
            pGaugesPlayer->showFrame( "on", "/", true );
        }
    }
    bPauseMenuActive = false;
    bPaused = false;
    bPauseMenuLocked = true;
}

void GameModeWorld::resetAutomaticGearbox() {
    if ( pPlayerPhysicsVehicle != nullptr ) {
        pPlayerPhysicsVehicle->resetAutomaticGearbox();
    }
}

void GameModeWorld::tick( float deltaTime, float totalTime ) {
    // FUN_007beb90
    GameModeScene::tick( deltaTime, totalTime );

    if ( pGameMech != nullptr ) {
        pGameMech->tick( deltaTime );
    }

#ifdef OTDU_DEVBUILD
    // Process teleport request
    if ( gRequestedPlayerTeleport ) {
        gRequestedPlayerTeleport = false;
        teleportLocalPlayerCar( gRequestedPlayerTeleportPos );
    }
#endif

    // Drive the player car body from the physics simulation.
    CarState *pCar = ( gpScenaric != nullptr )
                         ? gpScenaric->getLocalPlayer().getCarState()
                         : nullptr;
    if ( IsCarTesterActive() ) {
        pPlayerPhysicsVehicle =
            ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    }
    if ( pPlayerPhysicsVehicle != nullptr &&
         pPlayerPhysicsVehicle->isActive() && pCar != nullptr ) {
        updateLocalPlayerDrivingInput( deltaTime );
    } else if ( !bCarGrounded && pCar != nullptr && gpPhysics != nullptr ) {
        // Fallback (no physics vehicle): one-shot cast-to-ground so the static
        // car settles onto the streamed terrain instead of clipping.
        // getGroundHeight takes absolute coordinates and rebases internally.
        CarBodyState *pBody = pCar->getBody();
        const float groundY = gpPhysics->getGroundHeight(
            pBody->WorldMatrix( 3, 0 ), pBody->WorldMatrix( 3, 2 ) );
        if ( groundY > -1.0e30f ) {
            const float targetY = groundY + kSpawnGroundClearance;
            pBody->WorldMatrix( 3, 1 ) = targetY;
            pBody->OffsetedWorldMatrix( 3, 1 ) = targetY;
            bCarGrounded = true;
        }
    }

    updatePauseMenuTrigger();

    updatePauseFade();

    updateCarHotReload();
}

void GameModeWorld::updateCarHotReload() {
    // FUN_007beb90 (inlined)
    if ( gCarHotReloadDelay != 0 ) {
        gCarHotReloadDelay--;
    }

    if ( gbCarHotReloadPending && gCarHotReloadDelay == 0 ) {
        gbCarHotReloadPending = false;
        loadHotReloadedCar();
        gbCarHotReloadRestoreDraw = true;
        gCarHotReloadDelay = kCarHotReloadDrawDelay;
    } else if ( gbCarHotReloadRestoreDraw && gCarHotReloadDelay == 0 ) {
        bDraw = true;
        gpWorld->setAreaStreamingEnabled( true );
        gCarHotReloadDelay = 1;
        gbCarHotReloadRestoreDraw = false;
    }

    if ( kCarHotReloadCooldown < GetTimeSeconds() - gCarHotReloadRequestTime ) {
        gbCarHotReloadCooldownElapsed = true;
    }

    if ( gCarHotReloadDelay != 0 || !gbCarHotReloadCooldownElapsed ||
         !gRequestedCarChange ) {
        return;
    }
    gRequestedCarChange = false;

    DBEntryCarPhysicsData *pNewCarData =
        gpDatabase->getCarDBEntry( gRequestedPlayerCarID );
    if ( pNewCarData == nullptr ) {
        return;
    }

    if ( gpCP2PGameService->getSessionPlayerCount() > 0 ) {
        gCarHotReloadRequestTime = GetTimeSeconds();
        gbCarHotReloadCooldownElapsed = false;
    }

    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr &&
         pLocalCar->getPhysicsVehicle()->isActive() ) {
        PhysicsLock lock;
        gCarHotReloadPose =
            pLocalCar->getPhysicsVehicle()->getChassisWorldMatrix();
    }

    const int32_t newCarID = gRequestedPlayerCarID;
    const int32_t currentCarID =
        ( pLocalCar != nullptr ) ? pLocalCar->getCarID() : -1;
    if ( newCarID != currentCarID ) {
        if ( pLocalCar != nullptr ) {
            PhysicsVehicle *pPhysicsVehicle = pLocalCar->getPhysicsVehicle();
            if ( pPhysicsVehicle != nullptr ) {
                PhysicsLock lock;
                bCarPhysicsFlag = pPhysicsVehicle->isInCinematicMode();
            }

            ReleaseLocalPlayerDriver( pLocalCar );

            gpCarState->unloadVehicle( pLocalCar, true, false );
            gpScenaric->getLocalPlayer().setCarState( nullptr );
            pPlayerPhysicsVehicle = nullptr;
        }

        gPlayerCarConfigID = newCarID;

        gpCP2PGameService->sendCarHasChanged( newCarID, carColorIndex,
                                              carRimIndex, carTireIndex );

        gbCarHotReloadPending = true;
        gCarHotReloadDelay = 1;
    }

    bDraw = false;
    gpWorld->setAreaStreamingEnabled( false );
}

void GameModeWorld::loadHotReloadedCar() {
    // FUN_007beb90 (inlined)
    const int32_t carID = gPlayerCarConfigID;

    VehicleSpawnParams params;
    params.Transform = gCarHotReloadPose;
    params.bSetPosition = true;
    params.bCastToGround = true;
    params.bResetCar = true;
    params.bCinematicMode = bCarPhysicsFlag;
    params.PhantomMode = 1;

    CarState *pLocalCar = nullptr;
    VehicleBaseResources *pResource =
        gpCarState->loadVehicleResources( carID, 0, -1, kNoPackHashcode, 0, 0,
                                          eVehicleResourceType::VRT_Exterior );
    if ( pResource != nullptr ) {
        pLocalCar =
            gpCarState->installVehicle( pResource, params, VIT_Player, 0 );
        if ( pLocalCar != nullptr ) {
            PlaceLocalPlayerDriver( pLocalCar, true );
        }
    }
    gpScenaric->getLocalPlayer().setCarState( pLocalCar );
    pPlayerPhysicsVehicle =
        ( pLocalCar != nullptr ) ? pLocalCar->getPhysicsVehicle() : nullptr;
    gpCP2PGameService->attachLocalCar( pLocalCar );

    mngHudChallenge.FUN_006e6a00( pLocalCar );

    gpPlayerData->applyDrivingOptions();
    gpCamera->setDrivingOptions( gpPlayerData->getCameraShake(),
                                 gpPlayerData->getRadialBlurIntensity() );

    carColorIndex = 0;
    if ( gpDatabase->getNumColors( carID ) > 0 ) {
        carTireIndex = 0;
        VehicleBase *pVehicle = ( pLocalCar != nullptr )
                                    ? pLocalCar->getVehicleInstance()
                                    : nullptr;
        if ( pVehicle != nullptr ) {
            pVehicle->applyPaint( uint32_t( carID ), ePaintType::PT_Default, 0,
                                  carRimIndex, 0, nullptr, nullptr, nullptr,
                                  nullptr );
        }
    }

    FlashPlayer *pHudPlayer = mngHudChallenge.getHudPlayer();
    if ( pHudPlayer != nullptr ) {
        pHudPlayer->setVariableValue( "/:PaintName", "" );
    }

    if ( pLocalCar != nullptr ) {
        pLocalCar->openConvertibleWindows();
    }

    if ( gpPlayerData != nullptr ) {
        CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
        if ( pCurrentCar != nullptr ) {
            pCurrentCar->setCarConfigID( uint32_t( carID ) );
        }
    }
}

void GameModeWorld::draw( float /*deltaTime*/, float /*totalTime*/ ) {
    // FUN_007bdc10
    if ( pGameMech != nullptr ) {
        pGameMech->draw();
    }
}

void GameModeWorld::pause() {
    // FUN_007be820
    GameModeScene::pause();

    CarState *pLocalCar = ( gpScenaric != nullptr )
                              ? gpScenaric->getLocalPlayer().getCarState()
                              : nullptr;
    if ( pLocalCar != nullptr ) {
        ReleaseLocalPlayerDriver( pLocalCar );

        if ( !gpTestDriveInstance->hasRequestedExit() &&
             gpTestDriveInstance->getActiveGameMode() != GM_OutroDemo ) {
            if ( pLocalCar->getPhysicsVehicle() != nullptr ) {
                PhysicsLock lock;
                pLocalCar->getPhysicsVehicle()->setPostponedPause( 1 );
            }
        } else {
            if ( pLocalCar->getPhysicsVehicle() != nullptr ) {
                pLocalCar->getPhysicsVehicle()->setSecondaryDrivingControl(
                    nullptr );
            }
            uninstallLocalPlayerCar();
        }

        GSCarDisplay::SetRealTimeEnvMappedCar( nullptr );
    }

    if ( bPaused ) {
        bPaused = false;
        onMenuPauseExit( true );
    }

    if ( gpPostFX != nullptr ) {
        PostFXStepGlowPause *pGlow =
            (PostFXStepGlowPause *)
                gpPostFX->getEffect<ePostFXStep::PFXS_GlowPause>();
        if ( pGlow != nullptr && pGlow->pModulate != nullptr &&
             pGlow->pModulate->isEnabled() && !gpPostFX->isFXLocked() ) {
            pGlow->pModulate->setEnabled( false );
        }
    }

    gpAI->getCopManager().stopVoices();
}

void GameModeWorld::destroy() {
    // FUN_007be670
    if ( gpActiveGM != nullptr ) {
        EventParameters *pMission = gpActiveGM->getMissionDescription();
        if ( pMission != nullptr ) {
            const uint32_t elapsedTime =
                uint32_t( gpTimer->SystemTotalTime - initializeTime );
            const char *pMissionName =
                pMission->getDatabaseName().getValue() < 0
                    ? pMission->getNameBuffer()
                    : pMission->getDatabaseName().getDisplayText();
            if ( pMissionName != nullptr ) {
                gpOnline->getServices().sendLogStat( pMissionName, "TIME", 200,
                                                     elapsedTime );
            }
        }
    }

    GameModeWorldBase::destroy();

    destroyGameMech();

    if ( gpCP2PGameService != nullptr ) {
        gpCP2PGameService->setSessionListener( nullptr );
    }
}

void GameModeWorld::onResourceStreamed() {
    // FUN_007be140
    GameModeScene::onResourceStreamed();

    MoviePlayer *pHud = gpFlash->getMoviePlayer( 1, 0 );
    if ( pHud != nullptr && pHud->MovieBank.isLoaded() &&
         pHud->MovieBank.getFlashPlayer() != nullptr ) {
        const bool bChallengeState =
            currentGameMode == GM_Mission && pGameMech != nullptr &&
            !pGameMech->getUnknown75C() && !gpScenaric->isFromDriveIn();
        pHud->MovieBank.getFlashPlayer()->setVariableValue(
            "/:state_Cha", bChallengeState ? 1 : 0 );
    }

    mngHudChallenge.initializeFlash();
}

bool GameModeWorld::onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) {
    // FUN_007be470
    switch ( *pMessage ) {
    case FlashMessage( "paou" ): // pause out
        bPaused = false;
        bPauseMenuActive = false;
        onMenuPauseExit( true );
        return true;
    case FlashMessage( "afok" ): // pause fade animation over
        onMenuPauseAnimOver();
        return true;
    case FlashMessage( "pain" ): // pause in
        onMenuPauseEnter();
        return true;
    case FlashMessage( "skip" ): {
        EntityCinematic *pArrestCinematic =
            gpAI->getCopManager().getArrestCinematic();
        if ( pArrestCinematic != nullptr ) {
            pArrestCinematic->stop( true );
        }
        return true;
    }
    default:
        return false;
    }
}

EventParameters *GameModeWorld::getMissionDescription() {
    // FUN_0042b4d0
    return &gpScenaric->getSelectedEventParameters();
}

void GameModeWorld::onPauseMenuRequested( bool bOpened ) {
    // FUN_007be2e0
    if ( bOpened ) {
        if ( gpWeather != nullptr ) {
            gpWeather->setUpdateTimerEnabled( false );
        }

        if ( gpAudio != nullptr ) {
            gpAudio->changeMixState( gpAudio->getMixFlags( "MixMenu" ) );
        }

        if ( gpTimer != nullptr ) {
            if ( gpTimer->PreviousGameSpeed != gpTimer->GameSpeed &&
                 gpTimer->GameSpeed != 0.0f ) {
                gpTimer->PreviousGameSpeed = gpTimer->GameSpeed;
            }
            gpTimer->GameSpeed = 0.0f;
        }

        if ( pauseFadeTimer == 0.0f && gpPostFX != nullptr &&
             !gpPostFX->isFXLocked() ) {
            PostFXStepGlowPause *pGlow =
                (PostFXStepGlowPause *)
                    gpPostFX->getEffect<ePostFXStep::PFXS_GlowPause>();
            if ( pGlow != nullptr && pGlow->pModulate != nullptr ) {
                const bool bEnable =
                    ( gpRender == nullptr ) || !gpRender->isHDREnabled();
                pGlow->pModulate->setEnabled( bEnable );
            }
        }
        pauseFadeTimer = gFXPFadeInDelay - pauseFadeTimer;
    }

    pauseMenuActivated();
}

void GameModeWorld::pauseMenuActivated() {
    // FUN_007bdbc0
    if ( gpMngHud != nullptr ) {
        FlashPlayer *pHudPlayer = gpMngHud->getHudPlayer();
        if ( pHudPlayer != nullptr ) {
            pHudPlayer->showFrame( "gps", "/", true );
        }
    }

    if ( gpFlash != nullptr && gpFlash->getMouse() != nullptr ) {
        gpFlash->getMouse()->field12_0x30 = false;
    }
    bPauseMenuActive = true;
}

void GameModeWorld::onMenuPauseAnimOver() {
    // FUN_007be3b0
    if ( gpTestDriveInstance != nullptr &&
         gpTestDriveInstance->getActiveGameMode() == GM_Mission &&
         getMissionDescription() != nullptr &&
         !gpScenaric->isTrainingLevel() ) {
        const int32_t spotType = getMissionDescription()->getSpotType();
        if ( spotType == 0xc0c1 || spotType == 0xc0c2 ) {
            return;
        }
    }

    gpPlayerData->requestSave( 1 );
}

void GameModeWorld::onMenuPauseExit( bool bRestoreState ) {
    // FUN_007be040
    if ( bRestoreState ) {
        if ( gpWeather != nullptr ) {
            gpWeather->setUpdateTimer( true, kPauseExitWeatherTimer );
        }

        if ( !hasRequestedExit() ) {
            if ( gpTimer != nullptr ) {
                gpTimer->GameSpeed = gpTimer->PreviousGameSpeed;
            }
            if ( gpAudio != nullptr ) {
                gpAudio->requestMixStateResync();
            }
        }

        pauseFadeTimer = gFXPFadeOutDelay - pauseFadeTimer;
    }

    if ( gpFlash != nullptr && gpFlash->getMouse() != nullptr ) {
        gpFlash->getMouse()->field12_0x30 = true;
    }
}

bool GameModeWorld::createGameMech( uint32_t mechID, int32_t mechType ) {
    // FUN_007bdc30
    destroyGameMech();

    gameMechID = mechID;
    gameMechType = mechType;

    if ( mechType == GameMechanism::MT_Player ) {
        pGameMech = new PlayerGameMech();
    } else if ( mechType == GameMechanism::MT_None ) {
        pGameMech = nullptr;
        return true;
    } else {
        pGameMech = new GameMechanism( mechType, mechID );
    }

    pGameMech->setOwner( this );
    if ( ( flags & 1 ) != 0 ) {
        pGameMech->initializeDriven();
    } else {
        pGameMech->initialize();
    }
    return true;
}

PlayerGameMech *GameModeWorld::getPlayerGameMech() const {
    return static_cast<PlayerGameMech *>( pGameMech );
}

void GameModeWorld::destroyGameMech() {
    // FUN_007bdc30 (inlined)
    if ( pGameMech != nullptr ) {
        pGameMech->terminate();
        delete pGameMech;
        pGameMech = nullptr;
    }

    mngActor.setGameMech( nullptr );
}

bool GameModeWorld::canEnterSpot() const {
    // FUN_00792d90
    bool bVehicleBusy = false;

    CarState *pLocalCar = ( gpScenaric != nullptr )
                              ? gpScenaric->getLocalPlayer().getCarState()
                              : nullptr;
    if ( pLocalCar != nullptr && pLocalCar->getPhysicsVehicle() != nullptr ) {
        const PhysicsVehicle *pVehicle = pLocalCar->getPhysicsVehicle();
        bVehicleBusy = pVehicle->isBike() && !pVehicle->isVirtual() &&
                       pVehicle->hasBikeRider();
    }

    return pGameMech != nullptr && getPlayerGameMech()->hasCurrentActivity() &&
           !bVehicleBusy;
}

void GameModeWorld::updatePauseMenuTrigger() {
    // FUN_007beb90
    PlayerConfiguration *pPlayerCfg =
        ( gpConfig != nullptr ) ? gpConfig->pPlayerConfig : nullptr;

    // Is any of the in-game (level 1) movies still fully active?
    const bool bMovieActive =
        ( gpFlash != nullptr ) && gpFlash->FUN_0099b1e0( 0, 1 );

    FlashPlayer *pHudPlayer =
        ( gpMngHud != nullptr ) ? gpMngHud->getHudPlayer() : nullptr;

    const bool bPauseMenuAllowed = ( ( flags >> 1 ) & 1 ) != 0;
    const bool bTriggered = ( pPlayerCfg != nullptr ) &&
                            ( IsActionPressed( pPlayerCfg->pMenuPause ) ||
                              !gEdSys.isWindowActivated() );

    if ( !bPauseMenuAllowed || gpConfig == nullptr ||
         gpConfig->NbMaxPlayers <= 0 || bPaused || !bTriggered ||
         bPauseMenuLocked || gpActiveGameMode == nullptr ||
         gpActiveGameMode->isMessageBoxVisible() || pHudPlayer == nullptr ||
         gpActiveGameMode->hasRequestedExit() || !bMovieActive ||
         gpMngFade == nullptr ||
         ( gpMngFade->getTransitionFlags() & 1 ) != 0 ) {
        return;
    }

    FlashClip hudClip;
    if ( !pHudPlayer->getClipPlayer( "/HUD", &hudClip ) ||
         hudClip.pSprite == nullptr ) {
        return;
    }

    if ( !hudClip.getProperty( eFlashProperty::FP_Visible ) ) {
        return;
    }

    bPaused = true;

    DeviceAction *pMenuPause = pPlayerCfg->pMenuPause;
    if ( pMenuPause != nullptr ) {
        const uint8_t actionFlags = pMenuPause->Flags;
        pMenuPause->Flags =
            uint8_t( ( ( actionFlags & 1 ) << 1 ) | ( actionFlags & 0xe1 ) );
    }

    onPauseMenuRequested( true );
}

void GameModeWorld::updateOdometerAutosave() {
    // FUN_007be750
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr ) {
        return;
    }

    const int32_t odometerKms = pLocalCar->getBody()->OdometerKms;
    if ( static_cast<float>( odometerKms ) <
         static_cast<float>( lastOdometerKms ) + 1.0f ) {
        return;
    }

    gpPlayerData->requestSave( 2 );

    AchievementsData *pAchievements =
        gpPlayerData->getLoadedSave()->getAchievements();
    if ( gpTestDriveInstance->getActiveGameMode() == GM_Mission &&
         pAchievements->getField516_0x204() && pAchievements->isReady() ) {
        pAchievements->setCurrentGameMode(
            gpTestDriveInstance->getActiveGameMode() );
    }
    pAchievements->notify( ACF_Road, false );

    lastOdometerKms = odometerKms;
}

void GameModeWorld::updateOdometer() {
    // FUN_007be1f0
    CarState *pLocalCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pLocalCar == nullptr ) {
        return;
    }

    const float distance = pLocalCar->getBody()->Distance;
    const float deltaKms = ( distance - lastDistance ) * 0.001f;

    gpPlayerData->getLoadedSave()->getDriver()->addOdometerKms( deltaKms );

    gpPlayerData->getLoadedSave()->getExtraChallenges()->addDistanceDriven(
        deltaKms );

    CarDesc *pCurrentCar = gpPlayerData->getCurrentCar();
    if ( pCurrentCar != nullptr ) {
        pCurrentCar->odometerKms += deltaKms;
    }

    lastDistance = distance;
}

void GameModeWorld::updatePauseFade() {
    // FUN_007bde50
    if ( gpPostFX == nullptr ) {
        return;
    }
    PostFXStepGlowPause *pGlow =
        (PostFXStepGlowPause *)
            gpPostFX->getEffect<ePostFXStep::PFXS_GlowPause>();

    if ( pauseFadeTimer == 0.0f ) {
        if ( !isPaused() ) {
            if ( !gpPostFX->isFXLocked() && pGlow != nullptr &&
                 pGlow->pModulate != nullptr ) {
                pGlow->pModulate->setEnabled( false );
            }
            if ( pGlow != nullptr ) {
                pGlow->field_0x3c = false;
            }
        }
        return;
    }

    if ( pGlow == nullptr || pGlow->pLuminanceFilter == nullptr ||
         pGlow->pBlur == nullptr || pGlow->pModulate == nullptr ) {
        return;
    }

    float lumStart, lumTarget;
    float blurTarget;
    int32_t numPass;
    float coeff0Start, coeff0Target;
    float coeff1Start, coeff1Target;
    float delay;

    if ( !isPaused() ) {
        // Fade out
        lumStart = 0.0f;
        lumTarget = pGlow->pLuminanceFilter->getLuminanceThreshold();
        blurTarget = pGlow->pBlur->getSampleSize();
        numPass = pGlow->pBlur->getNumPass();
        coeff0Start = 1.0f; // FLOAT_00f4165c
        coeff0Target = pGlow->pModulate->getCoefficient0();
        coeff1Start = 0.0f;
        coeff1Target = pGlow->pModulate->getCoefficient1();
        delay = gFXPFadeOutDelay;
    } else {
        // Fade in
        lumStart = gFXPLumThreshold;
        lumTarget = 0.0f;
        blurTarget = gFXPBlurSize;
        numPass = kFXPFadeInBlurPassCount;
        coeff0Start = gFXPModCoeff0;
        coeff0Target = 1.0f; // FLOAT_00f4165c
        coeff1Start = gFXPModCoeff0;
        coeff1Target = 0.0f;
        delay = gFXPFadeInDelay;
    }

    const float t = ( delay != 0.0f ) ? ( pauseFadeTimer / delay ) : 0.0f;

    float lum = ( lumTarget - lumStart ) * t + lumStart;
    const float blur = ( blurTarget - gFXPBlurSize ) * t + gFXPBlurSize;
    lum = Clamp( lum, 0.0f, 1.0f );

    pGlow->pLuminanceFilter->setLuminanceThreshold( lum );

    if ( numPass == 0 ) {
        numPass = 1;
    }
    pGlow->pBlur->setNumPass( numPass );
    if ( blur > 0.0f ) {
        pGlow->pBlur->setSampleSize( blur );
    }

    pGlow->pModulate->setCoefficient0( ( coeff0Target - coeff0Start ) * t +
                                       coeff0Start );
    pGlow->pModulate->setCoefficient1( ( coeff1Target - coeff1Start ) * t +
                                       coeff1Start );

    const float dt = ( gpTimer != nullptr ) ? gpTimer->SystemDeltaTime : 0.0f;
    pauseFadeTimer =
        ( pauseFadeTimer - dt > 0.0f ) ? ( pauseFadeTimer - dt ) : 0.0f;

    if ( !isPaused() && pauseFadeTimer == 0.0f ) {
        pGlow->field_0x3c = true;
    }
}
