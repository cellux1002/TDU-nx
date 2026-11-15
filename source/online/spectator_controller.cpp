#include "shared.h"
#include "spectator_controller.h"

#include "config/gs_config.h"
#include "core/time.h"
#include "flash/mng_fade.h"
#include "game/mng_hud.h"
#include "game/scenaric/entity/entity_driver.h"
#include "game/scenaric/gs_scenaric.h"
#include "game/scenaric/local_player.h"
#include "game/vehicle/car_state.h"
#include "game/vehicle/gs_car_display.h"
#include "game/vehicle/vehicle_base.h"
#include "input/input_device.h"
#include "online/p2p_game_service.h"
#include "physics/gs_physics.h"
#include "physics/vehicle/physics_vehicle.h"
#include "player_data/gs_playerdata.h"
#include "render/camera/camera_game.h"
#include "render/camera/gs_camera.h"
#include "render/gs_render.h"
#include "render/mng_env_map.h"
#include "world/gs_world.h"
#include "world/mng_world.h"
#include "world/sector_manager.h"
#include "world/streaming_manager.h"

static constexpr uint32_t kAutoSwitchMinMs = 10000u;
static constexpr uint32_t kFadeHoldMs = 3000u;     // 0xbb8
static constexpr uint32_t kStaleCarDataMs = 1400u; // 0x578
static constexpr float kFadeDecay = 0.5555556f;    // DAT_00f419d8
static constexpr float kCameraTimer = 99.0f;       // DAT_00f417e8
static constexpr float kTransitionTime = 1.0f;     // DAT_00f4165c
static constexpr int32_t kReplayCameraMode = 9;
static constexpr uint8_t kOpaque = 0xffu;
static constexpr uint32_t kPadConfigIgnition = 3u;
static constexpr uint32_t kPadConfigBike = 4u;

static uint32_t GetTickMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static VehicleBase *GetDisplayVehicle( CarState *pCar ) {
    // FUN_008af010
    VehicleBase *pVehicle = pCar->getVehicleInstance();
    if ( pVehicle == nullptr ||
         ( pVehicle->getType() != VehicleBase::eType::VBT_Car &&
           pVehicle->getType() != VehicleBase::eType::VBT_Bike ) ) {
        return nullptr;
    }
    return pVehicle;
}

static bool IsCurrentAreaReady( const StreamingManager &streaming ) {
    // FUN_00418590
    const Area *pArea = streaming.areaGrid.pCurrentArea;
    return pArea != nullptr && pArea->coords.posX >= 0 &&
           pArea->coords.posX < int32_t( streaming.areaGrid.numAreas ) &&
           pArea->coords.posY >= 0 &&
           pArea->coords.posY < int32_t( streaming.areaGrid.numSubAreas ) &&
           pArea->state == 1;
}

static bool IsWorldStreamedAround( const Eigen::Vector4f &position ) {
    // FUN_0085f730 (inlined)
    if ( !gpWorld->isStreamedAround( &position, true, false ) ) {
        return false;
    }
    const StreamingManager *pStreaming = gpWorld->getStreamingManager();
    const Sector *pSector = pStreaming->sectorManager.pCurrentSector;
    return pSector != nullptr && pSector->state == 1 &&
           IsCurrentAreaReady( *pStreaming );
}

static void HideCar( CarState *pCar ) {
    // FUN_0085f410 (inlined)
    VehicleBase *pVehicle = pCar->getVehicleInstance();
    if ( pVehicle == nullptr || !pVehicle->isInstalled() ) {
        return;
    }
    pVehicle->setShouldDraw( false );
    EntityDriver *pDriver = pCar->getDriver();
    if ( pDriver != nullptr && pDriver->getInstanceRefCount() > 0 ) {
        pDriver->removeInstanceReference();
    }
}

static bool IsSpectatable( P2PPlayer *pPlayer, const int32_t index ) {
    // FUN_0085f0a0 (inlined)
    if ( pPlayer == nullptr ||
         index == gpCP2PGameService->getLocalPlayerIndex() ) {
        return false;
    }
    CarState *pCar = pPlayer->getCarState();
    if ( pCar == nullptr ) {
        return false;
    }
    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    VehicleBase *pDisplay = pCar->getVehicleInstance();
    return pVehicle != nullptr && pVehicle->isActive() &&
           !pPlayer->isInLobby() && pDisplay != nullptr &&
           pDisplay->isInstalled() && pDisplay->shouldDraw();
}

