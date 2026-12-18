// Nintendo Switch (Horizon) entry point for OpenTDU.
// Raw-fs boot log first (survives any later crash — same path as m0/vk-spike),
// then devoptab mount + chdir so the engine's fopen()/std::filesystem I/O works.
#include "shared.h"
#include "tdu_instance.h"

#include <switch.h>
#include <switch/runtime/nxlink.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <exception>

#include "thread_affinity.h"

#ifdef OTDU_SWITCH

extern "C" int chdir(const char *path);

// Direct nxlink stream: stdio (stdout) gets hijacked/replaced during the
// engine's static init (consoleInit etc.), so we keep the raw socket fd and
// write diagnostics straight into it. Survives anything the engine does.
int g_nxlinkFd = -1;

namespace {
    FsFileSystem g_sdfs;
    FsFile       g_log;
    s64          g_logOff = 0;
    bool         g_logOk  = false;
}

static void nxstream(const char *s) {
    (void)s;
}

static void bootlog(const char *s) {
    // Logging disabled: the per-line synchronous nxlink write / SD flush was a
    // measurable stutter source on the main thread.
    (void)s;
}

static void bootlogHex(const char *name, unsigned v) {
    char buf[96];
    int n = snprintf(buf, sizeof(buf), "%s: 0x%08X\n", name, v);
    if (n > 0) bootlog(buf);
}

extern "C" void userAppInit(void) {
    // nxlink stdio needs sockets: the bsdsockets service is NOT auto-initialized
    // by libnx — without this, socket() fails and the console never connects.
    socketInitializeDefault();
    // Route stdout/stderr to the nxlink host when netloaded. userAppInit runs
    // after argvSetup (host parsed from the "_NXLINK_" argv tail) and BEFORE
    // the static constructors — so even a pre-main crash streams to the PC.
    g_nxlinkFd = nxlinkStdio();
    // Make the nxlink socket non-blocking: every log line (and every SwDbg
    // write) is a synchronous write() to this socket. Over Wi-Fi the send
    // buffer fills up and write() then blocks the calling thread (main!) for
    // tens of ms per line -> hitch. With O_NONBLOCK a full buffer drops the
    // line instead (write returns EAGAIN); diagnostics are best-effort.
    if ( g_nxlinkFd >= 0 ) {
        const int flags = fcntl( g_nxlinkFd, F_GETFL, 0 );
        if ( flags >= 0 ) {
            fcntl( g_nxlinkFd, F_SETFL, flags | O_NONBLOCK );
        }
    }
    nxstream( "userAppInit: nxlink stream up\n" );
}

extern "C" void userAppExit(void) {
}

// Watchdog: if the engine hangs during init (no render loop), exit cleanly
// back to hbmenu instead of forcing a power-cycle. Debug-only; remove once
// the game boots. Logs a marker so the live nxlink console shows where it died.
namespace {
    volatile int g_watchdogHit = 0;
}
static void watchdogThread(void *) {
    // Forwarder mode has a working Home button, and a cold boot legitimately
    // takes minutes (57MB shader cache + game data) — so this is a last-resort
    // 30min guard against a true infinite hang, not a boot limiter.
    svcSleepThread( 1800ULL * 1000000000ULL );
    if ( g_watchdogHit ) return;
    g_watchdogHit = 1;
    bootlog( "WATCHDOG: 30min timeout — engine hung, exiting\n" );
    fflush( stdout );
    exit( 0 );
}

