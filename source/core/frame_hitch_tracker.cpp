#include "shared.h"
#include "core/frame_hitch_tracker.h"

#include "core/arg_parser.h"
#include "core/mutex.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#if OTDU_WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#include <time.h>
#endif

FrameHitchStats gFrameHitchStats;
thread_local bool gbHitchMainThread = false;

// OTDU_ADDITION: per-frame trace marks (see HitchTrace in the header).
namespace {
    constexpr uint32_t kMaxFrameTraceMarks = 256;

    struct FrameTraceMark {
        uint64_t AtUs;
        const char *pTag;
        uint32_t Arg;
    };

    FrameTraceMark gFrameTraceMarks[kMaxFrameTraceMarks];
    std::atomic<uint32_t> gFrameTraceCount{ 0 };
    std::atomic<uint32_t> gFrameTraceTotal{ 0 };
    uint64_t gFrameTraceStartUs = 0;

    inline uint64_t HitchTraceNowUs() {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now().time_since_epoch() )
                .count() );
    }
} // namespace

void HitchTraceBeginFrame() {
#if defined( OTDU_SWITCH )
    return;
#endif
    // Called from the main thread only (frame end / main loop start): mark
    // this thread as the frame owner so worker threads (physics, async I/O)
    // don't pollute the per-frame trace ring with their own marks.
    gbHitchMainThread = true;
    gFrameTraceStartUs = HitchTraceNowUs();
    gFrameTraceCount.store( 0, std::memory_order_relaxed );
    gFrameTraceTotal.store( 0, std::memory_order_relaxed );
}

void HitchTrace( const char *pTag, uint32_t arg ) {
#if defined( OTDU_SWITCH )
    return;
#else
    if ( pTag == nullptr || gFrameTraceStartUs == 0 ) {
        return;
    }
    // The trace ring marks belong to the frame-driving (main) thread. Worker
    // threads (the dedicated physics thread ticks every ~10 ms) would
    // otherwise fill the 256-slot ring and push out the main-thread marks.
    if ( !gbHitchMainThread ) {
        return;
    }
    const uint64_t atUs = HitchTraceNowUs() - gFrameTraceStartUs;
    gFrameTraceTotal.fetch_add( 1, std::memory_order_relaxed );
    const uint32_t index =
        gFrameTraceCount.fetch_add( 1, std::memory_order_relaxed );
    if ( index < kMaxFrameTraceMarks ) {
        gFrameTraceMarks[index].AtUs = atUs;
        gFrameTraceMarks[index].pTag = pTag;
        gFrameTraceMarks[index].Arg = arg;
    }
#endif
}

static std::mutex gSlowestAudioEntryMutex;
static HitchAudioEntry gSlowestAudioEntry;

void RecordHitchAudioEntry( const HitchAudioEntry &entry ) {
    std::unique_lock<std::mutex> lock( gSlowestAudioEntryMutex,
                                       std::try_to_lock );
    if ( lock.owns_lock() && entry.ElapsedUs > gSlowestAudioEntry.ElapsedUs ) {
        gSlowestAudioEntry = entry;
    }
}

static HitchAudioEntry TakeSlowestAudioEntry() {
    std::lock_guard<std::mutex> lock( gSlowestAudioEntryMutex );
    const HitchAudioEntry entry = gSlowestAudioEntry;
    gSlowestAudioEntry = HitchAudioEntry();
    return entry;
}

struct HitchAudioNodeTime {
    char Name[32];
    uint64_t Ticks;
    uint32_t Calls;
};

static constexpr size_t kMaxHitchAudioNodes = 48;
static constexpr size_t kNumLoggedHitchAudioNodes = 5;

// Audio thread only
static HitchAudioNodeTime gLocalAudioNodes[kMaxHitchAudioNodes];
static size_t gNumLocalAudioNodes = 0;
static uint64_t gLocalAudioMixWallTicks = 0ull;
static uint64_t gLocalAudioMixCPUTicks = 0ull;

// Guarded by gHitchAudioNodesMutex
static std::mutex gHitchAudioNodesMutex;
static HitchAudioNodeTime gHitchAudioNodes[kMaxHitchAudioNodes];
static size_t gNumHitchAudioNodes = 0;
static uint64_t gHitchAudioMixWallTicks = 0ull;
static uint64_t gHitchAudioMixCPUTicks = 0ull;