static bool HasPhysicsVehicle( P2PPlayer *pPlayer ) {
    if ( pPlayer == nullptr ) {
        return false;
    }
    CarState *pCar = pPlayer->getCarState();
    return pCar != nullptr && pCar->getPhysicsVehicle() != nullptr;
}

SpectatorController::SpectatorController()
    : bActive( false ),
      bInitialized( false ),
      unknown0x18( -1 ),
      autoSwitchTick( 0u ),
      lastSwitchTick( 0u ),
      fadeStartTick( 0u ),
      fadeTargetAlpha( 0u ),
      fadeAlpha( 0u ),
      fadeR( 0u ),
      fadeG( 0u ),
      fadeB( 0u ),
      bFadeEncoded( false ),
      fadeDrawList(),
      unknown0x784( false ),
      bSwitchRequested( false ),
      bSwitchAllowed( false ),
      pSavedCamera( nullptr ),
      bLocalCarWasPaused( false ),
      bSwitchToPrevious( false ),
      bSavedMouseCam( false ),
      bLocalCarHidden( false ),
      lastValidTick( 0u ) {}

bool SpectatorController::initialize() {
    // FUN_0085eff0
    if ( fadeDrawList.isInitialized() ) {
        return true;
    }
    DrawStreams streams;
    streams.Normals = '\0';
    streams.Diffuse = '\x01';
    streams.Specular = '\0';
    streams.UVMap = '\0';
    streams.Tangent = '\0';
    streams.Binormal = '\0';
    streams.bIndex16 = '\x01';
    streams.Custom = '\0';
    fadeDrawList.initialize( 10, 0x14, 0, true, &streams, nullptr, false );
    return true;
}

void SpectatorController::terminate() {
    // FUN_0087c620 (inlined)
    bActive = false;
    if ( fadeDrawList.isInitialized() ) {
        fadeDrawList.destroy();
    }
}

bool SpectatorController::enter() {
    // FUN_0085f410
    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    if ( !gpCP2PGameService->isInSession() || pLocal == nullptr ) {
        return false;
    }

    bInitialized = false;
    unknown0x18 = -1;
    autoSwitchTick = 0u;
    bSwitchAllowed = true;
    bSwitchRequested = false;
    unknown0x784 = false;
    bLocalCarWasPaused = false;
    bLocalCarHidden = false;
    bSavedMouseCam = gpCamera->isMouseCam();

    CarState *pCar = pLocal->getCarState();
    if ( pCar != nullptr && pCar->getPhysicsVehicle() != nullptr ) {
        PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
        bLocalCarWasPaused = pVehicle->isPaused();
        {
            PhysicsLock lock;
            pVehicle->setPostponedPause( 1 );
        }
        VehicleBase *pDisplay = pCar->getVehicleInstance();
        if ( pDisplay != nullptr && pDisplay->isInstalled() ) {
            bLocalCarHidden = true;
            HideCar( pCar );
        }
    }

    gpCP2PGameService->bNameTagGateScreenshot = false;
    pSavedCamera = gpCamera->getActiveCamera();
    bActive = true;
    return true;
}

void SpectatorController::exit() {
    // FUN_0085f540
    bActive = false;
    bSwitchAllowed = false;
    if ( gpMngFade != nullptr && gpMngFade->isRenderingLogo() ) {
        gpMngFade->setRenderLogo( false );
    }
    if ( gpMngWorld != nullptr ) {
        gpMngWorld->setDisableStreamingOnCar( false );
        gpMngWorld->setDisableStreamingOnCamera( true );
    }

    gpCamera->resetVehicleCameraSelection();
    gpCamera->setNextCamera( pSavedCamera, 0, kTransitionTime );
    gpCamera->setMouseCam( bSavedMouseCam );
    gpCP2PGameService->bNameTagGateScreenshot = true;
    gpCP2PGameService->setSpectatedPlayerIndex( -1 );

    CarState *pCar = gpScenaric->getLocalPlayer().getCarState();
    if ( pCar == nullptr || pCar->getPhysicsVehicle() == nullptr ) {
        return;
    }

    PhysicsVehicle *pVehicle = pCar->getPhysicsVehicle();
    const Matrix4x4f_t chassisMatrix = pVehicle->getChassisWorldMatrix();
    gpCamera->setBoundCarState( pCar );
    gpCamera->setTargetPhysEntity( pVehicle );
    {
        PhysicsLock lock;
        pVehicle->setPostponedPause( bLocalCarWasPaused ? 1 : 2 );
    }
    Eigen::Vector4f streamingPosition = chassisMatrix.row( 3 ).transpose();
    gpWorld->setStreamingPosition( &streamingPosition );
    gpCamera->setBoundCarState( pCar );
    gpCamera->setTargetPhysEntity( pVehicle );
    if ( gpMngHud != nullptr ) {
        gpMngHud->FUN_006e6a00( pCar );
    }

    VehicleBase *pDisplay = pCar->getVehicleInstance();
    if ( bLocalCarHidden && pDisplay != nullptr && pDisplay->isInstalled() ) {
        pDisplay->setShouldDraw( true );
        EntityDriver *pDriver = pCar->getDriver();

        if ( pDriver != nullptr && pDriver->getInstanceRefCount() > 0 ) {
            pDriver->addInstanceReference();
        }
    }
}

