#include "shared.h"
#include "scene_club.h"

#include "config/gs_config.h"
#include "filesystem/gs_file.h"
#include "render/camera/gs_camera.h"

static constexpr const char *kDefaultClubBank = "Interior/ICH_C.bnk";

SceneClub::SceneClub() : SceneInterior(), interiorBank() {
    // FUN_00774930
}

SceneClub::~SceneClub() {}

void SceneClub::loadBank() {
    // FUN_007a7900
    char bankPath[512] = {};
    if ( !BuildInteriorBankPath( GM_Invalid, bankPath ) ) {
        snprintf( bankPath, sizeof( bankPath ), "%s%s",
                  gpConfig->getResRootPath(), kDefaultClubBank );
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

void SceneClub::terminate() {
    // FUN_007a78a0
    leave();
    interiorBank.unload();
    gpCamera->setMouseCam( true );
}