static void MergeHitchAudioNode( HitchAudioNodeTime *pNodes,
                                 size_t &numNodes,
                                 const char *pName,
                                 const uint64_t ticks,
                                 const uint32_t calls ) {
    for ( size_t i = 0; i < numNodes; i++ ) {
        if ( pNodes[i].Name[0] == pName[0] &&
             strncmp( pNodes[i].Name, pName, sizeof( pNodes[i].Name ) - 1 ) ==
                 0 ) {
            pNodes[i].Ticks += ticks;
            pNodes[i].Calls += calls;
            return;
        }
    }

    // Full: the remainder goes to the last slot, whatever its name
    if ( numNodes == kMaxHitchAudioNodes ) {
        pNodes[numNodes - 1].Ticks += ticks;
        pNodes[numNodes - 1].Calls += calls;
        return;
    }

    HitchAudioNodeTime &node = pNodes[numNodes++];
    snprintf( node.Name, sizeof( node.Name ), "%s", pName );
    node.Ticks = ticks;
    node.Calls = calls;
}

uint64_t GetHitchThreadCPUTicks() {
#if defined( OTDU_SWITCH )
    return 0ull;
#elif OTDU_WIN32
    ULONG64 cycles = 0ull;
    QueryThreadCycleTime( GetCurrentThread(), &cycles );
    return static_cast<uint64_t>( cycles );
#else
    timespec time = {};
    if ( clock_gettime( CLOCK_THREAD_CPUTIME_ID, &time ) != 0 ) {
        return 0ull;
    }
    return static_cast<uint64_t>( time.tv_sec ) * 1000000000ull +
           static_cast<uint64_t>( time.tv_nsec );
#endif
}

void AccumulateHitchAudioNode( const char *pName, const uint64_t ticks ) {
    MergeHitchAudioNode( gLocalAudioNodes, gNumLocalAudioNodes,
                         ( pName != nullptr && pName[0] != '\0' ) ? pName
                                                                  : "<unnamed>",
                         ticks, 1u );
}

void PublishHitchAudioMix( const uint64_t wallTicks, const uint64_t cpuTicks ) {
    gLocalAudioMixWallTicks += wallTicks;
    gLocalAudioMixCPUTicks += cpuTicks;

    std::unique_lock<std::mutex> lock( gHitchAudioNodesMutex,
                                       std::try_to_lock );
    if ( !lock.owns_lock() ) {
        return;
    }

    for ( size_t i = 0; i < gNumLocalAudioNodes; i++ ) {
        MergeHitchAudioNode(
            gHitchAudioNodes, gNumHitchAudioNodes, gLocalAudioNodes[i].Name,
            gLocalAudioNodes[i].Ticks, gLocalAudioNodes[i].Calls );
    }
    gHitchAudioMixWallTicks += gLocalAudioMixWallTicks;
    gHitchAudioMixCPUTicks += gLocalAudioMixCPUTicks;

    gNumLocalAudioNodes = 0;
    gLocalAudioMixWallTicks = 0ull;
    gLocalAudioMixCPUTicks = 0ull;
}

// GetHitchTicks per millisecond
static double GetHitchTicksPerMs() {
#if OTDU_WIN32
    static const uint64_t startTicks = GetHitchTicks();
    static const auto startTime = std::chrono::steady_clock::now();

    const uint64_t ticks = GetHitchTicks() - startTicks;
    const double elapsedMs = std::chrono::duration<double, std::milli>(
                                 std::chrono::steady_clock::now() - startTime )
                                 .count();
    return ( elapsedMs > 100.0 ) ? static_cast<double>( ticks ) / elapsedMs
                                 : 0.0;
#else
    return 1000000.0;
#endif
}