int main(int argc, char *argv[]) {
    // Keep the engine main loop alone on core 2; worker threads go to 0/1
    // (see thread_affinity.h / posix_compat.cpp).
    SwitchPinCurrentThread( 2, -1 );
    // 1. Raw-fs boot log (no devoptab). Don't gate on fsInitialize's result —
    // the engine/SDL3 static init may already have the fs service up with a
    // result code that isn't "success" or "already initialized".
    Result rc_fs = fsInitialize();
    if (R_SUCCEEDED(fsOpenSdCardFileSystem(&g_sdfs))) {
        fsFsCreateDirectory(&g_sdfs, "/switch");
        fsFsCreateDirectory(&g_sdfs, "/switch/tdu-nx");
        Result rc_mk = fsFsCreateFile(&g_sdfs, "/switch/tdu-nx/boot.log", 0, 0);
        if (R_SUCCEEDED(rc_mk) || rc_mk == 0x402) {
            if (R_SUCCEEDED(fsFsOpenFile(&g_sdfs, "/switch/tdu-nx/boot.log",
                                         FsOpenMode_Write | FsOpenMode_Append, &g_log))) {
                fsFileSetSize(&g_log, 0);
                g_logOff = 0;
                g_logOk = true;
            }
        }
    }
    bootlog("TDU-nx Switch boot\n");
    bootlogHex("fsInitialize", (unsigned)rc_fs);
    {
        u64 mainTid = 0;
        svcGetThreadId(&mainTid, CUR_THREAD_HANDLE);
        char tidBuf[64];
        snprintf(tidBuf, sizeof(tidBuf), "mainTid=0x%llX\n",
                 (unsigned long long)mainTid);
        bootlog(tidBuf);
    }

    // Diagnostic: applet type (0=Application/title-takeover, 2=LibraryApplet/album)
    // and heap region size + max allocatable block probes.
    {
        AppletType at = appletGetAppletType();
        u64 heapAddr = 0, heapSize = 0;
        svcGetInfo(&heapAddr, InfoType_HeapRegionAddress, CUR_PROCESS_HANDLE, 0);
        svcGetInfo(&heapSize, InfoType_HeapRegionSize, CUR_PROCESS_HANDLE, 0);
        char buf[160];
        snprintf(buf, sizeof(buf), "appletType: %d heapAddr: 0x%llX heapSize: 0x%llX (%llu MB)\n",
                 (int)at, (unsigned long long)heapAddr, (unsigned long long)heapSize,
                 (unsigned long long)(heapSize >> 20));
        bootlog(buf);
        for ( size_t probe : { 32u<<20, 128u<<20, 256u<<20, 512u<<20 } ) {
            void *p = malloc(probe);
            snprintf(buf, sizeof(buf), "  malloc(%uMB): %s\n",
                     (unsigned)(probe>>20), p ? "OK" : "FAIL");
            bootlog(buf);
            if (p) free(p);
        }
    }

    // 2. devoptab mount so fopen()/std::filesystem work, then point the CWD at
    //    the app data folder. (No console — consoleInit crashed on this console
    //    in the vk-spike too.)
    Result sd = fsdevMountSdmc();
    bootlogHex("fsdevMountSdmc", (unsigned)sd);
    // NOTE: 0x559 means "already mounted" here, not OOM — the netloader runs
    // the NRO inside hbmenu's process, which mounted sdmc itself. libnx maps
    // every fsdevMountDevice -1 to LibnxError_OutOfMemory. The chdir below
    // validates that the device is actually usable either way.
    {
        int cd = chdir("sdmc:/switch/tdu-nx");
        char buf[64];
        snprintf(buf, sizeof(buf), "chdir: %d\n", cd);
        bootlog(buf);
    }
    // Request the highest stock performance configuration so the GPU/CPU do
    // not sit at the 307 MHz handheld floor (the game is CPU + bandwidth
    // bound: streaming/physics work is what stutters).
    {
        // apm:am performance configurations (switchbrew, PTM services):
        // Handheld: 0x92220007/08 (normal) 0x92220009/0A (boost)
        // Docked:   0x92220001/02 (normal) 0x92220003/04 (boost)
        u32 curCfg = 0;
        if ( R_SUCCEEDED( apmGetPerformanceConfiguration(
                 ApmPerformanceMode_Normal, &curCfg ) ) ) {
            char buf[128];
            snprintf( buf, sizeof( buf ), "apm: handheld config 0x%X\n",
                      curCfg );
            bootlog( buf );
        }
        // 0x92220007 / 0x92220008 are the stock handheld "boost clocks"
        // pair (Erista/Mariko); setting Normal mode's config raises both
        // CPU and GPU ceilings.
        Result rc = apmSetPerformanceConfiguration(
            ApmPerformanceMode_Normal, 0x92220007 );
        char buf[128];
        snprintf( buf, sizeof( buf ), "apm: setNormal 0x92220007 -> 0x%X\n",
                  rc );
        bootlog( buf );
        u32 gpuHz = 0;
        if ( R_SUCCEEDED( pcvInitialize() ) ) {
            pcvGetClockRate( PcvModule_GPU, &gpuHz );
            pcvExit();
            snprintf( buf, sizeof( buf ), "pcv: GPU clock %u MHz\n",
                      gpuHz / 1000000 );
            bootlog( buf );
        }
    }
    bootlog("calling InitAndRun\n");

    // Uncaught C++ exception -> print the type/what on the nxlink stream
    // before the runtime aborts (production build has no crash reporter).
    std::set_terminate( []() {
        nxstream( "TERMINATE: unhandled C++ exception\n" );
        try {
            std::rethrow_exception( std::current_exception() );
        } catch ( const std::exception &e ) {
            nxstream( "  what(): " );
            nxstream( e.what() );
            nxstream( "\n" );
        } catch ( ... ) {
            nxstream( "  (non-std exception)\n" );
        }
        fflush( stdout );
        _Exit( 1 );
    } );

    // Start the watchdog BEFORE the engine takes over.
    Thread wdThread;
    threadCreate(&wdThread, watchdogThread, nullptr, nullptr, 0x10000, 0x3E, 0);
    threadStart(&wdThread);

    // 3. Run the engine.
    int ret = TestDrive::InitAndRun((const char **)argv, argc);

    // Engine returned (graceful) — stop the watchdog.
    g_watchdogHit = 1;
    threadClose(&wdThread);

    char buf[64];
    snprintf(buf, sizeof(buf), "InitAndRun returned 0x%X (%d)\n", ret, ret);
    bootlog(buf);

    return ret;
}

#endif // OTDU_SWITCH
