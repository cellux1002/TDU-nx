// Platform Blue = Nintendo Switch (Horizon OS) via libnx.
// Jolt's console-abstraction layer: JPH_PLATFORM_BLUE is defined by the build
// (OpenTDU CMake for the switch target), and Jolt/Core/Core.h then includes this
// header for the low-level primitives it needs. libnx provides mutex/rwlock/
// condvar/svcGetSystemTick; everything else (std::thread, std::atomic, malloc,
// posix_memalign) already works through devkitA64's newlib.

#pragma once

// libnx's kernel headers have no extern "C" guards of their own — switch.h opens
// extern "C" { around them. We include them directly (to avoid pulling in all of
// switch.h), so open the same guard ourselves or C++ will mangle the names and
// the link will fail against libnx.a's C symbols.
#ifdef __cplusplus
extern "C" {
#endif
#include <switch/kernel/mutex.h>
#include <switch/kernel/rwlock.h>
#include <switch/kernel/condvar.h>
#include <switch/kernel/svc.h>
#ifdef __cplusplus
}
#endif

// newlib declares alloca here; Jolt's JPH_STACK_ALLOC uses it (Core.h only pulls
// <malloc.h> for MSVC, so GCC-on-Horizon needs this).
#include <alloca.h>

// Aliased because Jolt declares its own JPH::Mutex / JPH::SharedMutex.
typedef Mutex  JPH_BLUE_Mutex;
typedef RwLock JPH_BLUE_RwLock;

#define JPH_BREAKPOINT __builtin_trap()

#define JPH_PLATFORM_BLUE_GET_TICKS() svcGetSystemTick()

// --- Mutex ---------------------------------------------------------------------
#define JPH_PLATFORM_BLUE_MUTEX            JPH_BLUE_Mutex
#define JPH_PLATFORM_BLUE_MUTEX_INIT(m)    mutexInit(&(m))
#define JPH_PLATFORM_BLUE_MUTEX_DESTROY(m) ((void)0)
#define JPH_PLATFORM_BLUE_MUTEX_TRYLOCK(m) mutexTryLock(&(m))
#define JPH_PLATFORM_BLUE_MUTEX_LOCK(m)    mutexLock(&(m))
#define JPH_PLATFORM_BLUE_MUTEX_UNLOCK(m)  mutexUnlock(&(m))

// --- RwLock --------------------------------------------------------------------
#define JPH_PLATFORM_BLUE_RWLOCK             JPH_BLUE_RwLock
#define JPH_PLATFORM_BLUE_RWLOCK_INIT(r)     rwlockInit(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_DESTROY(r)  ((void)0)
#define JPH_PLATFORM_BLUE_RWLOCK_TRYRLOCK(r) rwlockTryReadLock(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_RLOCK(r)    rwlockReadLock(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_RUNLOCK(r)  rwlockReadUnlock(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_TRYWLOCK(r) rwlockTryWriteLock(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_WLOCK(r)    rwlockWriteLock(&(r))
#define JPH_PLATFORM_BLUE_RWLOCK_WUNLOCK(r)  rwlockWriteUnlock(&(r))

// --- Counting semaphore (Mutex + CondVar) --------------------------------------
typedef struct JPH_BLUE_Semaphore {
    JPH_BLUE_Mutex mMutex;
    CondVar        mCondVar;
    int            mCount;
} JPH_BLUE_Semaphore;

#define JPH_PLATFORM_BLUE_SEMAPHORE JPH_BLUE_Semaphore

static inline bool JPH_PLATFORM_BLUE_SEMAPHORE_INIT(JPH_BLUE_Semaphore &s) {
    mutexInit(&s.mMutex);
    condvarInit(&s.mCondVar);
    s.mCount = 0;
    return true;
}

static inline void JPH_PLATFORM_BLUE_SEMAPHORE_DESTROY(JPH_BLUE_Semaphore &s) {
    (void)s;
}

static inline void JPH_PLATFORM_BLUE_SEMAPHORE_SIGNAL(JPH_BLUE_Semaphore &s, int num_to_release) {
    mutexLock(&s.mMutex);
    s.mCount += num_to_release;
    for (int i = 0; i < num_to_release; ++i) {
        condvarWakeOne(&s.mCondVar);
    }
    mutexUnlock(&s.mMutex);
}

static inline void JPH_PLATFORM_BLUE_SEMAPHORE_WAIT(JPH_BLUE_Semaphore &s, int num_to_acquire) {
    mutexLock(&s.mMutex);
    while (s.mCount < num_to_acquire) {
        condvarWait(&s.mCondVar, &s.mMutex);
    }
    s.mCount -= num_to_acquire;
    mutexUnlock(&s.mMutex);
}
