#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <typeinfo>

#if defined( _WIN32 )
#include <intrin.h>
#endif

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
    std::atomic<uint64_t> PhysicsStepLockWaitUs{ 0ull };

    // Main thread blocked on the physics mutex
    std::atomic<uint64_t> MainPhysicsLockWaitUs{ 0ull };

    // Main thread blocked on the file instanciation worker
    std::atomic<uint64_t> InstanciationWaitUs{ 0ull };

    // File instanciation worker (counted when the resource is done)
    std::atomic<uint32_t> NumInstanciations{ 0u };
    std::atomic<uint64_t> InstanciationUs{ 0ull };
    std::atomic<uint64_t> InstanciationMaxUs{ 0ull };

    // Files read while the caller waits, and by the file worker (counted when
    // the read is done)
    std::atomic<uint32_t> NumBlockingReads{ 0u };
    std::atomic<uint64_t> BlockingReadUs{ 0ull };
    std::atomic<uint32_t> NumAsyncReads{ 0u };
    std::atomic<uint64_t> AsyncReadUs{ 0ull };
    std::atomic<uint64_t> AsyncReadMaxUs{ 0ull };

    // Main thread waiting for every pending file to be read and instanciated
    std::atomic<uint64_t> FileFlushUs{ 0ull };

    // Audio thread mixing one block (audio graph mutex held)
    std::atomic<uint32_t> NumAudioMixBlocks{ 0u };
    std::atomic<uint64_t> AudioMixUs{ 0ull };
    std::atomic<uint64_t> AudioMixMaxUs{ 0ull };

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
    // Audio thread mixing one stream entry (sound instance)
    std::atomic<uint32_t> NumAudioEntryMixes{ 0u };
    std::atomic<uint32_t> NumAudioEntryAdvances{ 0u };
    std::atomic<uint32_t> NumAudioEntryCapHits{ 0u };
};

// Slowest stream entry mixed since the last hitch log
struct HitchAudioEntry {
    uint64_t ElapsedUs = 0ull;
    float PlaybackRatio = 0.0f;
    int32_t FrameCount = 0;
    int32_t WrittenFrames = 0;
    int32_t Advances = 0;
    int32_t SourceSampleRate = 0;
    int32_t SourceChannelCount = 0;
    int32_t EndSample = 0;
    int32_t LoopStartSample = 0;
    int32_t LoopEndSample = 0;
    int32_t LoopCount = 0;
    int32_t MarkerCount = 0;
    int32_t PlayingState = 0;
    bool bSample = false;
};

extern FrameHitchStats gFrameHitchStats;

class ScopedHitchTimer {
public:
    explicit ScopedHitchTimer( std::atomic<uint64_t> &counter,
                               std::atomic<uint64_t> *pMaxCounter = nullptr )
#if !defined( OTDU_SWITCH )
        : counter( counter ),
          pMaxCounter( pMaxCounter ),
          start( std::chrono::steady_clock::now() )
#endif
    {
#if defined( OTDU_SWITCH )
        (void)counter;
        (void)pMaxCounter;
#endif
    }

    ~ScopedHitchTimer() {
#if !defined( OTDU_SWITCH )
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
#endif
    }

    ScopedHitchTimer( const ScopedHitchTimer & ) = delete;
    ScopedHitchTimer &operator=( const ScopedHitchTimer & ) = delete;

private:
#if !defined( OTDU_SWITCH )
    std::atomic<uint64_t> &counter;
    std::atomic<uint64_t> *pMaxCounter;
    std::chrono::steady_clock::time_point start;
#endif
};

inline void AddHitchCount( std::atomic<uint32_t> &counter,
                           const uint32_t value = 1u ) {
#if defined( OTDU_DEVBUILD ) && !defined( OTDU_SWITCH )
    counter.fetch_add( value, std::memory_order_relaxed );
#else
    (void)counter;
    (void)value;
#endif
}

inline void AddHitchBytes( std::atomic<uint64_t> &counter,
                           const uint64_t value ) {
#if defined( OTDU_DEVBUILD ) && !defined( OTDU_SWITCH )
    counter.fetch_add( value, std::memory_order_relaxed );
#else
    (void)counter;
    (void)value;
#endif
}

// Audio thread: keeps the entry if it is the slowest one so far (never blocks)
void RecordHitchAudioEntry( const HitchAudioEntry &entry );

