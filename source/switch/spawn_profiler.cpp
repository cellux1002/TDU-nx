// OTDU_ADDITION (Switch-only): implementation of the spawn micro-profiler.
// See spawn_profiler.h for the full design notes.

#include "shared.h"
#include "switch/spawn_profiler.h"

#ifdef OTDU_SWITCH

#include "switch/switch_dbg.h"

namespace {
SpawnProfilerState gState;
SpawnProfilerSnapshot gLast;
} // namespace

SpawnProfilerState &SpawnProfilerCurrent() { return gState; }

void SpawnProfilerBeginSpawn( uint32_t carId ) {
    gState.snap = SpawnProfilerSnapshot();
    gState.snap.carId = carId;
}

void SpawnProfilerComplete( uint64_t displayTotalUs, uint64_t spawnTotalUs ) {
    SpawnProfilerSnapshot &snap = gState.snap;
    snap.bValid = true;
    snap.displayTotalUs = displayTotalUs;
    snap.spawnTotalUs = spawnTotalUs;
    gLast = snap;

    // Cold-spawn breakdown to nxlink: only the expensive ones matter
    // (>= 5 ms whole spawn, same gate as the existing Spawn SwDbg line).
    if ( spawnTotalUs >= 5000ull ) {
        SwDbg( "SpawnProfiler car=%u: total %.1f ms | display %.1f ms | "
               "cacheBuild %ux%.1fus=%u | nodes %u | findHash %ux%.0fus "
               "(max %.0f) | init %ux%.0fus (max %.0f) | alloc %ux%.0fus "
               "(max %.0f) | lockWait %.0fus\n",
               snap.carId, spawnTotalUs / 1000.0, displayTotalUs / 1000.0,
               snap.cacheBuildCalls,
               snap.cacheBuildCalls
                   ? (double)snap.cacheBuildUs / snap.cacheBuildCalls
                   : 0.0,
               (unsigned)( snap.cacheBuildUs ), snap.numNodes,
               snap.findHashCalls,
               snap.findHashCalls
                   ? (double)snap.findHashUs / snap.findHashCalls
                   : 0.0,
               (double)snap.findHashMaxUs, snap.initCalls,
               snap.initCalls ? (double)snap.initUs / snap.initCalls : 0.0,
               (double)snap.initMaxUs, snap.allocCalls,
               snap.allocCalls ? (double)snap.allocUs / snap.allocCalls : 0.0,
               (double)snap.allocMaxUs, (double)snap.lockWaitUs );
    }
}

const SpawnProfilerSnapshot &SpawnProfilerLast() { return gLast; }

#endif // OTDU_SWITCH
