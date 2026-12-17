#pragma once
// OTDU_ADDITION (Switch-only): micro-profiler for the traffic-car spawn.
//
// The recurring FreeRide stutter is a cold traffic spawn whose display phase
// (`VehicleTraffic::instantiate` -> `setupHiearchy` ->
// `FileCollection3D::instantiate`) costs hundreds of ms the first time a car
// model is seen. This profiler breaks that phase into its constituent costs
// with nanosecond resolution and *unconditional* capture (no 2 ms threshold,
// no whole-frame hitch gate), so a single on-device run shows exactly where
// the time goes. The latest snapshot is shown live in the ImGui overlay.
//
// Accumulators are plain (non-atomic) members: the spawn runs on the main
// thread, so this is diagnostics-only and never used for correctness.

#include <stdint.h>

#ifdef OTDU_SWITCH

#include <chrono>

struct SpawnProfilerSnapshot {
    bool bValid = false;
    uint32_t carId = 0;

    // Render3DD::buildLookupCaches — builds the three unordered_maps on the
    // first (cold) access to a car model's 3DD. Prime suspect.
    uint32_t cacheBuildCalls = 0;
    uint64_t cacheBuildUs = 0; // cumulative

    // per-node work (recursive FileCollection3D instantiate)
    uint32_t numNodes = 0;
    uint32_t findHashCalls = 0;
    uint64_t findHashUs = 0;    // Render3DD::findInstanceHashcode cumulative
    uint64_t findHashMaxUs = 0; //      ... and worst single call
    uint32_t initCalls = 0;
    uint64_t initUs = 0;        // Instance::initialize cumulative
    uint64_t initMaxUs = 0;     //      ... and worst single call
    uint32_t allocCalls = 0;
    uint64_t allocUs = 0;       // gInstanceAllocator + gHiearchyNodeAllocator
    uint64_t allocMaxUs = 0;
    uint64_t lockWaitUs = 0;    // gCollectionMutex contention

    // whole-spawn totals, filled in at SpawnProfilerComplete()
    uint64_t displayTotalUs = 0; // instantiateTraffic() (display phase)
    uint64_t spawnTotalUs = 0;   // AiPool::installVehicle() (whole spawn)
};

// Monotonic nanosecond clock, shared by SpawnProfilerTimer and manual call
// sites (e.g. Render3DD::buildLookupCaches) so every span uses one clock.
inline uint64_t SpawnProfilerNowNs() {
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch() )
            .count() );
}

// RAII scoped timer: adds elapsed time to `cumulative` and tracks the worst
// single call in `max`, bumping `calls`. Cheap, inline, no allocation.
class SpawnProfilerTimer {
public:
    SpawnProfilerTimer( uint64_t &cumulative, uint64_t &max, uint32_t &calls )
        : cumulative( cumulative ), max( max ), calls( calls ),
          start( nowNs() ) {
        calls += 1;
    }
    ~SpawnProfilerTimer() {
        const uint64_t us = ( nowNs() - start ) / 1000ull;
        cumulative += us;
        if ( us > max ) {
            max = us;
        }
    }
    SpawnProfilerTimer( const SpawnProfilerTimer & ) = delete;
    SpawnProfilerTimer &operator=( const SpawnProfilerTimer & ) = delete;

private:
    static uint64_t nowNs() { return SpawnProfilerNowNs(); }
    uint64_t &cumulative;
    uint64_t &max;
    uint32_t &calls;
    uint64_t start;
};

struct SpawnProfilerState {
    SpawnProfilerSnapshot snap;
};

SpawnProfilerState &SpawnProfilerCurrent();

void SpawnProfilerBeginSpawn( uint32_t carId );
void SpawnProfilerComplete( uint64_t displayTotalUs, uint64_t spawnTotalUs );

// Last completed snapshot for the overlay (diagnostic read; a torn read is
// harmless and visually momentary).
const SpawnProfilerSnapshot &SpawnProfilerLast();

// Convenience macros so call sites stay one line and nothing happens on non-
// Switch builds.
#define SPAWN_PROFILE_BEGIN( carId ) SpawnProfilerBeginSpawn( carId )
#define SPAWN_PROFILE_COMPLETE( displayUs, spawnUs )                            \
    SpawnProfilerComplete( displayUs, spawnUs )
#define SPAWN_PROFILE_NODE() SpawnProfilerCurrent().snap.numNodes += 1
#define SPAWN_PROFILE_UNIQ2( a, b ) a##b
#define SPAWN_PROFILE_UNIQ( a ) SPAWN_PROFILE_UNIQ2( a, __LINE__ )
#define SPAWN_PROFILE_TIMER( cumulative, max, calls )                           \
    SpawnProfilerTimer SPAWN_PROFILE_UNIQ( timer )                              \
    ( ( cumulative ), ( max ), ( calls ) )

#else // !OTDU_SWITCH

struct SpawnProfilerSnapshot {};

#define SPAWN_PROFILE_BEGIN( carId ) ( (void)0 )
#define SPAWN_PROFILE_COMPLETE( displayUs, spawnUs ) ( (void)0 )
#define SPAWN_PROFILE_NODE() ( (void)0 )
#define SPAWN_PROFILE_TIMER( cumulative, max, calls ) ( (void)0 )

#endif // OTDU_SWITCH