void SpectatorController::scheduleAutoSwitch() {
    // FUN_0085ef80
    autoSwitchTick =
        uint32_t( rand() % kAutoSwitchMinMs ) + kAutoSwitchMinMs + GetTickMs();
}

void SpectatorController::setFade( const uint8_t r,
                                   const uint8_t g,
                                   const uint8_t b,
                                   const uint8_t alpha ) {
    // FUN_0085ef40
    fadeStartTick = GetTickMs();
    fadeTargetAlpha = alpha;
    fadeR = r;
    fadeG = g;
    fadeB = b;
}

void SpectatorController::selectNextPlayer() {
    // FUN_0085f0a0
    int32_t index = gpCP2PGameService->getSpectatedPlayerIndex();
    if ( index >= 0 &&
         !HasPhysicsVehicle( gpCP2PGameService->getPlayer( index ) ) ) {
        index = -1;
    }

    const int32_t maxPlayers = gpCP2PGameService->getMaxPlayers();
    for ( int32_t tries = 0; tries < maxPlayers; tries++ ) {
        index++;
        if ( index >= gpCP2PGameService->getMaxPlayers() ) {
            index = 0;
        }
        if ( IsSpectatable( gpCP2PGameService->getPlayer( index ), index ) ) {
            gpCP2PGameService->setSpectatedPlayerIndex( index );
            return;
        }
    }
}

void SpectatorController::selectPreviousPlayer() {
    // FUN_0085f1a0
    int32_t index = gpCP2PGameService->getSpectatedPlayerIndex();
    if ( index >= 0 &&
         !HasPhysicsVehicle( gpCP2PGameService->getPlayer( index ) ) ) {
        index = -1;
    }

    const int32_t maxPlayers = gpCP2PGameService->getMaxPlayers();
    for ( int32_t tries = 0; tries < maxPlayers; tries++ ) {
        index--;
        if ( index < 0 ) {
            index = gpCP2PGameService->getMaxPlayers() - 1;
        }
        if ( IsSpectatable( gpCP2PGameService->getPlayer( index ), index ) ) {
            gpCP2PGameService->setSpectatedPlayerIndex( index );
            return;
        }
    }
}

void SpectatorController::selectPlayer( const int32_t playerIndex ) {
    // FUN_0085f2a0
    P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( playerIndex );
    if ( pPlayer == nullptr ||
         playerIndex == gpCP2PGameService->getLocalPlayerIndex() ) {
        return;
    }
    CarState *pCar = pPlayer->getCarState();
    PhysicsVehicle *pVehicle =
        ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle == nullptr || !pVehicle->isActive() || pPlayer->isInLobby() ||
         pPlayer->isPaused() ) {
        return;
    }
    setFade( 0u, 0u, 0u, kOpaque );
    gpCP2PGameService->setSpectatedPlayerIndex( playerIndex );
}

