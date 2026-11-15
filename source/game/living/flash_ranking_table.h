#pragma once

#include "flash/entities/flash_list.h"
#include "online/gs_online.h"
#include "online/ranking_request.h"

class Entity;
class FlashRankingTable;
class MngFlash;
class MngRankings;

// Shared base of MngRankings, CLeaderboardsManager and MngClub
class RankingsFilter {
public:
    static constexpr int32_t kNumPages = 3;

public:
    bool bLevel;                                // +0x8
    bool bCountry;                              // +0x9
    bool bFriends;                              // +0xa
    RankingSoloResult soloPages[kNumPages];     // +0x3d0
    RankingGlobalResult globalPages[kNumPages]; // +0x1258

public:
    RankingsFilter();
    virtual ~RankingsFilter() = default;

    virtual FlashPlayer *getPlayer() const = 0;

    void resetFilters();
};

class RankingPagination : public RankingListener {
public:
    static constexpr int32_t kNumPages = RankingsFilter::kNumPages;

public:
    RankingSoloResult *pSoloPages[kNumPages];     // +0x08
    RankingGlobalResult *pGlobalPages[kNumPages]; // +0x08
    uint32_t firstPageIndex;                      // +0x14
    uint32_t numPages;                            // +0x18
    uint32_t firstRank;                           // +0x1c
    uint32_t lastRank;                            // +0x20
    int32_t rowCount;                             // +0x24
    uint8_t type;                                 // +0x28
    uint64_t spotHashcode;                        // +0x30
    uint32_t pageBeingRead;                       // +0x38
    bool bSolo;                                   // +0x3c
    edNetRanking::Filters filters;                // +0x40
    FlashRankingTable *pTable;                    // +0x4c

public:
    explicit RankingPagination( FlashRankingTable *pOwnerTable );

    void onRankingResult( RankingRequest &request ) override;

    void reset();
    void selectPage( const uint32_t rank );
    void setFilters( const bool bLevel,
                     const bool bCountry,
                     const int32_t country,
                     const int32_t level );
    const edNetRanking::Row *findRowByRank( const int32_t rank ) const;
    const edNetRanking::Row *findRowByUserID( const uint32_t userID ) const;
    const edNetRanking::Row *getRow( const uint32_t pageSlot,
                                     const uint32_t rowIndex ) const;

private:
    RankingRequest *getPage( const uint32_t pageSlot ) const;
    const std::vector<edNetRanking::Row> *
    getPageRows( const uint32_t pageSlot ) const;
};

// Generic leaderboard table (base of every MngRankings table)
class FlashRankingTable : public FlashList {
    friend class RankingPagination;

public:
    static constexpr int32_t kOnlinePageLength = 30;
    static constexpr int32_t kForcedListLength = 14;
    static constexpr int32_t kUnboundedListLength = 1000000;

public:
    inline bool isRegistered() const { return bRegistered; }
    inline const char *getID() const { return pID; }
    inline uint32_t getIDMagic() const {
        return ( uint32_t( uint8_t( pID[0] ) ) << 24 ) |
               ( uint32_t( uint8_t( pID[1] ) ) << 16 ) |
               ( uint32_t( uint8_t( pID[2] ) ) << 8 ) |
               uint32_t( uint8_t( pID[3] ) );
    }
    inline int32_t getCategory() const { return category; }
    inline int32_t getSelectedAbsoluteLine() const {
        return firstLine + selectedLineIndex;
    }
    inline void setCategory( const int32_t tableCategory ) {
        category = tableCategory;
    }
    inline void setOwner( MngRankings *pRankings ) { pOwner = pRankings; }
    inline void setSpotHashcode( const uint64_t spot ) {
        pagination.spotHashcode = spot;
    }
    inline void setNumSubPages( const int32_t count ) { numSubPages = count; }
    inline void setLabel( const char *pLabel ) {
        strncpy( label, pLabel, sizeof( label ) - 1 );
        label[sizeof( label ) - 1] = '\0';
    }
    inline void setID( const char *pTableID ) {
        strncpy( pID, pTableID, sizeof( pID ) - 1 );
        pID[sizeof( pID ) - 1] = '\0';
    }

public:
    FlashRankingTable();
    virtual ~FlashRankingTable() = default;

