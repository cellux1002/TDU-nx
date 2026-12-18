#include "shared.h"

#ifdef OTDU_SWITCH

#include "sector_bank_prefetch.h"

#include "filesystem/file_handle.h"
#include "system/system_shared.h"
#include "switch/thread_affinity.h"

#include <condition_variable>
#include <fstream>
#include <mutex>
#include <thread>

namespace {
    std::mutex gPrefetchMutex;
    std::condition_variable gPrefetchCv;
    std::thread gPrefetchThread;

    struct PrefetchSlot {
        int32_t Group = 0;
        std::string Path;
        void *pData = nullptr;
        uint32_t Size = 0;
        bool bDone = false;
        bool bReading = false;
        int32_t ReadingGroup = 0;
    };

    struct PrefetchState {
        std::vector<PrefetchSlot> slots;
        bool bStarted = false;
        bool bStop = false;
        int32_t lastRequestedGroup = 0;
    };


    PrefetchState gState;
} // namespace

static void *ReadBankFile( const std::string &bankPath, uint32_t *pOutSize ) {
    FileIterator it;
    if ( !it.findFirstMatch( bankPath.c_str() ) ) {
        return nullptr;
    }

    const uint32_t fileSize = it.getSize();
#ifdef OTDU_UNIX
    const std::string hostPath = it.ItInfos.Filename;
#else
    const std::string hostPath = it.SearchDirectory + "/" + it.SearchPattern;
#endif
    it.closeHandle();

    if ( fileSize == 0 ) {
        return nullptr;
    }

    void *pBuffer = TestDrive::Alloc( fileSize + 0x1a1 );
    if ( pBuffer == nullptr ) {
        return nullptr;
    }

    std::ifstream file( hostPath, std::ios::in | std::ios::binary );
    if ( !file ) {
        TestDrive::Free( pBuffer );
        return nullptr;
    }
    file.read( static_cast<char *>( pBuffer ), fileSize );
    if ( static_cast<uint32_t>( file.gcount() ) != fileSize ) {
        TestDrive::Free( pBuffer );
        return nullptr;
    }

    *pOutSize = fileSize;
    return pBuffer;
}

static void PrefetchWorkerMain() {
    for ( ;; ) {
        std::string path;
        {
            std::unique_lock<std::mutex> lock( gPrefetchMutex );
            gPrefetchCv.wait( lock, [] {
                if ( gState.bStop ) {
                    return true;
                }
                for ( const PrefetchSlot &slot : gState.slots ) {
                    if ( !slot.bDone && !slot.bReading ) {
                        return true;
                    }
                }
                return false;
            } );
            if ( gState.bStop ) {
                return;
            }
            for ( PrefetchSlot &slot : gState.slots ) {
                if ( !slot.bDone && !slot.bReading ) {
                    slot.bReading = true;
                    slot.ReadingGroup = slot.Group;
                    path = slot.Path;
                    break;
                }
            }
        }

        uint32_t size = 0;
        void *pData = ReadBankFile( path, &size );

        {
            std::lock_guard<std::mutex> lock( gPrefetchMutex );
            bool bOwned = false;
            bool bSlotMatched = false;
            int32_t readingGroup = gState.lastRequestedGroup;
            for ( size_t i = 0; i < gState.slots.size(); i++ ) {
                PrefetchSlot &slot = gState.slots[i];
                if ( slot.Path != path || !slot.bReading ) {
                    continue;
                }
                bSlotMatched = true;
                readingGroup = slot.ReadingGroup;
                slot.bReading = false;
                if ( !slot.bDone && slot.pData == nullptr ) {
                    slot.pData = pData;
                    slot.Size = size;
                    // Mark as resolved even on failure: a failed read must not
                    // be retried in a loop (e.g. a missing bank file).
                    slot.bDone = true;
                    bOwned = ( pData != nullptr );
                }
                break;
            }
            if ( pData != nullptr && !bOwned ) {
                // The requested set was replaced while the read was in flight.
                // Files are static, so keep the data instead of freeing and
                // re-reading it later (the prefetch cache).
                static constexpr int32_t kCacheCapPerGroup = 12;
                bool bStore = true;
                for ( const PrefetchSlot &slot : gState.slots ) {
                    if ( slot.Path == path ) {
                        bStore = false;
                        break;
                    }
                }
                if ( bStore ) {
                    int32_t groupSlots = 0;
                    for ( const PrefetchSlot &slot : gState.slots ) {
                        if ( slot.Group == readingGroup ) {
                            groupSlots++;
                        }
                    }
                    bStore = groupSlots < kCacheCapPerGroup;
                }
                if ( bStore ) {
                    PrefetchSlot cached;
                    cached.Group = readingGroup;
                    cached.Path = path;
                    cached.pData = pData;
                    cached.Size = size;
                    cached.bDone = true;
                    gState.slots.push_back( std::move( cached ) );
                    bOwned = true;
                }
            }
            if ( !bOwned && pData != nullptr ) {
                // The slot was dropped while reading; release the buffer.
                TestDrive::Free( pData );
            }
        }
    }
}

SectorBankPrefetcher &SectorBankPrefetcher::get() {
    static SectorBankPrefetcher instance;
    return instance;
}

SectorBankPrefetcher::SectorBankPrefetcher() {}

SectorBankPrefetcher::~SectorBankPrefetcher() { shutdown(); }

