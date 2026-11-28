#pragma once

#include "online/net/ed_net_action.h"
#include "online/net/ed_net_resource_orb.h"

#include <memory>
#include "online/net/ed_net_rpc.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/net/ed_net_news.h"
#include "online/net/ed_net_team.h"
#include "online/net/ed_net_socket.h"
#include "online/ranking_request.h"

// coreresquests::r_get_request_handlers_ex request
struct GetRPCHandlersRequest {
    bool bDone = false;
    bool bSuccess = false;
    edNetAddress Results[edNetRPC::kMaxRequestHandlers];
    uint16_t CRCs[edNetRPC::kMaxRequestHandlers] = {};

    void reset();
    inline bool isSuccess() const { return bDone && bSuccess; }
    inline bool isFailed() const { return bDone && !bSuccess; }
    inline bool isDone() const { return bDone; }
};

struct PlayerSaveDescriptor;

// CSysMessageMgr friend ids status (+0x8150, reply FUN_00873670)
struct FriendIDsStatus {
    struct Entry {
        uint32_t UserID = 0u; // +0x10
        uint64_t XUID = 0ull; // +0x18
    };
    static constexpr uint32_t kMaxEntries = 100;

    bool bDone = false;    // +0x4
    bool bSuccess = false; // +0x5
    uint32_t Count = 0u;   // +0xc
    Entry Entries[kMaxEntries];

    void reset();
    uint32_t findUserID( const uint64_t xuid ) const;
};

// CSysMessageMgr car dealer filter status (gGSOnline+0x95c8, reply 0x873280)
struct CarDealerFilterStatus {
    static constexpr int32_t kNumCars = 128;

    bool bDone = false;        // +0x4
    bool bSuccess = false;     // +0x5
    int32_t CarIDs[kNumCars];  // +0xc
    uint32_t Values[kNumCars]; // +0x20c (never read)
    int32_t Extras[kNumCars];  // +0x40c (never read)
    bool bComplete = false;    // +0x60c

    CarDealerFilterStatus() { reset(); }
    void reset();
};

// CSysMessageMgr Savegame request status (vtables 0xf1c3f4 / 0xf1c40c)
struct SavegameRequest {
    bool bDone = false;     // +0x4
    bool bSuccess = false;  // +0x5
    bool bInFlight = false; // +0x8
    bool bReplied = false;  // +0xc
    bool bAccepted = false; // +0xd

    void reset();
    inline bool isDone() const { return bDone; }
    void onActionComplete( const edNetActionClient::Reply &reply,
                           const uint16_t replyCRC );
};

struct ResourceRequestStatus {
    bool bDone = false;    // +0x4
    bool bSuccess = false; // +0x5
    edNetReplayStream::Resource Resource;
};

struct ViewerStreamStatus {
    bool bDone = false;    // +0x4
    bool bSuccess = false; // +0x5
    std::vector<uint8_t> StreamState;
};

struct NewsPostStatus {
    bool bDone = false;    // +0x4
    bool bSuccess = false; // +0x5
    uint32_t NewsID = 0u;  // +0x8
};

// The reply carries more fields than its signature names; only TimeSec is read
struct ServerTimeStatus {
    bool bDone = false;       // +0x4
    bool bSuccess = false;    // +0x5
    uint32_t TimeSec = 0u;    // +0xc
    uint8_t Field10 = 0u;     // +0x10
    uint8_t Field14[3] = {};  // +0x14
    uint32_t Field18 = 0u;    // +0x18
    uint8_t Field1C[4] = {};  // +0x1c
    uint32_t TimeSecGMT = 0u; // +0x20

    inline bool hasSucceeded() const { return bDone && bSuccess; }
    inline bool hasFailed() const { return bDone && !bSuccess; }
};

struct TeamRequestStatus {
    bool bDone = false;    // +0x4
    bool bSuccess = false; // +0x5
    bool bTimedOut = false;
    int32_t Result = edNetTeam::kResultFailed;
    edNetTeam::TeamDetails Team;
    edNetTeam::TeamMemberDetails Member;
    std::vector<edNetTeam::TeamMemberDetails> Members;
    std::vector<edNetTeam::FriendTeam> FriendTeams;
};

// Online services handlers
class OnlineServices {
public:
    static constexpr uint16_t kORBPort = 9000;
    static constexpr uint32_t kNumPUSStorages = 10;

public:
    inline uint32_t getLastUserMapTick() const { return lastUserMapTick; }
    inline const GetRPCHandlersRequest &getDiscovery() const {
        return discovery;
    }

public:
    OnlineServices();

