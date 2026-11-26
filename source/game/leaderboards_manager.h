#pragma once

#include <array>
#include <cstdint>

#include "game/living/flash_ranking_table.h"

class FlashPlayer;
class GameMechanism;
class GameSession;
class MngFlash;

class LeaderboardsRankingsFilter : public RankingsFilter {
public:
    FlashPlayer *pResultsPlayer = nullptr; // +0x20c4

    FlashPlayer *getPlayer() const override {
        // FUN_004167f0
        return pResultsPlayer;
    }
};

class LeaderboardsManager {
public:
    static constexpr int32_t kUnresolvedLeaderboardID = -1;

    inline bool isAllWritten() const { return bAllWritten; }
    inline bool isWriteFailed() const { return bWriteFailed; }
    inline int32_t getLeaderboardID() const { return leaderboardID; }

public:
    LeaderboardsManager( GameMechanism *pOwnerMech,
                         const int32_t mechTheme,
                         const uint64_t spot );
    ~LeaderboardsManager();

    void setLeaderboardIdFromSpotId();
    bool isActive() const;
    void onWaitingHUD();
    void onRaceStarted();
    bool areOthersDone( GameSession *pSession ) const;
    bool areStatsReadInterclub();
    void writeFinalPlayersStats();
    void bindResultsTables( MngFlash *pFlashManager, FlashPlayer *pHud );
    void close();

private:
    using Writer_t = bool ( LeaderboardsManager::* )();

    enum eTable : int32_t {
        T_None = -1,
        T_SoloTime = 0,  // "stic" +0x20c8
        T_SoloRace = 1,  // "srac" +0x22b0
        T_SoloSpeed = 2, // "sspc" +0x2498
        T_MultiRace = 3, // "mrac" +0x2680
        T_MultiSpeed = 4 // "mspe" +0x2868
    };

private:
    bool isMultiChallenge() const;
    bool areStatsRead();
    bool prepareWriteStats();
    bool writeStatsChallengeSolo( const int32_t score );
    bool writeStatsChallengeSoloTime();
    bool writeStatsChallengeSoloSpeed();
    bool writeStatsChallengeSoloRace();
    bool writeStatsChallengeMulti();
    void clearParticipants();
    void snapshotParticipants();
    void sortParticipantsByUserID();
    void copyParticipantInfos();
    bool computeMultiRanks();
    uint64_t computeClubRating( const int32_t localSlot );
    bool writeStatsClubIntra();
    uint32_t getClubFinalScore( const int32_t mechTheme,
                                const bool bEliminator,
                                const bool bHostSide );
    bool haveToWriteInterClubStats() const;
    uint32_t computeClubRatingInter( const int32_t mechTheme );
    bool writeStatsClubInter();
    bool writeLocalUserStats();
    void showWaitPopup();
    void queueWriter( const Writer_t writer );
    FlashRankingTable *getActiveTable();

private:
    LeaderboardsRankingsFilter filter;          // +0x0
    MngFlash *pMngFlash;                        // +0x20c0
    FlashRankingTableChallenge soloTimeTable;   // +0x20c8
    FlashRankingTableChallenge soloRaceTable;   // +0x22b0
    FlashRankingTableChallenge soloSpeedTable;  // +0x2498
    FlashRankingTableGlobal multiRaceTable;     // +0x2680
    FlashRankingTableGlobal multiSpeedTable;    // +0x2868
    eTable activeTable;                         // +0x2a50
    int32_t theme;                              // +0x2a54
    uint64_t spotHashcode;                      // +0x2a58
    int32_t leaderboardID;                      // +0x2a60
    GameMechanism *pOwner;                      // +0x2a64
    std::array<Writer_t, 4> writerQueue;        // +0x2a68
    uint32_t numWriters;                        // +0x2a9c
    int32_t currentWriter;                      // +0x2aa0
    int32_t writeStartIndex;                    // +0x2aa4
    bool bAllWritten;                           // +0x2aa8
    bool bQueueDone;                            // +0x2aa9
    bool bWriteFailed;                          // +0x2aaa
    uint32_t localUserID;                       // +0x2aac
    bool bReadFailed;                           // +0x2ab1
    bool bWaitPopupShown;                       // +0x2ab2
    int32_t unknown0x2ab4;                      // +0x2ab4
    ClubTeamListResult localTeamAround;         // +0x2ab8
    ClubTeamListResult remoteTeamAround;        // +0x2dec
    bool bRemoteTeamRequested;                  // +0x3120
    edNetTeam::StatsTeamFilter clubStatsFilter; // +0x3124 (all zero)

    struct Participants {
        static constexpr uint32_t kMax = 8u;

        char Nicknames[kMax][16] = {}; // +0x00
        uint32_t UserIDs[kMax] = {};   // +0x80
        uint32_t Countries[kMax] = {}; // +0xa0
        uint32_t Levels[kMax] = {};    // +0xc0
        uint32_t Scores[kMax] = {};    // +0xe0
        int32_t Slots[kMax] = {};      // +0x100
        uint8_t Ranks[kMax] = {};      // +0x120
        uint32_t Count = 0u;           // +0x128
    } participants;
};
