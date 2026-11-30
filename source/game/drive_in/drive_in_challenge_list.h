#pragma once

#include "flash/entities/flash_list.h"
#include "online/net/ed_net_custom_challenge.h"

class GMDriveIn;

void ResetDriveInListRefreshTime();

// Best score text of the drive-in details and results (time, or speed)
char *FormatDriveInScore( char *pOutText,
                          const size_t size,
                          const uint32_t gameType,
                          const uint32_t score );

struct DriveInChallengeRecord {
    edNetCustomChallenge::ListRecord Record; // Reward already at 90 %
    bool bValid = false;                     // +0x70
};

class DriveInChallengeList : public FlashList {
public:
    static constexpr int32_t kMaxRecords =
        int32_t( edNetCustomChallenge::kMaxListRecords );

public:
    static void InvalidateCache();

public:
    inline void setOwner( GMDriveIn *pNewOwner ) { pOwner = pNewOwner; }
    inline bool isLoading() const { return bLoading; }

public:
    DriveInChallengeList();

    bool onMessage( FlashMessage *pMessage, FlashPlayer *pPlayer ) override;
    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void sort( int32_t column ) override;
    void update( const int32_t listIndex, const int32_t lineIndex ) override;
    void selectedLineChanged() override;

    const DriveInChallengeRecord &getSelectedRecord() const;
    void onCountAnswer();
    void onListAnswer();

private:
    void clearRecords();
    void resetSortOrder();
    void sortRows( const int32_t column );
    void finishLoading();
    void requestCount();

private:
    int32_t sortOrder[kMaxRecords]; // +0x9c
    GMDriveIn *pOwner;              // +0x484
    int32_t numRecords;             // +0x488
    int32_t numPending;             // +0x48c
    int32_t numTotal;               // +0x490
    int32_t numReceived;            // +0x494
    int32_t sortColumn;             // +0x498
    bool bLoading;                  // +0x49c
};

struct DriveInUploadEntry {
    static constexpr uint32_t kNameSize = 0x41;

    char pName[kNameSize] = {};     // +0x00
    char pFileName[kNameSize] = {}; // +0x41
    uint32_t Fee = 0u;              // +0x84
    uint32_t Reward = 0u;           // +0x88
    uint32_t Duration = 0u;         // +0x8c, seconds
    uint32_t GoldScore = 0u;        // +0x90
    uint32_t GameType = 0u;         // +0x94
    uint32_t bTested = 0u;          // +0x98
};

class DriveInUploadList : public FlashList {
public:
    static constexpr int32_t kMaxEntries = 250;

public:
    inline void setOwner( GMDriveIn *pNewOwner ) { pOwner = pNewOwner; }
    inline bool isDirty() const { return bDirty; }

public:
    DriveInUploadList();

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void sort( int32_t column ) override;
    void update( const int32_t listIndex, const int32_t lineIndex ) override;
    void scroll( int32_t direction ) override;
    void selectedLineChanged() override;

    const DriveInUploadEntry *getSelectedEntry() const;
    void refreshFiles();
    void tickSelection();

private:
    bool isOwnChallenge( const DriveInUploadEntry &entry ) const;
    bool compareEntries( const int32_t indexA,
                         const int32_t indexB,
                         const int32_t column ) const;
    void sortRows( const int32_t column );
    void setUploadParams();

private:
    DriveInUploadEntry entries[kMaxEntries]; // +0x9c
    int32_t sortOrder[kMaxEntries];          // +0x98f4
    GMDriveIn *pOwner;                       // +0x9cdc
    int32_t numEntries;                      // +0x9ce0
    int32_t sortColumn;                      // +0x9ce4
    bool bDirty;                             // +0x9ce8
};