    void sendDiscovery();
    void onDiscoveryComplete( const edNetActionClient::Reply &reply );
    void refresh();
    void onORBLost();
    void resetConnection();
    void clear();
    void requestNetConfig( const char *pFileName );
    bool sendUserStatistics( edStore &statistics );
    bool sendUpdateUser( const uint32_t userID,
                         const uint32_t teamID,
                         const char *pGamertag,
                         const uint8_t natType,
                         const uint16_t clientType,
                         const float x,
                         const float z,
                         const uint32_t level,
                         const int32_t carID,
                         const uint32_t gameID,
                         const uint32_t locale );
    bool sendSavegameCheck( SavegameRequest &request,
                            const uint32_t userID,
                            const PlayerSaveDescriptor &descriptor );
    bool sendSavegameSave( SavegameRequest &request,
                           const uint32_t userID,
                           const PlayerSaveDescriptor &descriptor );

    bool sendRankingWriteSolo( RankingWriteStatus &status,
                               const edNetRanking::SoloWriteRequest &request );
    bool
    sendRankingWriteMulti( RankingWriteStatus &status,
                           const edNetRanking::MultiWriteRequest &request );
    bool
    sendRankingReadChallByRank( RankingSoloResult &result,
                                const edNetRanking::SoloRankRequest &request );
    bool sendRankingReadChallAroundUser(
        RankingSoloResult &result,
        const edNetRanking::SoloAroundRequest &request );
    bool sendRankingReadGlobalByRank(
        RankingGlobalResult &result,
        const edNetRanking::GlobalRankRequest &request );
    bool sendRankingReadGlobalAroundUser(
        RankingGlobalResult &result,
        const edNetRanking::GlobalAroundRequest &request );
    bool sendRankingReadGlobalByUsers(
        RankingGlobalResult &result,
        const edNetRanking::GlobalUsersRequest &request );
    inline bool isRankingServerAvailable() const { return Ranking.IP != 0u; }
    // FUN_00876830
    inline bool arePUSStoragesAvailable() const {
        for ( const edNetAddress &storage : PUSStorage ) {
            if ( storage.IP == 0u ) {
                return false;
            }
        }
        return true;
    }
    // Drive-in spots: the PUS files + Database (FUN_00747850 / 0x748a60 /
    // 0x746e10)
    inline bool isDriveInAvailable() const {
        return arePUSStoragesAvailable() && UserDatabase.IP != 0u;
    }
    bool sendStatsMemberList( ClubMemberListResult &result,
                              const uint32_t teamID );
    bool sendStatsTeamAround( ClubTeamListResult &result,
                              const uint32_t teamID,
                              const uint32_t count,
                              const edNetTeam::StatsTeamFilter &filter );
    bool sendStatsTeamList( ClubTeamListResult &result,
                            const uint32_t startRank,
                            const uint32_t count,
                            const edNetTeam::StatsTeamFilter &filter );
    bool
    sendStatsMemberSetScore( ClubScoreWriteStatus &status,
                             const edNetTeam::StatsMemberScoreUpdate &update );
    bool sendStatsTeamSetScore( ClubScoreWriteStatus &status,
                                const edNetTeam::StatsTeamScoreUpdate &update );
    bool sendFriendsGetIDs( const std::vector<uint64_t> &xuids );
    bool sendTeamExist( std::shared_ptr<TeamRequestStatus> pStatus,
                        const uint32_t userID,
                        const edNetTeam::TeamDetails &team );
    bool sendTeamAdd( std::shared_ptr<TeamRequestStatus> pStatus,
                      const uint32_t userID,
                      const edNetTeam::TeamDetails &team );
    bool sendTeamDelete( std::shared_ptr<TeamRequestStatus> pStatus,
                         const uint32_t userID,
                         const uint32_t teamID );
    bool sendTeamUpdate( std::shared_ptr<TeamRequestStatus> pStatus,
                         const uint32_t userID,
                         const edNetTeam::TeamDetails &team );
    bool sendTeamDetails( std::shared_ptr<TeamRequestStatus> pStatus,
                          const uint32_t userID,
                          const uint32_t teamID );
    bool sendTeamMemberAdd( std::shared_ptr<TeamRequestStatus> pStatus,
                            const uint32_t userID,
                            const edNetTeam::TeamMemberDetails &member );
    bool sendTeamMemberDelete( std::shared_ptr<TeamRequestStatus> pStatus,
                               const uint32_t userID,
                               const uint32_t teamID,
                               const uint32_t memberID );
    bool sendTeamMemberUpdate( std::shared_ptr<TeamRequestStatus> pStatus,
                               const uint32_t userID,
                               const edNetTeam::TeamMemberDetails &member );
    bool sendTeamMemberDetails( std::shared_ptr<TeamRequestStatus> pStatus,
                                const uint32_t userID,
                                const uint32_t memberID );
    bool sendTeamMemberEnum( std::shared_ptr<TeamRequestStatus> pStatus,
                             const uint32_t userID,
                             const uint32_t teamID );
    bool sendCreateNews( std::shared_ptr<NewsPostStatus> pStatus,
                         const uint32_t targetUser,
                         const uint32_t targetTeam,
                         const edNetNews::Entry &entry );
    bool sendFriendsTeams( std::shared_ptr<TeamRequestStatus> pStatus,
                           const uint32_t userID,
                           const std::vector<uint32_t> &friendIDs );