// Slowest audio nodes, audio thread CPU share of the mix time
static void
TakeHitchAudioNodes( char *pText, const size_t textSize, double *pCPUPercent ) {
    HitchAudioNodeTime nodes[kMaxHitchAudioNodes];
    size_t numNodes = 0;
    uint64_t wallTicks = 0ull;
    uint64_t cpuTicks = 0ull;
    {
        std::lock_guard<std::mutex> lock( gHitchAudioNodesMutex );
        numNodes = gNumHitchAudioNodes;
        std::copy( gHitchAudioNodes, gHitchAudioNodes + numNodes, nodes );
        wallTicks = gHitchAudioMixWallTicks;
        cpuTicks = gHitchAudioMixCPUTicks;
        gNumHitchAudioNodes = 0;
        gHitchAudioMixWallTicks = 0ull;
        gHitchAudioMixCPUTicks = 0ull;
    }

    if ( pCPUPercent != nullptr ) {
        *pCPUPercent = ( wallTicks > 0ull )
                           ? 100.0 * static_cast<double>( cpuTicks ) /
                                 static_cast<double>( wallTicks )
                           : 0.0;
    }
    if ( pText == nullptr || textSize == 0 ) {
        return;
    }
    pText[0] = '\0';

    const size_t numLogged = std::min( numNodes, kNumLoggedHitchAudioNodes );
    std::partial_sort(
        nodes, nodes + numLogged, nodes + numNodes,
        []( const HitchAudioNodeTime &a, const HitchAudioNodeTime &b ) {
            return a.Ticks > b.Ticks;
        } );

    const double ticksPerMs = GetHitchTicksPerMs();
    size_t textLength = 0;
    for ( size_t i = 0; i < numLogged && textLength < textSize; i++ ) {
        const double ms =
            ( ticksPerMs > 0.0 )
                ? static_cast<double>( nodes[i].Ticks ) / ticksPerMs
                : 0.0;
        const int written = snprintf( pText + textLength, textSize - textLength,
                                      "%s%s %.1f (%u)", ( i == 0 ) ? "" : ", ",
                                      nodes[i].Name, ms, nodes[i].Calls );
        if ( written < 0 ) {
            break;
        }
        textLength += static_cast<size_t>( written );
    }
}

static int32_t gHitchThresholdMs = 50;
static CmdLineArg CmdLineArgHitchThreshold( "hitch_ms", []( const char *pArg ) {
    gHitchThresholdMs = atoi( pArg );
} );

static int32_t gFrameStatsIntervalS = 0;
static CmdLineArg CmdLineArgFrameStats( "frame_stats_s",
                                        []( const char *pArg ) {
                                            gFrameStatsIntervalS = atoi( pArg );
                                        } );

static constexpr std::chrono::milliseconds kHitchLogInterval( 1000 );
static constexpr size_t kMaxHitchSections = 512;
static constexpr size_t kNumLoggedHitchSections = 6;

struct HitchSection {
    const char *pCategory;
    const char *pName;
    uint64_t ElapsedUs;
};

static HitchSection gHitchSections[kMaxHitchSections];
static size_t gNumHitchSections = 0;
static uint64_t gNumDroppedHitchSections = 0ull;

void RecordHitchSection( const char *pCategory,
                         const char *pName,
                         const uint64_t elapsedUs ) {
#ifdef OTDU_DEVBUILD
    if ( !gbHitchMainThread || gHitchThresholdMs <= 0 ) {
        return;
    }

    for ( size_t i = 0; i < gNumHitchSections; i++ ) {
        HitchSection &section = gHitchSections[i];
        if ( section.pName == pName && section.pCategory == pCategory ) {
            section.ElapsedUs += elapsedUs;
            return;
        }
    }

    if ( gNumHitchSections == kMaxHitchSections ) {
        gNumDroppedHitchSections += elapsedUs;
        return;
    }
    gHitchSections[gNumHitchSections++] = { pCategory, pName, elapsedUs };
#endif
}


