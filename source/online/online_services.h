#pragma once

#include "online/net/ed_net_action.h"
#include "online/net/ed_net_resource_orb.h"

#include <memory>
#include "online/net/ed_net_rpc.h"
#include "online/net/ed_net_replay_stream.h"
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
    bool sendFriendsGetIDs( const std::vector<uint64_t> &xuids );
    // Returns true when the request went out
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
    void onFriendIDsReply( const edNetActionClient::Reply &reply );
    void onCarDealerFilterReply( const edNetActionClient::Reply &reply );
    bool sendGetRPCHandlersEx( const uint32_t userID,
                               const uint32_t sessionID );
    template <typename Request_t>
    bool sendRankingRequest( RankingRequest &result,
                             const char *pName,
                             const Request_t &request,
                             const uint16_t replyID );
    bool sendSavegameRequest( SavegameRequest &request,
                              const char *pName,
                              const uint16_t requestCRC,
                              const uint16_t replyCRC,
                              const uint32_t userID,
                              const PlayerSaveDescriptor &descriptor );
};
