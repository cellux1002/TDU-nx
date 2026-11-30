#include "shared.h"
#include "scene_drive_in.h"

#include "config/gs_config.h"
#include "filesystem/gs_file.h"
#include "render/camera/gs_camera.h"

static constexpr const char *kDefaultDriveInBank = "Interior/IDI_A.bnk";

SceneDriveIn::SceneDriveIn()
    : SceneInterior(), interiorBank(), bInteriorReady( false ) {
    // FUN_0079d860
}

SceneDriveIn::~SceneDriveIn() {
    // FUN_0079d7f0
}

void SceneDriveIn::loadBank() {
    // FUN_0079d9c0
    char bankPath[512] = {};
    if ( !BuildInteriorBankPath( GM_Invalid, bankPath ) ) {
        snprintf( bankPath, sizeof( bankPath ), "%s%s",
                  gpConfig->getResRootPath(), kDefaultDriveInBank );
    }

    if ( !interiorBank.isLoaded() ) {
        if ( interiorBank.loadBank( gpFile, bankPath ) ) {
            interiorBank.loadContentAsync();
        }
    }

    if ( interiorBank.isLoaded() ) {
        enter( &interiorBank, false );
        gpCamera->setMouseCam( false );
    }
}

void SceneDriveIn::terminate() {
    // FUN_0079d7a0
    leave();
    interiorBank.unload();
    gpCamera->setMouseCam( true );
}

void SceneDriveIn::tickScene() {
    // FUN_0079d9a0
    tick();
    if ( getState() == SIS_Ready ) {
        bInteriorReady = true;
    }
}
