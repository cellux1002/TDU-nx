#pragma once

// Horizon thread placement (OTDU_SWITCH).
//
// App threads may run on cores 0..2 (core 3 is reserved for the OS). By
// default libnx gives every pthread 0x3B (preemptive time-slice) and the
// process-wide core mask, so the main thread, physics/Jolt, Vulkan submit,
// async I/O, streaming and audio all compete for the same cores.
//
// Policy: core 2 = main thread only, core 1 = physics + Jolt workers, core 0 =
// everything else (I/O, streaming, audio, submit, ...).
//
// On non-Switch builds these are inline no-ops (keeps call sites clean).

#ifdef OTDU_SWITCH

#ifdef __cplusplus
extern "C" {
#endif

// Pins the calling thread to `core` (0..2). `priority` < 0 leaves the current
// thread priority untouched; 0x2C is the usual main-thread priority, 0x3B the
// preemptive worker priority.
void SwitchPinCurrentThread( int core, int priority );

// Sets the core/priority applied to threads created afterwards by the calling
// thread (TestDriveThread, std::thread, Jolt job workers...). Sticky until
// changed; -1 = default policy (core 0).
void SwitchSetNewThreadAffinity( int core, int priority );

#ifdef __cplusplus
}
#endif

inline void SwitchPinCurrentThread( int core ) {
    SwitchPinCurrentThread( core, -1 );
}
inline void SwitchSetNewThreadAffinity( int core ) {
    SwitchSetNewThreadAffinity( core, -1 );
}

#else

inline void SwitchPinCurrentThread( int, int = -1 ) {}
inline void SwitchSetNewThreadAffinity( int, int = -1 ) {}

#endif
