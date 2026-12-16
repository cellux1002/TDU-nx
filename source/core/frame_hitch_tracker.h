#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

struct FrameHitchStats {
    // PSOs compilation
    std::atomic<uint32_t> NumPSOBuilds{ 0u };
    std::atomic<uint64_t> PSOBuildUs{ 0ull };

    // Memory allocations
    std::atomic<uint32_t> NumMemoryAllocations{ 0u };
    std::atomic<uint64_t> MemoryAllocationBytes{ 0ull };
    std::atomic<uint64_t> MemoryAllocationUs{ 0ull };
    std::atomic<uint32_t> NumMemoryFrees{ 0u };
    std::atomic<uint64_t> MemoryFreeUs{ 0ull };

    std::atomic<uint32_t> NumBuffersCreated{ 0u };
    std::atomic<uint32_t> NumUploads{ 0u };
    std::atomic<uint64_t> UploadBytes{ 0ull };

    // Main thread blocked on the submit thread
    std::atomic<uint64_t> SubmitWaitUs{ 0ull };

    // Submit thread
    std::atomic<uint64_t> QueueSubmitUs{ 0ull };
    std::atomic<uint64_t> AcquireUs{ 0ull };
    std::atomic<uint64_t> PresentUs{ 0ull };
    std::atomic<uint64_t> FenceWaitUs{ 0ull };
    std::atomic<uint64_t> RetireUs{ 0ull };

    // PSO cache writeback to disk
    std::atomic<uint64_t> PipelineCacheSaveUs{ 0ull };

    // Physics steps (physics thread, or main thread when the thread is off)
    std::atomic<uint32_t> NumPhysicsSteps{ 0u };
    std::atomic<uint64_t> PhysicsStepUs{ 0ull };
    std::atomic<uint64_t> PhysicsStepMaxUs{ 0ull };

    // OTDU_ADDITION: main-thread phase breakdown (Switch diagnostics).
    // tick: services / game mode / managers; flush: begin / record / end /
    // present / prepare.
    std::atomic<uint64_t> TickServicesUs{ 0ull };
    std::atomic<uint64_t> TickGameModeUs{ 0ull };
    std::atomic<uint64_t> TickManagersUs{ 0ull };
    std::atomic<uint64_t> FlushBeginUs{ 0ull };
    std::atomic<uint64_t> FlushRecordUs{ 0ull };
    std::atomic<uint64_t> FlushEndUs{ 0ull };
    std::atomic<uint64_t> FlushPresentUs{ 0ull };
    std::atomic<uint64_t> FlushPrepareUs{ 0ull };
};

extern FrameHitchStats gFrameHitchStats;

class ScopedHitchTimer {
public:
    explicit ScopedHitchTimer( std::atomic<uint64_t> &counter,
                               std::atomic<uint64_t> *pMaxCounter = nullptr )
        : counter( counter ),
          pMaxCounter( pMaxCounter ),
          start( std::chrono::steady_clock::now() ) {}

    ~ScopedHitchTimer() {
        const uint64_t elapsedUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start )
                .count() );
        counter.fetch_add( elapsedUs, std::memory_order_relaxed );

        if ( pMaxCounter != nullptr ) {
            uint64_t currentMax =
                pMaxCounter->load( std::memory_order_relaxed );
            while ( elapsedUs > currentMax &&
                    !pMaxCounter->compare_exchange_weak(
                        currentMax, elapsedUs, std::memory_order_relaxed ) ) {
            }
        }
    }

    ScopedHitchTimer( const ScopedHitchTimer & ) = delete;
    ScopedHitchTimer &operator=( const ScopedHitchTimer & ) = delete;

private:
    std::atomic<uint64_t> &counter;
    std::atomic<uint64_t> *pMaxCounter;
    std::chrono::steady_clock::time_point start;
};

inline void AddHitchCount( std::atomic<uint32_t> &counter,
                           const uint32_t value = 1u ) {
#ifdef OTDU_DEVBUILD
    counter.fetch_add( value, std::memory_order_relaxed );
#endif
}

inline void AddHitchBytes( std::atomic<uint64_t> &counter,
                           const uint64_t value ) {
#ifdef OTDU_DEVBUILD
    counter.fetch_add( value, std::memory_order_relaxed );
#endif
}

void FrameHitchTrackerOnFrameEnd();