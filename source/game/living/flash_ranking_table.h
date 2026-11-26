#pragma once

#include "flash/entities/flash_list.h"
#include "online/gs_online.h"
#include "online/ranking_request.h"

class DrawList;
class Entity;
class FlashResource;
struct FlashRECT;
class FlashRankingTable;
class MngClub;
class MngFlash;
class MngRankings;

// Country flags drawn on top of list lines / the filter flag
struct CountryFlagWidget {
    static constexpr int32_t kMaxLines = 20;

    FlashPlayer *pPlayer = nullptr;    // +0x290
    char LinePrefix[0x40] = {};        // +0x294 ".../line"
    char LineClip[0x20] = {};          // +0x2d4 "country"
    bool bLines = false;               // +0x2f4
    int32_t MaxLines = 0;              // +0x2f8
    int32_t VisibleLines = 0;          // +0x2fc
    int32_t Countries[kMaxLines] = {}; // +0x300
    FlashList *pList = nullptr;        // +0x350
    char FilterPath[0x40] = {};        // +0x354 ".../filters/flag"
    char FilterClip[0x20] = {};        // +0x394 "flag"
    bool bFilterFlag = false;          // +0x3b4
    uint32_t FilterCountry = 0u;       // +0x3b8
    int32_t DrawCount = 0;             // +0x3bc

    void reset();
    void setupLines( FlashPlayer *pLinesPlayer,
                     const char *pLinePrefix,
                     FlashList *pLinesList );
    void setupFilterFlag( const char *pPath, const uint32_t country );
    void registerCallbacks();
    void setLineCountry( const int32_t lineIndex, const int32_t country );
    void updateVisibleLines();
    void
    draw( const int32_t index, DrawList *pDrawList, FlashResource *pResource );

    static void UnregisterCallbacks();
    static void DrawLinesCallback( FlashRECT *pViewport,
                                   float depth,
                                   DrawList *pDrawList,
                                   void *pUser,
                                   FlashResource *pResource,
                                   const char *pClipName );
    static void DrawFilterFlagCallback( FlashRECT *pViewport,
                                        float depth,
                                        DrawList *pDrawList,
                                        void *pUser,
                                        FlashResource *pResource,
                                        const char *pClipName );
};

// Shared base of MngRankings, CLeaderboardsManager and MngClub
class RankingsFilter {
public:
    static constexpr int32_t kNumPages = 3;

public:
    bool bLevel;                                // +0x8
    bool bCountry;                              // +0x9
    bool bFriends;                              // +0xa
    CountryFlagWidget flagWidget;               // +0xc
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
    virtual bool isClubMembersTable() const { return false; } // FUN_00630320
    virtual bool isInterClubTable() const { return false; }   // FUN_00630320
    virtual void onPageRead();
    virtual void nextSubPage();
    virtual void previousSubPage();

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
    void setupFlagWidget( const bool bFilterFlag );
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

// Inter-club ranking page
struct ClubTeamPage {
    enum eState : int32_t { PS_Free = 0, PS_Pending = 1, PS_Ready = 2 };

    eState State = PS_Free;     // +0x000
    ClubTeamListResult Result;  // +0x004
    uint32_t FirstRank = 0u;    // +0x338
    uint32_t LastRank = 0u;     // +0x33c
    uint32_t NumRows = 0u;      // +0x340
    uint64_t LastUsedMs = 0ull; // +0x348
    bool bAround = false;       // +0x350

    void clear();
    bool poll();
};

struct ClubTeamPageCache {
    static constexpr int32_t kNumPages = 3;
    static constexpr uint32_t kRowsPerPage = edNetTeam::kMaxStatsTeamRows;

    ClubTeamPage Pages[kNumPages];
    int32_t TotalCount = -1; // +0xa08, -1 = unknown

    void reset();
    void setListener( RankingListener *pListener );
    void requestRank( uint32_t rank, const edNetTeam::StatsTeamFilter &filter );
    void requestAroundTeam( const uint32_t teamID,
                            const edNetTeam::StatsTeamFilter &filter );
    bool poll();
    bool isPending() const;
    bool fetchRow( const uint32_t rank,
                   edNetTeam::StatsTeamRow &outRow,
                   const edNetTeam::StatsTeamFilter &filter );
    uint32_t getMaxLastRank() const;
    int32_t findTeamRank( const uint32_t teamID ) const;
};

// Club leaderboard tables
class FlashRankingTableOnline : public FlashRankingTable {
public:
    inline void setMngClub( MngClub *pClub ) { pMngClub = pClub; }

public:
    FlashRankingTableOnline();
    ~FlashRankingTableOnline() override;

    bool isClubMembersTable() const override;
    bool isInterClubTable() const override;
    int32_t getListLength() const override;
    void open() override;
    void close() override;
    void update( const int32_t absoluteIndex,
                 const int32_t lineIndex ) override;
    void scroll( int32_t delta ) override;
    void selectedLineChanged() override;
    void onFilterChanged( const bool bLevel,
                          const bool bCountry,
                          const bool bFriends ) override;
    void refresh() override;
    void requestAroundPlayer() override;
    void onPageRead() override;

private:
    class ClubStatsListener : public RankingListener {
    public:
        explicit ClubStatsListener( FlashRankingTableOnline *pOwnerTable )
            : pTable( pOwnerTable ) {}
        void onRankingResult( RankingRequest &request ) override;

    private:
        FlashRankingTableOnline *pTable;
    };

private:
    ClubStatsListener listener;             // +0x1e8
    ClubTeamPageCache pages;                // +0x1f0
    edNetTeam::StatsTeamRow currentRow;     // +0xc00
    edNetTeam::StatsTeamFilter statsFilter; // +0xc28
    MngClub *pMngClub;                      // +0xc38

private:
    void setStatsListener( RankingListener *pListener );
    void requestCurrentPage();
};