// Cheap timestamp for the audio graph timings: TSC cycles on Windows (the unit
// of QueryThreadCycleTime), nanoseconds elsewhere.
inline uint64_t GetHitchTicks() {
#if defined( _WIN32 )
    return __rdtsc();
#else
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now().time_since_epoch() )
            .count() );
#endif
}

// CPU time of the calling thread, in GetHitchTicks units
uint64_t GetHitchThreadCPUTicks();

// Audio thread only: self time (children excluded) of one audio graph node
void AccumulateHitchAudioNode( const char *pName, const uint64_t ticks );

// Audio thread only, once per mix call: hands the call's node times, its wall
// time and the audio thread CPU time to the tracker (never blocks)
void PublishHitchAudioMix( const uint64_t wallTicks, const uint64_t cpuTicks );

// Set on the thread ending the frames (the main thread).
extern thread_local bool gbHitchMainThread;

void FrameHitchTrackerOnFrameEnd();

// OTDU_ADDITION: per-frame trace marks (Switch diagnostics). Each mark stores
// its offset (us) from the frame start; the marks are dumped together with a
// hitch log line so the slow frame can be broken down after the fact.
void HitchTraceBeginFrame();
void HitchTrace( const char *pTag, uint32_t arg = 0 );

// Main thread only: named slices of the frame, the slowest of which are logged
// with each hitch.
void RecordHitchSection( const char *pCategory,
                         const char *pName,
                         const uint64_t elapsedUs );

// Services and managers without a name fall back to their type name
template <typename T>
inline const char *GetHitchSectionName( const T *pObject ) {
    const char *pName = pObject->getName();
    return ( strcmp( pName, "NoName" ) == 0 ) ? typeid( *pObject ).name()
                                              : pName;
}

#ifdef OTDU_DEVBUILD
// Main thread blocked on a contended lock (logged as a "wait" section, which is
// not added to the section total as it is nested in another section)
inline void
RecordHitchWait( const char *pLockName,
                 const std::chrono::steady_clock::time_point start ) {
    RecordHitchSection(
        "wait", pLockName,
        static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - start )
                .count() ) );
}
#endif

class ScopedHitchSection {
public:
    ScopedHitchSection( const char *pCategory, const char *pName )
#ifdef OTDU_DEVBUILD
        : pCategory( pCategory ),
          pName( pName ),
          start( std::chrono::steady_clock::now() )
#endif
    {
    }

    ~ScopedHitchSection() {
#ifdef OTDU_DEVBUILD
        RecordHitchSection(
            pCategory, pName,
            static_cast<uint64_t>(
                std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::steady_clock::now() - start )
                    .count() ) );
#endif
    }

    ScopedHitchSection( const ScopedHitchSection & ) = delete;
    ScopedHitchSection &operator=( const ScopedHitchSection & ) = delete;

#ifdef OTDU_DEVBUILD
private:
    const char *pCategory;
    const char *pName;
    std::chrono::steady_clock::time_point start;
#endif
};

// OTDU_ADDITION: RAII trace mark, emitted only when the scope took at least
// the given time (ms); the mark's arg is the duration in 0.1 ms units.
class ScopedHitchTrace {
public:
    explicit ScopedHitchTrace( const char *pTag, double minMs = 2.0 )
#if !defined( OTDU_SWITCH )
        : pTag( pTag ),
          minUs( uint64_t( minMs * 1000.0 ) ),
          startUs( std::chrono::duration_cast<std::chrono::microseconds>(
                       std::chrono::steady_clock::now().time_since_epoch() )
                       .count() )
#endif
    {
        (void)pTag;
        (void)minMs;
    }
    ~ScopedHitchTrace() {
#if !defined( OTDU_SWITCH )
        const uint64_t elapsedUs =
            uint64_t( std::chrono::duration_cast<std::chrono::microseconds>(
                          std::chrono::steady_clock::now().time_since_epoch() )
                          .count() ) -
            startUs;
        if ( elapsedUs >= minUs ) {
            HitchTrace( pTag, uint32_t( elapsedUs / 100 ) );
        }
#endif
    }
    ScopedHitchTrace( const ScopedHitchTrace & ) = delete;
    ScopedHitchTrace &operator=( const ScopedHitchTrace & ) = delete;

private:
#if !defined( OTDU_SWITCH )
    const char *pTag;
    uint64_t minUs;
    uint64_t startUs;
#endif
};