    bool sendGetNextResource( std::shared_ptr<ResourceRequestStatus> pStatus,
                              const uint32_t currentResourceID,
                              const char *pPrefix,
                              const uint16_t resourceType );
    bool sendOpenViewerStream( std::shared_ptr<ViewerStreamStatus> pStatus,
                               const uint32_t userID,
                               const char *pUserName,
                               const uint32_t streamID );
    bool sendCarDealerFilterCars( const uint64_t spotHashcode,
                                  const int32_t *pCarIDs );
    void sendCarDealerBuy( const int32_t carID, const uint64_t spotHashcode );
    bool sendGetServerTime( std::shared_ptr<ServerTimeStatus> pStatus );
    bool sendLogStat( const char *pSection,
                      const char *pEvent,
                      const uint16_t status,
                      const uint32_t count );
    inline const CarDealerFilterStatus &getCarDealerFilter() const {
        return carDealerFilter;
    }
    inline const FriendIDsStatus &getFriendIDs() const { return friendIDs; }

public:
    edNetAddress Core;
    edNetAddress Log;
    edNetAddress GameMaster;
    edNetAddress UserMap;
    edNetAddress GPSTracker;
    edNetAddress UserDatabase;
    edNetAddress Team;
    edNetAddress News;
    edNetAddress Replay;
    edNetAddress CarDealer;
    edNetAddress PUSStorage[kNumPUSStorages];
    edNetAddress PTSStorage;
    edNetAddress Stats;
    edNetAddress Ranking;
    edNetAddress Check;
    edNetAddress Savegame;

    char Username[32];

    bool bGPSTrackerFromIni;
    bool bLobbyFromIni;
    bool bServerFromIni;
    bool bReconnectPending;
    bool bFastDiscovery;

private:
    uint32_t lastDiscoveryTick;      // +0x176c
    GetRPCHandlersRequest discovery; // +0x4db4
    uint32_t lastUserMapTick;        // +0x72d0
    uint32_t lastSuccessTick;        // +0x72d8
    uint32_t discoveryStartTick;     // DAT_010c4a2c
    FriendIDsStatus friendIDs;       // +0x8150
    CarDealerFilterStatus carDealerFilter;
    std::unique_ptr<edNetResourceORB> pResourceORB;
    uint8_t netConfigBuffer[0x1000];

private:
    void onNetConfigDownloaded( const bool bSuccess );
    void reportMissingHandler( const edNetAddress &handler,
                               const char *pHandlerName,
                               const char *pLogMessage );
    void onFriendIDsReply( const edNetActionClient::Reply &reply );
    void onCarDealerFilterReply( const edNetActionClient::Reply &reply );

    enum eTeamReplyPayload : int32_t {
        TRP_None,
        TRP_Team,
        TRP_Member,
        TRP_MemberList,
        TRP_FriendTeams,
    };
    bool callTeam( const edStore &request,
                   std::shared_ptr<TeamRequestStatus> pStatus,
                   const uint16_t replyID,
                   const eTeamReplyPayload payload );
    bool sendGetRPCHandlersEx( const uint32_t userID,
                               const uint32_t sessionID );
    template <typename Request_t>
    bool sendRankingRequest( RankingRequest &result,
                             const char *pName,
                             const Request_t &request,
                             const uint16_t replyID );
    bool sendStatsRequest( RankingRequest &result,
                           const char *pName,
                           edStore &message,
                           const uint16_t replyID,
                           const uint16_t altReplyID );
    bool sendSavegameRequest( SavegameRequest &request,
                              const char *pName,
                              const uint16_t requestCRC,
                              const uint16_t replyCRC,
                              const uint32_t userID,
                              const PlayerSaveDescriptor &descriptor );
};