void SectorBankPrefetcher::requestGroup(
    int32_t group, const std::vector<std::string> &bankPaths ) {
    std::lock_guard<std::mutex> lock( gPrefetchMutex );

    // Fast path: the requested group already holds exactly this set (called
    // every frame while the player stays in the current sector).
    bool bSameSet = true;
    {
        size_t groupCount = 0;
        for ( const PrefetchSlot &slot : gState.slots ) {
            if ( slot.Group != group ) {
                continue;
            }
            if ( groupCount >= bankPaths.size() ||
                 slot.Path != bankPaths[groupCount] ) {
                bSameSet = false;
                break;
            }
            groupCount++;
        }
        if ( groupCount != bankPaths.size() ) {
            bSameSet = false;
        }
    }
    if ( bSameSet ) {
        return;
    }

    if ( !gState.bStarted ) {
        gState.bStarted = true;
        SwitchSetNewThreadAffinity( 0 );
        gPrefetchThread = std::thread( PrefetchWorkerMain );
        SwitchSetNewThreadAffinity( -1 );
    }
    gState.lastRequestedGroup = group;

    std::vector<PrefetchSlot> newSlots;
    newSlots.reserve( gState.slots.size() + bankPaths.size() );

    // Keep the slots of the other groups unchanged.
    for ( PrefetchSlot &slot : gState.slots ) {
        if ( slot.Group != group ) {
            newSlots.push_back( std::move( slot ) );
            // std::move of the struct copies the raw data pointer: clear it so
            // the release loop below does not free a moved buffer.
            slot.pData = nullptr;
        }
    }

    for ( const std::string &path : bankPaths ) {
        bool bDuplicate = false;
        for ( const PrefetchSlot &slot : newSlots ) {
            if ( slot.Group == group && slot.Path == path ) {
                bDuplicate = true;
                break;
            }
        }
        if ( bDuplicate ) {
            continue;
        }

        PrefetchSlot newSlot;
        newSlot.Group = group;
        newSlot.Path = path;
        for ( PrefetchSlot &oldSlot : gState.slots ) {
            if ( oldSlot.Group == group && oldSlot.Path == path &&
                 oldSlot.pData != nullptr ) {
                newSlot.pData = oldSlot.pData;
                newSlot.Size = oldSlot.Size;
                newSlot.bDone = oldSlot.bDone;
                oldSlot.pData = nullptr; // ownership moved
                break;
            }
        }
        newSlots.push_back( std::move( newSlot ) );
    }

    // Keep already-completed entries of this group that are no longer in the
    // requested set (a small cache): the request set follows the travel
    // direction and can change right before the data is actually consumed.
    // Capped per group; oldest entries are dropped first.
    {
        static constexpr int32_t kCacheCapPerGroup = 12;
        int32_t groupSlots = 0;
        for ( const PrefetchSlot &slot : newSlots ) {
            if ( slot.Group == group ) {
                groupSlots++;
            }
        }
        for ( PrefetchSlot &oldSlot : gState.slots ) {
            if ( oldSlot.Group != group || oldSlot.pData == nullptr ) {
                continue;
            }
            if ( groupSlots >= kCacheCapPerGroup ) {
                break;
            }
            bool bAlreadyKept = false;
            for ( const PrefetchSlot &slot : newSlots ) {
                if ( slot.Group == group && slot.Path == oldSlot.Path ) {
                    bAlreadyKept = true;
                    break;
                }
            }
            if ( bAlreadyKept ) {
                continue;
            }
            PrefetchSlot keptSlot;
            keptSlot.Group = group;
            keptSlot.Path = oldSlot.Path;
            keptSlot.pData = oldSlot.pData;
            keptSlot.Size = oldSlot.Size;
            keptSlot.bDone = true;
            oldSlot.pData = nullptr; // ownership moved
            newSlots.push_back( std::move( keptSlot ) );
            groupSlots++;
        }
    }

    // Release buffers that are no longer referenced.
    for ( PrefetchSlot &oldSlot : gState.slots ) {
        if ( oldSlot.pData != nullptr ) {
            TestDrive::Free( oldSlot.pData );
            oldSlot.pData = nullptr;
        }
    }

    gState.slots = std::move( newSlots );
    gPrefetchCv.notify_all();
}

void *SectorBankPrefetcher::take( const char *pBankPath, uint32_t *pOutSize ) {
    if ( pBankPath == nullptr || pOutSize == nullptr ) {
        return nullptr;
    }

    std::lock_guard<std::mutex> lock( gPrefetchMutex );
    for ( size_t i = 0; i < gState.slots.size(); i++ ) {
        PrefetchSlot &slot = gState.slots[i];
        if ( slot.Path == pBankPath && slot.bDone && slot.pData != nullptr ) {
            void *pData = slot.pData;
            *pOutSize = slot.Size;
            gState.slots.erase( gState.slots.begin() + i );
            return pData;
        }
    }
    return nullptr;
}

void SectorBankPrefetcher::shutdown() {
    {
        std::lock_guard<std::mutex> lock( gPrefetchMutex );
        if ( !gState.bStarted ) {
            return;
        }
        gState.bStop = true;
        gPrefetchCv.notify_all();
    }
    if ( gPrefetchThread.joinable() ) {
        gPrefetchThread.join();
    }
    std::lock_guard<std::mutex> lock( gPrefetchMutex );
    for ( PrefetchSlot &slot : gState.slots ) {
        if ( slot.pData != nullptr ) {
            TestDrive::Free( slot.pData );
        }
    }
    gState.slots.clear();
    gState.bStarted = false;
    gState.bStop = false;
}

#endif // OTDU_SWITCH
