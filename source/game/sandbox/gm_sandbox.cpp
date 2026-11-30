#include "shared.h"
#include "gm_sandbox.h"

#include "flash/gs_flash.h"
#include "gs_timer.h"
#include "world/gs_world.h"
#include "world/gs_world_streaming.h"
#include "world/streaming_manager.h"
#include "render/camera/gs_camera.h"
#include "render/camera/camera_game.h"
#include "render/camera/camera_mouse.h"

#ifdef OTDU_USE_IMGUI
#include "imgui.h"
#endif

// World position the sandbox overlook is pinned to and the spot it looks at.
static const Eigen::Vector4f
    kSandboxPositionA( 43300.0f, 6.0f, 47510.0f, 1.0f );
static const Eigen::Vector4f
    kSandboxPositionB( 43311.0f, 8.0f, 47515.0f, 1.0f );

bool gbEnableWorldViewer = false;

GMSandbox::GMSandbox()
    : GameModeWorld( 0 ),
      pFlash( nullptr ),
      mode( 0 ),
      bWorldViewerPending( false ) {
    // FUN_00726ef0
    setTransitionFlags( 0x27 );
}

GMSandbox::~GMSandbox() {
    // FUN_0042e4e0
}

void GMSandbox::initialize() {
    // FUN_00727210
    GameModeWorld::initialize();

    // Sandbox keeps streaming pinned: never restream when the car moves, force
    // a single update of the sector/area grids and stop drawing them.
    mngWorld.setDisableStreamingOnCar( true );

    StreamingManager *pStreaming = gpWorld->getStreamingManager();
    pStreaming->sectorManager.bNeedStreamUpdate = true;
    pStreaming->sectorManager.bDrawSector = false;
    pStreaming->areaGrid.bNeedStreamUpdate = true;
    pStreaming->areaGrid.bDrawArea = false;
    pStreaming->setActiveRenderLayers( 1 );
}

void GMSandbox::reset() {
    // FUN_00727000
    GameModeWorld::reset();

    mngHudChallenge.setEnabled( false );

    pFlash = gpFlash->getFlashPlayer( "SANDBOX" );
    if ( pFlash == nullptr ) {
        return;
    }

    // Pin the streaming center to the overlook so the world stays loaded around
    // it regardless of where the (frozen) player car sits.
    const bool bStreaming = gpWorldStreaming->isStreamingActive();
    if ( bStreaming ) {
        gpWorldStreaming->setStreamCenter( nullptr );
        gpWorldStreaming->setStreamCenterPosition( kSandboxPositionB );
        gpWorldStreaming->updateStreaming();
    }

    CarState *pTarget = gpCamera->getBoundCarState();

    // Cockpit camera (mode 1): sits at A, looks at B.
    CameraGame *pCamInterior = gpCamera->findCameraWithMode( 1, pTarget );
    if ( pCamInterior != nullptr ) {
        pCamInterior->setPosition( kSandboxPositionA );
        pCamInterior->setTarget( kSandboxPositionB );
        pCamInterior->updateMatrix( pCamInterior->getWorldPosition(),
                                    Eigen::Vector3f( 0.0f, 1.0f, 0.0f ),
                                    pCamInterior->getTarget() );
    }

    // Chase camera (mode 0): sits at B, looks at A. The original does not
    // null-check this one before using it.
    CameraGame *pCamChase = gpCamera->findCameraWithMode( 0, pTarget );
    pCamChase->setTarget( kSandboxPositionA );
    pCamChase->setPosition( kSandboxPositionB );

    // The original passes a null up vector, which CalculateWorldToCam defaults
    // to (0,1,0) (FUN_0050b5c0); pass it explicitly here.
    pCamChase->updateMatrix( pCamChase->getWorldPosition(),
                             Eigen::Vector3f( 0.0f, 1.0f, 0.0f ),
                             pCamChase->getTarget() );

    gpCamera->setCameraMode( 0, 0, 1.0f );
    gpWorld->setStreamingPositionPtr( pCamChase->getWorldPositionRW() );

    bWorldViewerPending = gbEnableWorldViewer;

    cameraPathEditor.reset(); // OTDU_ADDITION
}

