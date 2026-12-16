#pragma once

#ifdef OTDU_SWITCH

#include <cstdint>
#include <string>
#include <vector>

// OTDU_ADDITION: background reader for bank files that the streaming path
// will load soon (sector banks ahead of a sector shift, spot banks of newly
// installed sectors). Reading them into RAM ahead of time keeps the SD card
// read off the main thread when the bank is actually requested.
class SectorBankPrefetcher {
public:
    // Path groups: each requestGroup() replaces the paths of its group.
    enum eGroup : int32_t {
        PG_SectorBanks = 0,
        PG_SpotBanks = 1,
        PG_AreaBanks = 2,
    };

    static SectorBankPrefetcher &get();

    // Replace the set of paths of a group that will be needed next. Entries
    // still in the new set are kept; new paths are read in the background.
    void requestGroup( int32_t group, const std::vector<std::string> &paths );

    // Main thread: take ownership of the prefetched data for a bank path.
    // The returned buffer (allocated with TestDrive::Alloc) is released with
    // TestDrive::Free. Returns nullptr when the path is not prefetched.
    void *take( const char *pBankPath, uint32_t *pOutSize );

    // Stop the worker thread and release all buffers.
    void shutdown();

private:
    SectorBankPrefetcher();
    ~SectorBankPrefetcher();
};

#endif