// CPU time consumed by the calling thread
static uint64_t GetThreadCPUTimeUs() {
#if defined( OTDU_SWITCH )
    return 0ull;
#elif OTDU_WIN32
    FILETIME creationTime, exitTime, kernelTime, userTime;
    if ( !GetThreadTimes( GetCurrentThread(), &creationTime, &exitTime,
                          &kernelTime, &userTime ) ) {
        return 0ull;
    }
    auto toUs = []( const FILETIME &time ) {
        return ( ( static_cast<uint64_t>( time.dwHighDateTime ) << 32 ) |
                 time.dwLowDateTime ) /
               10ull;
    };
    return toUs( kernelTime ) + toUs( userTime );
#else
    timespec time = {};
    if ( clock_gettime( CLOCK_THREAD_CPUTIME_ID, &time ) != 0 ) {
        return 0ull;
    }
    return static_cast<uint64_t>( time.tv_sec ) * 1000000ull +
           static_cast<uint64_t>( time.tv_nsec ) / 1000ull;
#endif
}

// Windows: every page fault of the process (soft included). Elsewhere: major
// faults only (read from disk).
static uint64_t GetProcessPageFaults( double *pWorkingSetMB ) {
#if defined( OTDU_SWITCH )
    *pWorkingSetMB = 0.0;
    return 0ull;
#elif OTDU_WIN32
    PROCESS_MEMORY_COUNTERS counters = {};
    counters.cb = sizeof( counters );
    if ( !GetProcessMemoryInfo( GetCurrentProcess(), &counters,
                                sizeof( counters ) ) ) {
        *pWorkingSetMB = 0.0;
        return 0ull;
    }
    *pWorkingSetMB =
        static_cast<double>( counters.WorkingSetSize ) / ( 1024.0 * 1024.0 );
    return counters.PageFaultCount;
#else
    rusage usage = {};
    getrusage( RUSAGE_SELF, &usage );
    *pWorkingSetMB = 0.0;
    return static_cast<uint64_t>( usage.ru_majflt );
#endif
}
static constexpr double kSlowFrameMs = 33.4;

static double TakeMs( std::atomic<uint64_t> &counter ) {
    return static_cast<double>(
               counter.exchange( 0ull, std::memory_order_relaxed ) ) /
           1000.0;
}

static uint32_t TakeCount( std::atomic<uint32_t> &counter ) {
    return counter.exchange( 0u, std::memory_order_relaxed );
}

static double TakeMB( std::atomic<uint64_t> &counter ) {
    return static_cast<double>(
               counter.exchange( 0ull, std::memory_order_relaxed ) ) /
           ( 1024.0 * 1024.0 );
}

static void ResetHitchStats() {
#ifdef OTDU_DEVBUILD
    FrameHitchStats &stats = gFrameHitchStats;
    TakeCount( stats.NumPSOBuilds );
    TakeMs( stats.PSOBuildUs );
    TakeCount( stats.NumMemoryAllocations );
    TakeMB( stats.MemoryAllocationBytes );
    TakeMs( stats.MemoryAllocationUs );
    TakeCount( stats.NumMemoryFrees );
    TakeMs( stats.MemoryFreeUs );
    TakeCount( stats.NumBuffersCreated );
    TakeCount( stats.NumUploads );
    TakeMB( stats.UploadBytes );
    TakeMs( stats.SubmitWaitUs );
    TakeMs( stats.QueueSubmitUs );
    TakeMs( stats.AcquireUs );
    TakeMs( stats.PresentUs );
    TakeMs( stats.FenceWaitUs );
    TakeMs( stats.RetireUs );
    TakeMs( stats.PipelineCacheSaveUs );
    // Flush phases: the Hitch report wants the last (hitch) frame only, the
    // periodic phase logger drains these itself every 2 s.

    TakeMs( stats.PhysicsStepLockWaitUs );
    TakeMs( stats.MainPhysicsLockWaitUs );
    TakeMs( stats.InstanciationWaitUs );
    TakeCount( stats.NumInstanciations );
    TakeMs( stats.InstanciationUs );
    TakeMs( stats.InstanciationMaxUs );
    TakeCount( stats.NumBlockingReads );
    TakeMs( stats.BlockingReadUs );
    TakeCount( stats.NumAsyncReads );
    TakeMs( stats.AsyncReadUs );
    TakeMs( stats.AsyncReadMaxUs );
    TakeMs( stats.FileFlushUs );
    TakeCount( stats.NumAudioMixBlocks );
    TakeMs( stats.AudioMixUs );
    TakeMs( stats.AudioMixMaxUs );

    TakeCount( stats.NumAudioEntryMixes );
    TakeCount( stats.NumAudioEntryAdvances );
    TakeCount( stats.NumAudioEntryCapHits );
    TakeSlowestAudioEntry();
    TakeHitchAudioNodes( nullptr, 0, nullptr );
#endif
}

