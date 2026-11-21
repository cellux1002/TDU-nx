#include "shared.h"
#include "gm_online_replay.h"

#include "core/time.h"
#include "game/scenaric/gs_scenaric.h"
#include "input/ed_dev.h"
#include "input/input_device.h"
#include "online/gs_online.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/online_services.h"
#include "player_data/driver.h"
#include "player_data/gs_playerdata.h"
#include "player_data/player_data_interface.h"
#include "render/camera/camera_game.h"
#include "render/camera/gs_camera.h"
#include "tdu_instance.h"
#include "world/gs_world.h"
#include "world/mng_world.h"
#include "world/streaming_manager.h"

static constexpr uint32_t kResourcePollIntervalMs = 3000u;
static constexpr float kCameraTransitionTime = 1.0f; // FLOAT_00f4165c
static constexpr uint32_t kTransitionFlags = 0x27u;

// DAT_00f4191c..DAT_00f41928
static const Eigen::Vector4f
    kCameraPosition( 34780.0f, 234.0f, 34330.0f, 0.0f );
static const Eigen::Vector4f kCameraTarget( 34780.0f, 234.0f, 34332.0f, 0.0f );

static constexpr eGameMode kExitGameMode = GM_Living; // DAT_00f99428
static bool gbAnyKeyExits = false;                    // DAT_00f9942c

static uint32_t GetTickMs() {
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}

static void FlushStreaming() {
    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;
    pStreaming->setActiveRenderLayers( 1 );
}

GMOnlineReplay::GMOnlineReplay()
    : GameModeWorldBase(),
      mngFlash(),
      pResourceStatus( std::make_shared<ResourceRequestStatus>() ),
      pViewerStatus( std::make_shared<ViewerStreamStatus>() ),
      currentResourceID( 0u ),
      bResourcePending( false ),
      lastResourceRequestMs( 0u ),
      cameraPosition( kCameraPosition ),
      cameraTarget( kCameraTarget ) {
    // FUN_009bcc00
    registerManager( &mngFlash );
    setTransitionFlags( kTransitionFlags );
}

GMOnlineReplay::~GMOnlineReplay() {}

void GMOnlineReplay::resetState() {
    // FUN_009bc990
    currentResourceID = 0u;
    bResourcePending = false;
    *pResourceStatus = ResourceRequestStatus();
    cameraPosition = kCameraPosition;
    cameraTarget = kCameraTarget;
    gbAnyKeyExits = false;
}

void GMOnlineReplay::initialize() {
    // FUN_009bd070
    resetState();
    GameModeWorldBase::initialize();
    mngWorld.setDisableStreamingOnCar( true );
    FlushStreaming();
}

void GMOnlineReplay::reset() {
    // FUN_009bcf10
    resetState();
    GameModeScene::reset();
    if ( !bResourcePending ) {
        requestNextResource();
    }

    CameraGame *pCamera = gpCamera->findCamera( gpCamera->getBoundCarState() );
    if ( pCamera != nullptr ) {
        pCamera->setPosition( cameraPosition );
        pCamera->setTarget( cameraTarget );
        const Eigen::Vector4f up( 0.0f, 1.0f, 0.0f, 0.0f );
        pCamera->setUp( up );
        pCamera->updateMatrix( cameraPosition.head<3>(), up.head<3>(),
                               cameraTarget.head<3>() );
    }
    gpCamera->setNextCamera( pCamera, 0, kCameraTransitionTime );
}

void GMOnlineReplay::tick( float deltaTime, float totalTime ) {
    // FUN_009bcd60
    const uint32_t nowMs = GetTickMs();
    GameModeScene::tick( deltaTime, totalTime );
    gpCamera->findCamera( gpCamera->getBoundCarState() );
    gpWorld->setStreamingPosition( &cameraPosition );

    bool bExit = false;
    Device *pPad = gEdDev.getDevice( eDeviceType::DT_Other,
                                     gpScenaric->getSelectedPadIndex() );
    if ( pPad != nullptr ) {
        InputChannel *pButton = pPad->getChannel( "BUTTON_0" );
        if ( pButton != nullptr && ( pButton->Flags & 0x100u ) != 0 ) {
            bExit = true;
        }
    }
    if ( gbAnyKeyExits ) {
        Device *pKeyboard = gEdDev.getDevice( eDeviceType::DT_Keyboard, 0 );
        Device *pJoystick = gEdDev.getDevice( eDeviceType::DT_Other, 0 );
        bExit |=
            ( pKeyboard != nullptr && pKeyboard->hasChannelBeenPressed() ) ||
            ( pJoystick != nullptr && pJoystick->hasChannelBeenPressed() );
    }
    if ( bExit ) {
        requestExit();
        gpTestDriveInstance->setNextGameMode( kExitGameMode );
    }

    if ( bResourcePending && pResourceStatus->bDone ) {
        bResourcePending = false;
        lastResourceRequestMs = nowMs;
        if ( pResourceStatus->bSuccess ) {
            openViewerStream();
        } else {
            currentResourceID = 0u;
        }
    }

    if ( lastResourceRequestMs + kResourcePollIntervalMs < nowMs &&
         !bResourcePending ) {
        requestNextResource();
    }
}

void GMOnlineReplay::pause() {
    // FUN_009bcd40
    resetState();
    GameModeScene::pause();
}

void GMOnlineReplay::destroy() {
    // FUN_009bd000
    GameModeWorldBase::destroy();
    mngWorld.setDisableStreamingOnCar( false );
    FlushStreaming();
}

void GMOnlineReplay::requestNextResource() {
    // FUN_875b90
    gpOnline->getServices().sendGetNextResource(
        pResourceStatus, currentResourceID, edNetReplayStream::kTDUTVPrefix,
        edNetReplayStream::kTDUTVResourceType );
    bResourcePending = true;
}

void GMOnlineReplay::openViewerStream() {
    // FUN_009bcaf0
    const Driver *pDriver = gpPlayerData->getLoadedSave()->getDriver();
    const uint32_t streamID = pResourceStatus->Resource.getStreamID();
    OTDU_LOG_DEBUG( "GMOnlineReplay: TDU TV resource '%s' (stream %08X)\n",
                    pResourceStatus->Resource.Name.c_str(), streamID );
    gpOnline->getServices().sendOpenViewerStream( pViewerStatus, pDriver->ID,
                                                  pDriver->Nickname, streamID );
}