void SpectatorController::update() {
    // FUN_0085f730
    const uint32_t now = GetTickMs();
    if ( !gpCP2PGameService->isInSession() ) {
        exit();
        return;
    }

    P2PPlayer *pLocal = gpCP2PGameService->getLocalPlayer();
    bool bSwitched = false;
    if ( pLocal == nullptr ) {
        lastValidTick = GetTickMs();
        return;
    }

    CarState *pLocalCar = pLocal->getCarState();
    if ( !bInitialized ) {
        bInitialized = true;
        gpCP2PGameService->setSpectatedPlayerIndex( -1 );
        unknown0x18 = -1;
        lastSwitchTick = 0u;
        bFadeEncoded = false;
        unknown0x784 = false;
        bSwitchRequested = false;
        bSwitchToPrevious = false;
        setFade( 0u, 0u, 0u, kOpaque );
    }

    if ( pLocalCar != nullptr ) {
        PhysicsVehicle *pVehicle = pLocalCar->getPhysicsVehicle();
        if ( pVehicle != nullptr && pVehicle->isActive() &&
             !pVehicle->isPaused() ) {
            PhysicsLock lock;
            pVehicle->setPostponedPause( 1 );
        }
        HideCar( pLocalCar );
    }

    setFade( 0u, 0u, 0u, kOpaque );
    if ( gpCP2PGameService->getSpectatedPlayerIndex() == -1 ) {
        selectNextPlayer();
        bSwitched = gpCP2PGameService->getSpectatedPlayerIndex() != -1;
    }
    if ( bSwitchRequested ) {
        bSwitchRequested = false;
        if ( bSwitchToPrevious ) {
            selectPreviousPlayer();
        } else {
            selectNextPlayer();
        }
        if ( gpCP2PGameService->getSpectatedPlayerIndex() == -1 ) {
            exit();
            return;
        }
        bSwitched = true;
    }

    if ( gpCP2PGameService->getSpectatedPlayerIndex() == -1 ) {
        int32_t numCandidates = 0;
        int32_t lastCandidate = -1;
        for ( int32_t i = 0; i < gpCP2PGameService->getMaxPlayers(); i++ ) {
            P2PPlayer *pPlayer = gpCP2PGameService->getPlayer( i );
            if ( pPlayer != nullptr && pPlayer->isActive() &&
                 pPlayer->getCar().getState() == CP2PCar::S_Loading &&
                 pPlayer != pLocal ) {
                numCandidates++;
                lastCandidate = i;
            }
        }
        if ( numCandidates == 0 ) {
            gpCamera->resetVehicleCameraSelection();
            lastValidTick = GetTickMs();
            exit();
            return;
        }
        gpCP2PGameService->setSpectatedPlayerIndex( lastCandidate );
    }

    const int32_t spectatedIndex = gpCP2PGameService->getSpectatedPlayerIndex();
    P2PPlayer *pSpectated = gpCP2PGameService->getPlayer( spectatedIndex );
    if ( pSpectated == nullptr ) {
        gpCP2PGameService->setSpectatedPlayerIndex( -1 );
        lastValidTick = GetTickMs();
        return;
    }

    gpCamera->setMouseCam( false );
    CarState *pCar = pSpectated->getCarState();
    PhysicsVehicle *pVehicle =
        ( pCar != nullptr ) ? pCar->getPhysicsVehicle() : nullptr;
    if ( pVehicle == nullptr || !pVehicle->isActive() ) {
        lastValidTick = GetTickMs();
        return;
    }

    CameraGame *pVehicleCamera = gpCamera->getActiveCamera();
    gpCamera->findCameraWithMode( kReplayCameraMode,
                                  gpCamera->getBoundCarState() );
    gpCamera->setBoundCarState( pCar );
    if ( !gpCamera->isInReplayMode() ) {
        if ( gpMngWorld != nullptr ) {
            gpMngWorld->setDisableStreamingOnCar( true );
            gpMngWorld->setDisableStreamingOnCamera( false );
        }
        gpCamera->setMouseCam( false );
        gpCamera->setTargetPhysEntity( pVehicle );
        gpCamera->setReplayMode( true, true );
        Eigen::Vector4f target =
            Eigen::Vector4f( 3.0f, -2.0f, 0.0f, 1.0f ).normalized();
        target.w() = 1.0f;
        if ( pVehicleCamera != nullptr ) {
            pVehicleCamera->setTarget( target );
        }
        lastValidTick = GetTickMs();
        return;
    }

    gpCamera->setTargetPhysEntity( pVehicle );
    if ( gpMngHud != nullptr ) {
        gpMngHud->FUN_006e6a00( pCar );
    }
    if ( !IsWorldStreamedAround( pLocal->getLastKnownPosition() ) ) {
        lastValidTick = GetTickMs();
        return;
    }

    if ( bSwitched ) {
        OTDU_LOG_DEBUG( "[SPECTATOR] switching to player %d (name=%s), IP=> "
                        "%s\n",
                        spectatedIndex, pSpectated->getName(),
                        pSpectated->getAddress().toString().c_str() );
        VehicleBase *pDisplay = GetDisplayVehicle( pCar );
        if ( pDisplay != nullptr ) {
            pDisplay->setRealTimeEnvMap( nullptr, false, nullptr );
        }
    }

    if ( now <= lastValidTick + kFadeHoldMs ) {
        return;
    }
    if ( pSpectated->getReplication().LastRetimeReceivedMs + kStaleCarDataMs <
         CP2PGameService::GetTimeMs() ) {
        lastValidTick = now;
        return;
    }

    setFade( 0u, 0u, 0u, 0u );
    VehicleBase *pDisplay = GetDisplayVehicle( pCar );
    if ( gpMngEnvMap != nullptr && gpCurEnvMappedCar != pDisplay ) {
        GSCarDisplay::SetRealTimeEnvMappedCar( pDisplay );
    }
    lastSwitchTick = now;
    if ( !bSwitchAllowed ) {
        return;
    }

    PlayerConfiguration *pCfg = &gpConfig->pPlayerConfig[0];
    const uint32_t padConfig = gpPlayerData->getLocalPlayerData().PadConfig;
    DeviceAction *pPreviousAction = nullptr;
    if ( padConfig < kPadConfigIgnition ) {
        if ( IsActionPressed( pCfg->pCarBackview ) ) {
            setFade( 0u, 0u, 0u, kOpaque );
            bSwitchToPrevious = false;
            bSwitchRequested = true;
            return;
        }
        pPreviousAction = pCfg->pCarLight;
    } else if ( padConfig == kPadConfigIgnition ) {
        if ( IsActionPressed( pCfg->pCarIgnition ) ) {
            setFade( 0u, 0u, 0u, kOpaque );
            bSwitchToPrevious = false;
            bSwitchRequested = true;
            return;
        }
        pPreviousAction = pCfg->pCarLight;
    } else if ( padConfig == kPadConfigBike ) {
        if ( IsActionPressed( pCfg->pCarGearDown ) ) {
            setFade( 0u, 0u, 0u, kOpaque );
            bSwitchToPrevious = false;
            bSwitchRequested = true;
            return;
        }
        pPreviousAction = pCfg->pBikeGearUp;
    } else {
        return;
    }

    if ( IsActionPressed( pPreviousAction ) ) {
        setFade( 0u, 0u, 0u, kOpaque );
        bSwitchToPrevious = true;
        bSwitchRequested = true;
    }
}