struct FrameStatsWindow {
    std::vector<double> FrameTimesMs;
    uint32_t NumPhysicsSteps = 0u;
    double PhysicsStepMs = 0.0;
    double PhysicsStepMaxMs = 0.0;
    std::chrono::steady_clock::time_point Start;
};

static void LogFrameStats( FrameStatsWindow &window,
                           const std::chrono::steady_clock::time_point now ) {
#ifdef OTDU_DEVBUILD
    std::vector<double> &frameTimes = window.FrameTimesMs;
    const double windowS =
        std::chrono::duration<double>( now - window.Start ).count();
    if ( frameTimes.empty() || windowS <= 0.0 ) {
        return;
    }

    double totalMs = 0.0;
    uint32_t numSlowFrames = 0u;
    for ( const double frameMs : frameTimes ) {
        totalMs += frameMs;
        numSlowFrames += ( frameMs > kSlowFrameMs ) ? 1u : 0u;
    }

    auto percentile = [&]( const double ratio ) {
        const size_t index =
            std::min( frameTimes.size() - 1,
                      static_cast<size_t>(
                          ratio * static_cast<double>( frameTimes.size() ) ) );
        std::nth_element( frameTimes.begin(), frameTimes.begin() + index,
                          frameTimes.end() );
        return frameTimes[index];
    };

    const size_t numFrames = frameTimes.size();
    const double avgMs = totalMs / static_cast<double>( numFrames );
    const double p50Ms = percentile( 0.50 );
    const double p95Ms = percentile( 0.95 );
    const double p99Ms = percentile( 0.99 );
    const double maxMs =
        *std::max_element( frameTimes.begin(), frameTimes.end() );
    const double avgStepMs =
        window.NumPhysicsSteps > 0u
            ? window.PhysicsStepMs /
                  static_cast<double>( window.NumPhysicsSteps )
            : 0.0;

    OTDU_LOG_INFO(
        "Frame stats (%.1f s): %u frames, avg %.1f ms (%.1f fps), "
        "p50 %.1f, p95 %.1f, p99 %.1f, max %.1f ms, %u over %.1f "
        "ms | physics steps %u (%.1f/s), avg %.2f ms, max %.2f ms, "
        "busy %.0f%%\n",
        windowS, static_cast<uint32_t>( numFrames ), avgMs,
        static_cast<double>( numFrames ) / windowS, p50Ms, p95Ms, p99Ms, maxMs,
        numSlowFrames, kSlowFrameMs, window.NumPhysicsSteps,
        static_cast<double>( window.NumPhysicsSteps ) / windowS, avgStepMs,
        window.PhysicsStepMaxMs, window.PhysicsStepMs / ( windowS * 10.0 ) );

    frameTimes.clear();
    window.NumPhysicsSteps = 0u;
    window.PhysicsStepMs = 0.0;
    window.PhysicsStepMaxMs = 0.0;
    window.Start = now;
#endif
}

