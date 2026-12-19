#include "shared.h"
#include "gs_system.h"

#include "ed_sys.h"
#include "game/gm_base.h"

#if defined( OTDU_SWITCH )
#include <chrono>
static inline uint64_t SwitchSysNowUs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now().time_since_epoch() )
            .count() );
}
#endif

GSSystem *gpSystem = nullptr; // DAT_00fa3fd0

GSSystem::GSSystem() : GameSystem() {
    // FUN_009dde20
    OTDU_ASSERT( gpSystem == nullptr );
    gpSystem = this;
}

GSSystem::~GSSystem() {
    // FUN_009ea650
    gpSystem = nullptr;
}

bool GSSystem::initialize( TestDriveGameInstance *param_2 ) {
    // FUN_0098f020
    pGameInstance = param_2;
    bPaused = false;

    int32_t backendInit = gEdSys.initialize();
    if ( backendInit != 0 ) {
        OTDU_LOG_ERROR(
            "System backend initialization failed! (check opentdu.log)\n" );
        return false;
    }

    return true;
}

void GSSystem::tick( float totalTime, float deltaTime ) {
    // FUN_0098ef20
#if defined( OTDU_SWITCH )
    const uint64_t t0 = SwitchSysNowUs();
    gEdSys.pollEvents();
    gGameTickPhaseAccum.PollEventsUs += SwitchSysNowUs() - t0;
#else
    gEdSys.pollEvents();
#endif
}

void GSSystem::terminate() {
    // FUN_0098ef30
    gEdSys.destroy();
}
