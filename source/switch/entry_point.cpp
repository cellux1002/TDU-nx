// Nintendo Switch (Horizon) entry point for OpenTDU.
// Mounts the SD card via devoptab (so the engine's fopen()/std::filesystem I/O
// works), points the working directory at sdmc:/switch/opentdu, and prints a
// self-diagnostic boot banner so failures are visible without a log file.
#include "shared.h"
#include "tdu_instance.h"

#include <switch.h>
#include <unistd.h>
#include <stdio.h>

#ifdef OTDU_SWITCH

namespace {
    constexpr const char *kDataDir = "sdmc:/switch/opentdu";
}

// newlib for devkitA64 doesn't declare chdir(); we provide it in posix_compat.cpp.
extern "C" int chdir(const char *path);

extern "C" void userAppInit(void) {
}

extern "C" void userAppExit(void) {
}

int main(int argc, char *argv[]) {
    // On-screen console for diagnostics. SDL3's window will cover it once the
    // game renders; if the engine exits early it stays visible.
    consoleInit(NULL);

    // Mount the SD card so fopen()/std::filesystem work (the engine does all its
    // I/O through the C library). Needs title-takeover heap; album-applet OOMs.
    Result fs_rc = fsInitialize();
    printf("OpenTDU Switch port\n");
    printf("fsInitialize   : 0x%08X\n", (unsigned)fs_rc);
    consoleUpdate(NULL);

    Result sd_rc = fsdevMountSdmc();
    printf("fsdevMountSdmc : 0x%08X\n", (unsigned)sd_rc);

    int chdir_rc = -1;
    if (R_SUCCEEDED(sd_rc)) {
        chdir_rc = chdir(kDataDir);
        printf("chdir(%s): %d\n", kDataDir, chdir_rc);
    }
    printf("calling InitAndRun...\n");
    consoleUpdate(NULL);
    svcSleepThread(2000000000ULL); // 2 s so the boot results are readable

    // Give SDL3 a clean display (console and the game window both use the VI).
    consoleExit(NULL);

    int rc = TestDrive::InitAndRun((const char **)argv, argc);

    // Re-assert the console so the exit code is readable even after the engine
    // has torn its window down (or if it never opened one).
    consoleInit(NULL);
    printf("\nInitAndRun returned 0x%X (%d)\n", rc, rc);
    consoleUpdate(NULL);
    svcSleepThread(5000000000ULL); // 5 s

    consoleExit(NULL);
    return rc;
}

#endif // OTDU_SWITCH