    void bind( MngRankings *pRankings,
               RankingsFilter *pRankingsFilter,
               FlashPlayer *pPlayer,
               const char *pPath,
               const char *pTableID,
               const int32_t tableCategory );
    void bindResults( RankingsFilter *pRankingsFilter,
                      FlashPlayer *pPlayer,
                      const char *pPath );
    void setupChallenge( RankingsFilter *pRankingsFilter, const uint8_t type );
    void setupGlobal( RankingsFilter *pRankingsFilter, const uint8_t type );
    void registerWidget( MngFlash *pMngFlash );
    void unregisterWidget( MngFlash *pMngFlash );

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void scroll( int32_t delta ) override;
    void selectedLineChanged() override;

    virtual void onFilterChanged( const bool bLevel,
                                  const bool bCountry,
                                  const bool bFriends ) = 0;
    virtual void refresh();
    virtual void requestAroundPlayer();
    virtual void nextSubPage();
    virtual void previousSubPage();

    void onPageRead();

protected:
    MngRankings *pOwner;          // +0xa0
    RankingsFilter *pFilter;      // +0x9c
    FlashPlayer *pFilterPlayer;   // +0xa4
    bool bResultsDisplayed;       // +0xa8
    int32_t category;             // +0xac
    bool bOnline;                 // +0xb0
    int32_t firstLineRank;        // +0xb4
    uint32_t aroundRank;          // +0xb8
    bool bAroundPending;          // +0xbc
    mutable int32_t onlineLength; // +0xc0
    bool bRegistered;
    char pID[5];
    int32_t subPageIndex;         // +0x14c
    int32_t numSubPages;          // +0x150
    char label[0x44];             // +0x154
    RankingPagination pagination; // +0x198

protected:
    void requestPageIfNeeded();
    void setResultsDisplayed( const bool bDisplayed );
    void buildFilters();
    bool sendPageByRank( const uint32_t startRank );
    void refetchFiltered( const bool bFriends );
    void setLineCountry( const int32_t lineIndex, const int32_t country );
    bool beginOnlineLine( const int32_t absoluteIndex,
                          const int32_t lineIndex );
    const edNetRanking::Row *findLineRow( const int32_t absoluteIndex,
                                          const uint32_t rowsPerPage ) const;
    void drawMissingRow( const int32_t lineIndex );
};

// Player best times / speeds of the solo challenges (local_ranks)
class FlashRankingTableLocal : public FlashRankingTable {
public:
    FlashRankingTableLocal();

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void scroll( int32_t delta ) override;
    void selectedLineChanged() override;

    void onFilterChanged( const bool, const bool, const bool ) override {
        // FUN_007793a0
    }

private:
    int32_t savedFirstLine;

private:
    void swapOnlineTables( const bool bShowOnlineTables );
};

// Extra challenges (missions) the player completed (missions)
class FlashRankingTableMissions : public FlashRankingTable {
public:
    static constexpr int32_t kMaxMissions = 200;

public:
    inline Entity *getSelectedMission() const { return pSelectedMission; }

public:
    FlashRankingTableMissions();

    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void scroll( int32_t delta ) override;
    void selectedLineChanged() override;

    void onFilterChanged( const bool, const bool, const bool ) override {
        // FUN_00779360
    }

private:
    int32_t numMissions;
    int32_t missionIndexes[kMaxMissions];
    Entity *pSelectedMission;

private:
    Entity *findGoldMission( const int32_t index ) const;
};

// Online solo challenge leaderboard
class FlashRankingTableChallenge : public FlashRankingTable {
public:
    explicit FlashRankingTableChallenge(
        const GSOnline::eChallengeLeaderboard kind );

    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;

    void onFilterChanged( const bool, const bool, const bool ) override {
        // FUN_00779390 / FUN_00779380 / FUN_00779370
    }

private:
    GSOnline::eChallengeLeaderboard leaderboard;
    char challengeName[0x80]; // +0xca
};

// Online global leaderboard
class FlashRankingTableGlobal : public FlashRankingTable {
public:
    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void onFilterChanged( const bool bLevel,
                          const bool bCountry,
                          const bool bFriends ) override;
};

// Online living room multi challenge
class FlashRankingTableElo : public FlashRankingTable {
public:
    explicit FlashRankingTableElo( const GSOnline::eChallengeLeaderboard kind );

    void open() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void onFilterChanged( const bool bLevel,
                          const bool bCountry,
                          const bool bFriends ) override;

private:
    GSOnline::eChallengeLeaderboard leaderboard;
};

// Club leaderboard tables (club_mbrs, club_inter); empty while offline
class FlashRankingTableOnline : public FlashRankingTable {
public:
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void onFilterChanged( const bool bLevel,
                          const bool bCountry,
                          const bool bFriends ) override;
};