void SpectatorController::encodeFade() {
    // FUN_0085f330
    bFadeEncoded = false;
    if ( fadeTargetAlpha < fadeAlpha ) {
        const float step =
            float( fadeAlpha - fadeTargetAlpha ) * kFadeDecay + 0.5f;
        fadeAlpha = uint8_t( fadeAlpha - uint8_t( uint32_t( step ) ) );
    } else {
        fadeAlpha = fadeTargetAlpha;
    }
    if ( fadeAlpha == 0u ) {
        return;
    }

    bFadeEncoded = true;
    const Viewport &viewport = gpRender->getViewport2D();
    fadeDrawList.beginPrimitive( ePrimitiveType::PT_TriangleStrip, 4 );
    fadeDrawList.setDiffuse( 0, ColorRGBA( fadeR, fadeG, fadeB, fadeAlpha ) );
    fadeDrawList.pushVertex( 0.0f, 0.0f, -1.0f );
    fadeDrawList.pushVertex( viewport.Width, 0.0f, -1.0f );
    fadeDrawList.pushVertex( 0.0f, viewport.Height, -1.0f );
    fadeDrawList.pushVertex( viewport.Width, viewport.Height, -1.0f );
    fadeDrawList.commitPrimitive();
}

void SpectatorController::draw() {
    // FUN_0085fd30
    if ( !bActive ) {
        return;
    }

    update();
    fadeDrawList.reset();
    encodeFade();
    gpRender->getRenderPass<eRenderPass::RP_Before2D>()
        .pScene->enqueueDynamicDrawList( &fadeDrawList );

    if ( gpMngFade == nullptr ) {
        return;
    }
    if ( fadeAlpha != 0u ) {
        if ( !gpMngFade->isRenderingLogo() ) {
            gpMngFade->setRenderLogo( true );
        }
    } else if ( gpMngFade->isRenderingLogo() ) {
        gpMngFade->setRenderLogo( false );
    }
}