void GMSandbox::tick( float deltaTime, float totalTime ) {
    // FUN_00726f80
    GameModeWorld::tick( deltaTime, totalTime );

    cameraPathEditor.tick( gpTimer->SystemDeltaTime ); // OTDU_ADDITION

    if ( bWorldViewerPending ) {
        bWorldViewerPending = false;
        mode = 1;
        setWorldViewerEnabled( true );

        CameraMouse *pCamMouse = gpCamera->getMouseCamera();
        if ( pCamMouse != nullptr ) {
            pCamMouse->setTarget( kSandboxPositionA );
            pCamMouse->setPosition( kSandboxPositionB );
        }
    }

    // Mirror the active chase camera's clip planes onto the global camera so
    // the sandbox view uses the per-camera near/far/Z setup.
    CameraGame *pCam =
        gpCamera->findCameraWithMode( 0, gpCamera->getBoundCarState() );
    if ( pCam == nullptr ) {
        // The original assumes a valid mode-0 camera; guard the port.
        return;
    }

    gpCamera->setNearPlane( pCam->getNearPlane() );
    gpCamera->setFarPlane( pCam->getFarPlane() );
    gpCamera->setEnableDepthAware( true );
    gpCamera->setInteriorNearPlane( pCam->getInteriorNearPlane() );
    gpCamera->setInteriorFarPlane( pCam->getInteriorFarPlane() );
    gpCamera->setEnableDepthAwareInterior( true );
}

#ifdef OTDU_USE_IMGUI
void GMSandbox::drawDebug( float deltaTime ) {
    ImGui::Text( "Mode:" );
    ImGui::SameLine();
    if ( ImGui::RadioButton( "Default", mode == 0 ) ) {
        mode = 0;
        setWorldViewerEnabled( false );
    }
    ImGui::SameLine();
    if ( ImGui::RadioButton( "World Viewer", mode == 1 ) ) {
        mode = 1;
        setWorldViewerEnabled( true );
    }

    ImGui::SeparatorText( "Bookmarks" );
    if ( ImGui::Button( "Manoa Falls" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 41464.73f, 88.72f, 25543.82f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Secret Island Teleporter" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 63519.45f, 223.50f, 46305.20f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Oahu Raceway" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 34569.15f, 3.06f, 45154.43f, 1.0f } );
    }

    if ( ImGui::Button( "Secret Island" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 64285.047f, 37.758f, 44133.129f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Japanese Temple" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 44802.07f, 88.87f, 32675.04f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Observatory" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 10643.63f, 864.36f, 23641.65f, 1.0f } );
    }

    if ( ImGui::Button( "AI Trainer Sector" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 9122.41f, 0.65f, 9847.77f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Tunnel" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 50037.879f, 356.729f, 40454.828f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Diamond Head" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 48442.840f, 190.627f, 52137.379f, 1.0f } );
    }
    if ( ImGui::Button( "Lighthouse car park" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 548.4f, 38.7f, 17767.62f, 1.0f } );
    }
    ImGui::SameLine();
    if ( ImGui::Button( "Pearl City" ) ) {
        gpCamera->getMouseCamera()->setPosition(
            { 31846.57f, 20.22f, 37179.66f, 1.0f } );
    }

    cameraPathEditor.drawDebug(); // OTDU_ADDITION
}
#endif

void GMSandbox::setWorldViewerEnabled( const bool state ) {
    uint32_t validMode = 0u;
    uint32_t movieIndex = 0u;
    bool bVar1 =
        gpFlash->getFlashMovieIndex( &validMode, &movieIndex, "SANDBOX" );
    if ( bVar1 ) {
        MoviePlayer *pMVar2 = gpFlash->getMoviePlayer( validMode, movieIndex );
        if ( pMVar2 ) {
            pMVar2->IsMoviePaused = state;
        }
    }

#ifdef OTDU_DEVBUILD
    gpCamera->toggleFreeCam();
#endif
}