void FrameHitchTrackerOnFrameEnd() {
#if defined( OTDU_SWITCH )
    return;
#endif
#ifdef OTDU_DEVBUILD
    using Clock = std::chrono::steady_clock;
    static Clock::time_point lastFrameEnd = Clock::now();
    static Clock::time_point lastLogTime;
    static Clock::time_point lastLogTimeStart = Clock::now();
    static uint32_t numSuppressedHitches = 0u;

    static uint64_t lastThreadCPUUs = GetThreadCPUTimeUs();
    static double workingSetMB = 0.0;
    static uint64_t lastPageFaults = GetProcessPageFaults( &workingSetMB );
    static FrameStatsWindow statsWindow = { {}, 0u, 0.0, 0.0, Clock::now() };
    gbHitchMainThread = true;
    gMutexWaitCallback = RecordHitchWait;

    const Clock::time_point now = Clock::now();
    const double frameMs =
        std::chrono::duration<double, std::milli>( now - lastFrameEnd ).count();
    lastFrameEnd = now;

    FrameHitchStats &stats = gFrameHitchStats;
    const uint32_t numPhysicsSteps = TakeCount( stats.NumPhysicsSteps );
    const double physicsStepMs = TakeMs( stats.PhysicsStepUs );
    const double physicsStepMaxMs = TakeMs( stats.PhysicsStepMaxUs );

    if ( gFrameStatsIntervalS > 0 ) {
        statsWindow.FrameTimesMs.push_back( frameMs );
        statsWindow.NumPhysicsSteps += numPhysicsSteps;
        statsWindow.PhysicsStepMs += physicsStepMs;
        statsWindow.PhysicsStepMaxMs =
            std::max( statsWindow.PhysicsStepMaxMs, physicsStepMaxMs );
        if ( now - statsWindow.Start >=
             std::chrono::seconds( gFrameStatsIntervalS ) ) {
            LogFrameStats( statsWindow, now );
        }
    }

    if ( gHitchThresholdMs <= 0 ) {
        ResetHitchStats();
        return;
    }

    const uint64_t threadCPUUs = GetThreadCPUTimeUs();
    const double mainCPUMs =
        static_cast<double>( threadCPUUs - lastThreadCPUUs ) / 1000.0;
    lastThreadCPUUs = threadCPUUs;

    const uint64_t pageFaults = GetProcessPageFaults( &workingSetMB );
    const uint64_t numPageFaults = pageFaults - lastPageFaults;
    lastPageFaults = pageFaults;

    const size_t numSections = gNumHitchSections;
    const uint64_t droppedSectionsUs = gNumDroppedHitchSections;
    gNumHitchSections = 0;
    gNumDroppedHitchSections = 0ull;

    if ( frameMs < gHitchThresholdMs ) {
        ResetHitchStats();
        HitchTraceBeginFrame();
        return;
    }

    if ( now - lastLogTime < kHitchLogInterval ) {
        numSuppressedHitches++;
        ResetHitchStats();
        HitchTraceBeginFrame();
        return;
    }
    lastLogTime = now;

    // The stats counters accumulate over every frame since the last log
    // (all the sub-50 ms frames included), not just this last frame.
    const uint32_t numAccumFrames = numSuppressedHitches + 1u;
    const double accumTotalMs =
        std::chrono::duration<double, std::milli>( now - lastLogTimeStart )
            .count();
    const double accumAvgMs =
        accumTotalMs / static_cast<double>( std::max( numAccumFrames, 1u ) );
    uint64_t sectionsUs = droppedSectionsUs;
    for ( size_t i = 0; i < numSections; i++ ) {
        if ( strcmp( gHitchSections[i].pCategory, "wait" ) != 0 ) {
            sectionsUs += gHitchSections[i].ElapsedUs;
        }
    }
    const size_t numLoggedSections =
        std::min( numSections, kNumLoggedHitchSections );
    std::partial_sort( gHitchSections, gHitchSections + numLoggedSections,
                       gHitchSections + numSections,
                       []( const HitchSection &a, const HitchSection &b ) {
                           return a.ElapsedUs > b.ElapsedUs;
                       } );

    char sectionsText[512] = {};
    size_t textLength = 0;
    for ( size_t i = 0;
          i < numLoggedSections && textLength < sizeof( sectionsText ); i++ ) {
        const HitchSection &section = gHitchSections[i];
        const int written = snprintf(
            sectionsText + textLength, sizeof( sectionsText ) - textLength,
            "%s%s:%s %.1f", ( i == 0 ) ? "" : ", ", section.pCategory,
            section.pName, static_cast<double>( section.ElapsedUs ) / 1000.0 );
        if ( written < 0 ) {
            break;
        }
        textLength += static_cast<size_t>( written );
    }

    const uint32_t numPSOBuilds = TakeCount( stats.NumPSOBuilds );
    const double psoBuildMs = TakeMs( stats.PSOBuildUs );
    const uint32_t numAllocations = TakeCount( stats.NumMemoryAllocations );
    const double allocationMB = TakeMB( stats.MemoryAllocationBytes );
    const double allocationMs = TakeMs( stats.MemoryAllocationUs );
    const uint32_t numFrees = TakeCount( stats.NumMemoryFrees );
    const double freeMs = TakeMs( stats.MemoryFreeUs );
    const uint32_t numBuffers = TakeCount( stats.NumBuffersCreated );
    const uint32_t numUploads = TakeCount( stats.NumUploads );
    const double uploadMB = TakeMB( stats.UploadBytes );
    const double submitWaitMs = TakeMs( stats.SubmitWaitUs );
    const double queueSubmitMs = TakeMs( stats.QueueSubmitUs );
    const double acquireMs = TakeMs( stats.AcquireUs );
    const double presentMs = TakeMs( stats.PresentUs );
    const double fenceWaitMs = TakeMs( stats.FenceWaitUs );
    const double retireMs = TakeMs( stats.RetireUs );
    const double cacheSaveMs = TakeMs( stats.PipelineCacheSaveUs );
    const double stepLockWaitMs = TakeMs( stats.PhysicsStepLockWaitUs );
    const double mainLockWaitMs = TakeMs( stats.MainPhysicsLockWaitUs );
    const double instWaitMs = TakeMs( stats.InstanciationWaitUs );
    const uint32_t numInst = TakeCount( stats.NumInstanciations );
    const double instMs = TakeMs( stats.InstanciationUs );
    const double instMaxMs = TakeMs( stats.InstanciationMaxUs );
    const uint32_t numBlockingReads = TakeCount( stats.NumBlockingReads );
    const double blockingReadMs = TakeMs( stats.BlockingReadUs );
    const uint32_t numAsyncReads = TakeCount( stats.NumAsyncReads );
    const double asyncReadMs = TakeMs( stats.AsyncReadUs );
    const double asyncReadMaxMs = TakeMs( stats.AsyncReadMaxUs );
    const double fileFlushMs = TakeMs( stats.FileFlushUs );
    const uint32_t numAudioMixBlocks = TakeCount( stats.NumAudioMixBlocks );
    const double audioMixMs = TakeMs( stats.AudioMixUs );
    const double audioMixMaxMs = TakeMs( stats.AudioMixMaxUs );

    const double lastFlushBeginMs =
        static_cast<double>(
            stats.FlushBeginUs.exchange( 0ull, std::memory_order_relaxed ) ) /
        1000.0;
    const double lastFlushRecordMs =
        static_cast<double>( stats.FlushRecordUs.exchange(
            0ull, std::memory_order_relaxed ) ) /
        1000.0;
    const double lastFlushEndMs =
        static_cast<double>( stats.FlushEndUs.exchange(
            0ull, std::memory_order_relaxed ) ) /
        1000.0;
    const double lastFlushPresentMs =
        static_cast<double>( stats.FlushPresentUs.exchange(
            0ull, std::memory_order_relaxed ) ) /
        1000.0;
    const double lastFlushPrepareMs =
        static_cast<double>( stats.FlushPrepareUs.exchange(
            0ull, std::memory_order_relaxed ) ) /
        1000.0;
    const uint32_t numAudioEntryMixes = TakeCount( stats.NumAudioEntryMixes );
    const uint32_t numAudioEntryAdvances =
        TakeCount( stats.NumAudioEntryAdvances );
    const uint32_t numAudioEntryCapHits =
        TakeCount( stats.NumAudioEntryCapHits );
    const HitchAudioEntry slowestEntry = TakeSlowestAudioEntry();
    char audioNodesText[320] = {};
    double audioCPUPercent = 0.0;
    TakeHitchAudioNodes( audioNodesText, sizeof( audioNodesText ),
                         &audioCPUPercent );

    OTDU_LOG_INFO(
        "Hitch: frame %.1f ms (+%u suppressed) | main waited on submit %.1f ms "
        "| PSO builds %u (%.1f ms) | memory alloc %u (%.1f MB, %.1f ms) free "
        "%u (%.1f ms) | buffers created %u | uploads %u (%.1f MB) | submit "
        "thread: queue submit %.1f, acquire %.1f, present %.1f, fence wait "
        "%.1f, retire %.1f ms | pipeline cache save %.1f ms | physics steps "
        "%u (%.1f ms, max %.1f ms, lock wait %.1f ms) | main waited on "
        "instanciation %.1f ms, on physics lock %.1f ms | instanciated %u "
        "(%.1f ms, max %.1f ms) | blocking file reads %u (%.1f ms), async %u "
        "(%.1f ms, max %.1f ms), file flush %.1f ms | flush begin %.1f, "
        "record %.1f, end %.1f, present %.1f, prepare %.1f ms | audio mix %u "
        "blocks (%.1f ms, max %.1f ms), entries %u, advances %u, cap hits %u, "
        "slowest entry %.2f ms (%s, ratio %.3f, frames %d/%d, advances %d, "
        "%d Hz x%d, end %d, loop %d-%d x%d, markers %d, state %d), audio "
        "thread on CPU %.0f%% of the mix, slowest nodes: %s | main "
        "thread CPU %.1f "
        "ms, page faults %llu, working set %.0f MB | sections %.1f ms: %s\n",
        frameMs, numSuppressedHitches, submitWaitMs, numPSOBuilds, psoBuildMs,
        numAllocations, allocationMB, allocationMs, numFrees, freeMs,
        numBuffers, numUploads, uploadMB, queueSubmitMs, acquireMs, presentMs,
        fenceWaitMs, retireMs, cacheSaveMs, numPhysicsSteps, physicsStepMs,
        physicsStepMaxMs, stepLockWaitMs, instWaitMs, mainLockWaitMs, numInst,
        instMs, instMaxMs, numBlockingReads, blockingReadMs, numAsyncReads,
        asyncReadMs, asyncReadMaxMs, fileFlushMs, lastFlushBeginMs,
        lastFlushRecordMs, lastFlushEndMs, lastFlushPresentMs,
        lastFlushPrepareMs, numAudioMixBlocks, audioMixMs, audioMixMaxMs,
        numAudioEntryMixes, numAudioEntryAdvances, numAudioEntryCapHits,
        static_cast<double>( slowestEntry.ElapsedUs ) / 1000.0,
        slowestEntry.bSample ? "sample" : "stream", slowestEntry.PlaybackRatio,
        slowestEntry.WrittenFrames, slowestEntry.FrameCount,
        slowestEntry.Advances, slowestEntry.SourceSampleRate,
        slowestEntry.SourceChannelCount, slowestEntry.EndSample,
        slowestEntry.LoopStartSample, slowestEntry.LoopEndSample,
        slowestEntry.LoopCount, slowestEntry.MarkerCount,
        slowestEntry.PlayingState, audioCPUPercent, audioNodesText, mainCPUMs,
        static_cast<unsigned long long>( numPageFaults ), workingSetMB,
        static_cast<double>( sectionsUs ) / 1000.0, sectionsText );
    OTDU_LOG_INFO( "HitchAccum: %u frames since last log, avg %.1f ms/frame\n",
                   numAccumFrames, accumAvgMs );
    lastLogTimeStart = now;

    // OTDU_ADDITION: dump the frame trace marks (time offsets in ms).
    {
        const uint32_t numMarks = std::min(
            gFrameTraceCount.load( std::memory_order_relaxed ),
            kMaxFrameTraceMarks );
        char traceLine[6144];
        int len = 0;
        for ( uint32_t i = 0; i < numMarks && len < int( sizeof( traceLine ) ) - 32;
              i++ ) {
            const FrameTraceMark &mark = gFrameTraceMarks[i];
            len += snprintf( traceLine + len, sizeof( traceLine ) - len,
                             " %.1f:%s(%u)", mark.AtUs / 1000.0, mark.pTag,
                             mark.Arg );
        }
        if ( len == 0 ) {
            snprintf( traceLine, sizeof( traceLine ), " (empty)" );
        } else if ( gFrameTraceTotal.load( std::memory_order_relaxed ) >
                    kMaxFrameTraceMarks ) {
            len += snprintf( traceLine + len, sizeof( traceLine ) - len,
                             " ..." );
        }
        OTDU_LOG_INFO( "HitchTrace:%s\n", traceLine );
    }
    numSuppressedHitches = 0u;
    HitchTraceBeginFrame();
#endif
}
