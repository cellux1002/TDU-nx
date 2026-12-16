#pragma once
// Tiny direct-to-nxlink debug printer for OTDU_SWITCH bring-up tracing.
// Writes straight to the nxlink socket fd (bypasses stdout/log macros).
#ifdef OTDU_SWITCH
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <switch.h>
extern int g_nxlinkFd;
static inline void SwDbg( const char *fmt, ... ) {
    if ( g_nxlinkFd < 0 ) {
        return;
    }
    char b[512];
    va_list ap;
    va_start( ap, fmt );
    int n = vsnprintf( b, sizeof( b ), fmt, ap );
    va_end( ap );
    if ( n > 0 ) {
        size_t len = (size_t)n < sizeof( b ) ? (size_t)n : sizeof( b ) - 1;
        write( g_nxlinkFd, b, len );
    }

    // Throttled heap report (every ~2 s, 19.2 MHz system tick).
    static u64 s_lastMemTick = 0;
    u64 now = svcGetSystemTick();
    if ( s_lastMemTick == 0 || now - s_lastMemTick >= 38400000ULL ) {
        s_lastMemTick = now;
        struct mallinfo mi = mallinfo();
        u64 procUsed = 0, procTotal = 0;
        svcGetInfo( &procUsed, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE,
                    0 );
        svcGetInfo( &procTotal, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE,
                    0 );
        char m[224];
        int mn = snprintf( m, sizeof( m ),
                           "[MEM] used=%u KB free=%u KB total=%u KB | "
                           "proc used=%u MB total=%u MB\n",
                           (unsigned)(mi.uordblks >> 10),
                           (unsigned)(mi.fordblks >> 10),
                           (unsigned)((mi.uordblks + mi.fordblks) >> 10),
                           (unsigned)(procUsed >> 20),
                           (unsigned)(procTotal >> 20) );
        if ( mn > 0 ) {
            write( g_nxlinkFd, m, (size_t)mn );
        }
    }
}
#else
#define SwDbg( ... ) ( (void)0 )
#endif
