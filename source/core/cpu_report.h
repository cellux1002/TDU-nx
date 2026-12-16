#pragma once

#if defined( OTDU_SWITCH )
#include <switch.h>
#elif defined( _M_X64 ) || defined( _M_IX86 )
#include <intrin.h>
#define OTDU_HAS_CPUID 1
#elif defined( __x86_64__ ) || defined( __i386__ )
#include <cpuid.h>
#define OTDU_HAS_CPUID 1
#elif defined( OTDU_MACOS )
#include <sys/sysctl.h>
#endif

#if defined( OTDU_SWITCH )
// Horizon: std::thread::hardware_concurrency() reports 0 (newlib has no
// sysconf(_SC_NPROCESSORS_ONLN)), so ask the kernel for the process core mask
// instead (usually 0x7 = 3 usable cores; core 3 is reserved for the system).
static inline uint32_t GetNumCpuCores() {
    u64 coreMask = 0;
    if ( R_SUCCEEDED( svcGetInfo( &coreMask, InfoType_CoreMask,
                                  CUR_PROCESS_HANDLE, 0 ) ) &&
         coreMask != 0 ) {
        return static_cast<uint32_t>( __builtin_popcountll( coreMask ) );
    }
    return 3;
}
#else
static inline uint32_t GetNumCpuCores() {
    const uint32_t numCores = std::thread::hardware_concurrency();
    return numCores != 0 ? numCores : 1;
}
#endif

static inline void LogCPUString() {
    char brand[64] = "Unknown";
#if defined( OTDU_HAS_CPUID )
    uint32_t registers[12] = {};
#if defined( _MSC_VER )
    int extendedInfo[4] = {};
    __cpuid( extendedInfo, 0x80000000 );
    if ( static_cast<uint32_t>( extendedInfo[0] ) >= 0x80000004u ) {
        for ( uint32_t i = 0u; i < 3u; i++ ) {
            __cpuid( reinterpret_cast<int *>( &registers[i * 4u] ),
                     static_cast<int>( 0x80000002u + i ) );
        }
    }
#else
    if ( __get_cpuid_max( 0x80000000u, nullptr ) >= 0x80000004u ) {
        for ( uint32_t i = 0u; i < 3u; i++ ) {
            __get_cpuid( 0x80000002u + i, &registers[i * 4u],
                         &registers[i * 4u + 1u], &registers[i * 4u + 2u],
                         &registers[i * 4u + 3u] );
        }
    }
#endif
    if ( registers[0] != 0u ) {
        memcpy( brand, registers, sizeof( registers ) );
        brand[sizeof( registers )] = '\0';
    }
#elif defined( OTDU_MACOS )
    size_t brandSize = sizeof( brand );
    sysctlbyname( "machdep.cpu.brand_string", brand, &brandSize, nullptr, 0 );
#endif

    const char *pBrand = brand;
    while ( *pBrand == ' ' ) {
        pBrand++;
    }

    OTDU_LOG_INFO( "CPU: %s (%u logical cores)\n", pBrand,
                   GetNumCpuCores() );
}
