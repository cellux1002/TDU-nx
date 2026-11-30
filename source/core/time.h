#pragma once

#include "system/ed_sys.h"

#ifdef OTDU_WIN32
inline const LARGE_INTEGER &GetPerformanceCounterFrequency() {
    static const LARGE_INTEGER frequency = []() {
        LARGE_INTEGER value = {};
        QueryPerformanceFrequency( &value );
        return value;
    }();
    return frequency;
}

inline double GetPerformanceCounterFrequencyInv() {
    static const double frequencyInv =
        GetPerformanceCounterFrequency().QuadPart != 0
            ? 1.0 / (double)GetPerformanceCounterFrequency().QuadPart
            : 0.0;
    return frequencyInv;
}

inline uint64_t GetTimeMonotonic() {
    LARGE_INTEGER local_c;
    BOOL BVar1 = QueryPerformanceCounter( &local_c );
    return BVar1 ? local_c.QuadPart : 0ull;
}

inline double MonotonicToMs( uint64_t param_1 ) {
    return static_cast<double>( (double)param_1 * 1000.0 /
                                GetPerformanceCounterFrequency().QuadPart );
}

inline float GetTimeSeconds() {
    DWORD DVar1 = GetTickCount();
    float fVar2 = (float)DVar1;

    if ( DVar1 < 0 ) {
        fVar2 = fVar2 + (float)4.294967e+09f;
    }

    return fVar2 * 0.001f;
}

inline float GetTimePrecise() {
    LARGE_INTEGER local_c;
    BOOL BVar1 = QueryPerformanceCounter( &local_c );
    return ( BVar1 == FALSE )
               ? 0.0f
               : static_cast<float>( local_c.QuadPart *
                                     GetPerformanceCounterFrequencyInv() );
}
#elif defined( OTDU_UNIX )

#if defined( OTDU_MACOS )
#include <mach/mach_time.h>
inline const mach_timebase_info_data_t &GetMachTimebaseInfo() {
    static const mach_timebase_info_data_t info = []() {
        mach_timebase_info_data_t value = {};
        mach_timebase_info( &value );
        return value;
    }();
    return info;
}

inline uint64_t GetTimeMonotonic() { return mach_absolute_time(); }

inline double MonotonicToMs( uint64_t param_1 ) {
    const mach_timebase_info_data_t &timebase = GetMachTimebaseInfo();
    uint64_t nanoseconds = ( param_1 * timebase.numer ) / timebase.denom;
    double seconds = (double)nanoseconds / 1e6;
    return seconds;
}

inline float GetTimeSeconds() {
    uint64_t machTime = mach_absolute_time();
    const mach_timebase_info_data_t &timebase = GetMachTimebaseInfo();
    uint64_t nanoseconds = ( machTime * timebase.numer ) / timebase.denom;
    double seconds = (double)nanoseconds / 1e9;

    return static_cast<float>( seconds );
}
#else
inline uint64_t GetTimeMonotonic() {
    struct timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return t.tv_sec * 1000000000UL + t.tv_nsec;
}

inline double MonotonicToMs( uint64_t param_1 ) {
    // TODO: Probably not correct
    return param_1 / 1000000.0;
}

inline float GetTimeSeconds() {
    struct timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );
    return float( t.tv_sec ) + float( t.tv_nsec ) * 1e-9f;
}
#endif

inline double GetTimePreciseBaseSeconds() {
    static const double baseSeconds = []() {
        struct timespec t;
        clock_gettime( CLOCK_MONOTONIC, &t );
        return double( t.tv_sec ) + double( t.tv_nsec ) * 1e-9;
    }();

    return baseSeconds;
}

inline float GetTimePrecise() {
    struct timespec t;
    clock_gettime( CLOCK_MONOTONIC, &t );

    const double seconds = double( t.tv_sec ) + double( t.tv_nsec ) * 1e-9;
    return static_cast<float>( seconds - GetTimePreciseBaseSeconds() );
}
#endif

inline float GetDeltaTimeSeconds() {
    // FUN_0099f070
    // Subtract start time in 64-bit before converting to float to avoid
    // catastrophic cancellation (GetTimeSeconds uses absolute boot time, whose
    // ULP at large values exceeds a typical frame delta).
    uint64_t elapsed = GetTimeMonotonic() - gEdSys.startTimeMonotonic;
    return static_cast<float>( MonotonicToMs( elapsed ) / 1000.0 );
}

inline uint32_t GetTickCountMs() {
    // FUN_00606ed0
    return uint32_t( MonotonicToMs( GetTimeMonotonic() ) );
}
