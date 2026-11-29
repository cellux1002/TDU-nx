#pragma once

namespace TestDrive {
    namespace CRC {
        static uint32_t Protocol = 1;
    }
} // namespace TestDrive

#include "game/gs_base.h"

#include "online/net/ed_net_proxy.h"
#include "online_services.h"
#include "online/net/ed_net_custom_challenge.h"
#include "online/lobby_session_client.h"
#include "online/spectator_controller.h"

class Driver;
class edStore;
class MngLobby;
struct EbayQuery;

// Database/Leaderboards.ini row
struct LeaderboardChallenge {
    uint64_t SpotHashcode = 0ull;
    int32_t LeaderboardID = 0;
};

// edNetProxyHostInterfaceTDU (named after debug log left in the original
// pcode)
class edNetProxyHostInterfaceTDU : public edNetProxyListener {
public:
    inline int32_t getLastError() const { return errorCode; }
    inline const char *getUpdateURL() const { return pUpdateURL; }

public:
    void onProxyState( const int32_t state ) override;
    void onProxyConnected( const edNetAddress &coreAddress ) override;
    void onProxyError( const int32_t errorCode, const char *pMessage ) override;
    void buildHello( edNetProxyProtocol::Hello &outHello ) override;

private:
    bool bResult = false;
    int32_t errorCode = 0;
    char pUpdateURL[256] = {};
};

// Club challenge context written by GMClub, read by GMLobby
// (+0xbd56..+0xbd98)
struct ClubChallengeContext {
    static constexpr int32_t kMaxGroupUsers = 4;

    uint16_t GroupClassMask = 0u;                  // +0xbd56
    bool bClubHost = false;                        // +0xbd58
    bool bHostSide = false;                        // +0xbd59
    bool bInterGameCreated = false;                // +0xbd5a
    uint32_t OpponentClubID = 0u;                  // +0xbd5c
    char OpponentClubName[16] = {};                // +0xbd60
    uint32_t HostSideUserIDs[kMaxGroupUsers] = {}; // +0xbd70
    uint32_t JoinSideUserIDs[kMaxGroupUsers] = {}; // +0xbd80
    uint32_t TeamLevel = 0u;                       // +0xbd90
    uint32_t TeamField60 = 0u;                     // +0xbd94
    uint32_t Group = 0u;                           // +0xbd98

    // FUN_007b2630 (inlined): keeps the team fields and the group
    void clear() {
        GroupClassMask = 0u;
        bClubHost = false;
        bHostSide = false;
        bInterGameCreated = false;
        OpponentClubID = 0u;
        memset( OpponentClubName, 0, sizeof( OpponentClubName ) );
        memset( HostSideUserIDs, 0, sizeof( HostSideUserIDs ) );
        memset( JoinSideUserIDs, 0, sizeof( JoinSideUserIDs ) );
    }
};

class GSOnline : public GameSystem {
public:
    const char *getName() const override { return "Service : Online"; }

public:
    enum eChallengeLeaderboard : int32_t {
        CL_Time = 0,
        CL_Speed = 1,
        CL_Race = 2,
        CL_Count
    };

    static constexpr int32_t kMaxChallengeLeaderboards[CL_Count] = { 50, 30,
                                                                     50 };
    static constexpr uint16_t kGPSTrackerPort = 9002;
    static constexpr uint16_t kProxyPort = 8889;
    enum eLoginState : int32_t { LS_Idle = 0, LS_LoginSent = 4 };

public:
    inline int32_t
    getNumChallengeLeaderboards( const eChallengeLeaderboard kind ) const {
        return numChallengeLeaderboards[kind];
    }
    inline const LeaderboardChallenge &
    getChallengeLeaderboard( const eChallengeLeaderboard kind,
                             const int32_t index ) const {
        return challengeLeaderboards[kind][index];
    }
    int32_t findChallengeLeaderboardID( const eChallengeLeaderboard kind,
                                        const uint64_t spotHashcode ) const;
    inline RankingWriteStatus &getRankingSoloWriteStatus() {
        return rankingSoloWriteStatus;
    }
    inline RankingWriteStatus &getRankingMultiWriteStatus() {
        return rankingMultiWriteStatus;
    }
    inline RankingGlobalResult &getICERatingResult() { return iceRatingResult; }
    inline ClubTeamListResult &getClubTeamAroundResult() {
        return clubTeamAroundResult;
    }
    inline ClubMemberListResult &getClubMemberListResult() {
        return clubMemberListResult;
    }
    inline ClubScoreWriteStatus &getClubMemberWriteStatus() {
        return clubMemberWriteStatus;
    }
    inline ClubScoreWriteStatus &getClubTeamWriteStatus() {
        return clubTeamWriteStatus;
    }
    inline void setClubMemberListListener( RankingListener *pListener ) {
        clubMemberListResult.setListener( pListener ); // +0xa1e0
    }
    inline const char *getORBAddress() const { return pORBAddress; }
    inline uint16_t getORBPort() const { return orbPort; }
    inline void setNewsReaderOpen( const bool bOpen ) {
        bNewsReaderOpen = bOpen;
    }
    inline bool isNewsReaderOpen() const { return bNewsReaderOpen; }
    inline uint32_t getUserID() const { return userID; }
    inline uint32_t getTeamID() const { return teamID; }
    inline uint64_t getTeamSpotHash() const { return teamSpotHash; }
    inline OnlineServices &getServices() { return services; }
    inline ClubChallengeContext &getClubChallengeContext() {
        return clubChallengeContext;
    }
    void countClubSidePlayers( int32_t &outHostSide,
                               int32_t &outJoinSide ) const;
    inline SavegameRequest &getSavegameSave() { return savegameSave; }
    inline SavegameRequest &getSavegameCheck() { return savegameCheck; }
    inline edNetProxyHostInterfaceTDU &getProxyHostInterface() {
        return proxyHostInterface;
    }

    inline void setOnlineEnabled( const bool bEnabled ) {
        bOnlineEnabled = bEnabled;
        bMatchmakingEnabled = bEnabled;
    }
    inline void setServicesActive( const bool bActive ) {
        bServicesActive = bActive;
    }
    inline void setNatType( const int32_t type ) { natType = type; }
    inline int32_t getNatType() const { return natType; }
    inline bool isRankedSession() const { return bRankedSession; }
    inline void setRankedSession( const bool bRanked ) {
        bRankedSession = bRanked;
    }
    inline LobbySessionClient &getLobbySessionClient() {
        return lobbySessionClient;
    }
    inline SpectatorController &getSpectatorController() { return spectator; }
    inline const char *getCorrectionDistribution() const {
        return pCorrectionDistribution;
    }
    inline void setCorrectionDistribution( const char *pPattern ) {
        strncpy( pCorrectionDistribution, pPattern,
                 sizeof( pCorrectionDistribution ) - 1 );
        pCorrectionDistribution[sizeof( pCorrectionDistribution ) - 1] = '\0';
    }

    inline bool isLoggedIn() const { return bLoggedIn; }
    inline bool isLoginAnswered() const { return bLoginAnswered; }
    inline void resetLoginState() {
        loginState = LS_Idle;
        bLoggedIn = false;
        bLoginAnswered = false;
    }
    inline void clearFieldA713() { field_0xa713 = false; }
    inline void setNewsPollDeadline( const uint32_t timeMs ) {
        newsPollDeadlineMs = timeMs;
    }

public:
    GSOnline();
    ~GSOnline();

    bool initialize( TestDriveGameInstance * ) override;
    void tick( float totalTime, float deltaTime ) override;
    void draw( float deltaTime ) override;
    void terminate() override;
    void reset() override;

    void setFreeRideVersion( const char *pVersion );
    inline const char *getFreeRideVersion() const { return pFreerideVersion; }
    inline bool hasLobbyAddress() const { return pLobbyAddress[0] != '\0'; }
    void setXBLModeSecure( bool param_1 );
    void setUsername( const char *param_1 );
    inline const char *getUsername() const { return pUsername; }

    bool setServerLogin( const char *pLogin, const char *pPassword );
    bool setServerAddress( const char *pAddress, const int32_t port );
    inline const char *getServerAddress() const { return pServerAddress; }

    void setLobbying( bool bEnabled );
    void setLobbyAddress( const char *pAddress, const int32_t port );

    void setGPSTrackerAddress( const char *pAddress );

    void setDbgCOMAddress( const char *param_1 );

    void setORBAddress( const char *pAddress );
    void setORBAddressFromIni( const char *pAddress, const int32_t port );
    bool isORBConfigured() const;

    int32_t sendNewGame( const uint32_t newGameUserID );
    // Database:: eBay requests; return the request id, -1 on failure
    int32_t sendEbaySell( const uint32_t driverID,
                          const uint32_t price,
                          const uint32_t duration,
                          const uint16_t garageSlot );
    int32_t sendEbayRemoveSell( const uint32_t bidID );
    int32_t sendDriverData( const uint32_t driverID );
    int32_t sendEbayQueryCount( EbayQuery &query );
    int32_t
    sendEbayQuery( EbayQuery &query, const int32_t first, const int32_t last );
    int32_t sendEbayHistoryCount( const bool bSales,
                                  const uint32_t driverID,
                                  EbayQuery &query );
    int32_t sendEbayHistory( const bool bSales,
                             const uint32_t driverID,
                             EbayQuery &query,
                             const int32_t first,
                             const int32_t last );
    int32_t sendEbayBuy( const uint32_t driverID,
                         const uint32_t bidID,
                         const uint16_t garageSlot );
    // Database::*custom_challenge* (drive-in); return the request id, -1 on
    // failure. Answers land in GSScenaric::DriveInData / the list below, then
    // reach the database listener (gLobbyNetworkService +0x8).
    // CSysMessageMgr::CheckStringForProfanity (DAT_011ecfa4)
    struct StringCheck {
        bool bDone = false;     // +0x4
        bool bSuccess = false;  // +0x5
        bool bAnswered = false; // +0xc
        bool bProfane = false;  // +0xd
    };
    inline const StringCheck &getStringCheck() const { return stringCheck; }
    void resetStringCheck();
    bool sendCheckString( const uint32_t driverID, const char *pText );

    int32_t sendGetDriverInfos( const uint32_t driverID );
    int32_t sendCustomChallengeIsValid();
    int32_t sendCustomChallengeSet( const uint32_t duration,
                                    const uint32_t fee,
                                    const uint32_t reward,
                                    const uint32_t field4,
                                    const char *pName,
                                    const uint32_t gameType,
                                    const uint32_t field7 );
    int32_t sendCustomChallengeClear();
    int32_t sendCustomChallengeCount();
    int32_t sendCustomChallengeList( const uint32_t startAt,
                                     const uint32_t pageSize );
    int32_t sendCustomChallengeParticipate( const uint32_t challengeID );
    int32_t sendCustomChallengeSetTime( const uint32_t challengeID,
                                        const uint32_t score,
                                        const uint32_t carID,
                                        const uint32_t igeCRC );
    int32_t sendCustomChallengeSetCheckpoints( const uint32_t challengeID,
                                               const uint32_t score,
                                               const uint32_t carID,
                                               const uint32_t *pCheckpoints,
                                               const uint32_t igeCRC );
    int32_t sendCustomChallengeRequestCheckpoints( const uint32_t challengeID );
    inline uint32_t getCustomChallengeCount() const {
        return customChallengeCount; // DAT_014cffb8
    }
    inline const edNetCustomChallenge::ListReply &
    getCustomChallengeList() const {
        return customChallengeList; // DAT_014cffbc (the answer store)
    }
    void uploadUserStatistics();
    void addChallengeLeaderboard( const eChallengeLeaderboard kind,
                                  const uint64_t spotHashcode,
                                  const int32_t leaderboardID );
    void startProxy();
#ifdef OTDU_DEVBUILD
    static bool IsDebugConnected();
#endif
    bool connectGameServer( const int32_t param );
    void resetForProfileChange();
    void resetForNewGame();

private:
    enum eNewsState : int32_t {
        NS_Idle = 0,
        NS_WaitingReply = 1,
        NS_Downloading = 2,
    };

    // a_getlastnewsbuffer status (vtbl 0xf1c6cc)
    struct NewsReplyStatus {
        bool bDone = false;
        bool bSuccess = false;
        uint8_t Status = 0u;
        uint32_t NumNews = 0u;
        uint32_t BufferID = 0u;
        uint32_t BufferSize = 0u;
    };

private:
    edNetProxyHostInterfaceTDU proxyHostInterface;
    OnlineServices services;
    LobbySessionClient lobbySessionClient; // +0x20

    char pServerAddress[40];                    // +0x660
    uint16_t serverPort;                        // +0x688
    char pORBAddress[128];                      // +0x68a
    uint16_t orbPort;                           // +0x70a
    uint16_t lobbyPort;                         // +0x70c
    char pLogin[20];                            // +0x70e
    char pPassword[20];                         // +0x722
    eLoginState loginState;                     // +0x73c
    bool bRankedSession;                        // +0x29
    bool bMatchmakingEnabled;                   // +0x740
    bool bOnlineEnabled;                        // +0x741
    char pLobbyAddress[30];                     // +0x742
    char pDbgCOM[30];                           // +0x760
    char pGPSTracker[30];                       // +0x77e
    char pUsername[16];                         // +0x79c
    char pCorrectionDistribution[11];           // +0x7c0
    bool bServicesActive;                       // +0x7cc
    SavegameRequest savegameSave;               // +0xa6d4
    RankingWriteStatus rankingSoloWriteStatus;  // +0xa1e8
    RankingWriteStatus rankingMultiWriteStatus; // +0xa1f8
    RankingGlobalResult iceRatingResult;        // +0xa208
    ClubTeamListResult clubTeamAroundResult;    // +0x9c00
    ClubMemberListResult clubMemberListResult;  // +0x9f48
    ClubScoreWriteStatus clubMemberWriteStatus; // +0x9f34
    ClubScoreWriteStatus clubTeamWriteStatus;   // +0x9bec
    SpectatorController spectator;              // +0xa720
    SavegameRequest savegameCheck;              // +0xa6e4
    bool bLoggedIn;                             // +0xa711
    bool bLoginAnswered;                        // +0xa712
    bool field_0xa713;                          // +0xa713
    uint32_t newsPollDeadlineMs;                // +0xa718
    eNewsState newsState;                       // +0xa71c
    NewsReplyStatus newsReply;                  // +0x94a8
    bool bNewsFastPolling;                      // +0xbf38
    std::vector<uint8_t> newsBuffer;
    bool bInitialized;         // +0xaec1
    char pFreerideVersion[32]; // +0xaec2
    int32_t natType;           // +0xaee4
    uint32_t userID;           // +0x7ac
    uint32_t teamID;           // +0x7b0
    uint64_t teamSpotHash;     // +0x7b8
    uint32_t serverTime;
    std::vector<uint8_t> identityBuffer;
    ClubChallengeContext clubChallengeContext; // +0xbd56
    uint32_t customChallengeCheckTimeMs;       // +0xa714
    uint32_t customChallengeCount;
    edNetCustomChallenge::ListReply customChallengeList;
    StringCheck stringCheck;
    uint32_t ebayCheckTimeMs;                  // +0xbd9c
    uint32_t ebayCheckCursor;                  // +0xbda0
    bool bORBFromIni;

    bool bXBLModeSecure;
    bool bNewsReaderOpen;

    LeaderboardChallenge challengeLeaderboards[CL_Count][50];
    int32_t numChallengeLeaderboards[CL_Count];

private:
    void initConnectionInfos();
    bool sendLogin( const uint8_t param );
    void onLoginComplete( const edNetActionClient::Reply &reply );
    void onNewGameComplete( const edNetActionClient::Reply &reply );
    void fetchIdentityBuffer( const edNetActionClient::Reply &reply,
                              const uint32_t mode );
    void onIdentityDownloaded( const bool bSuccess, const uint32_t mode );
    void parseLoginIdentity( edStore &stream, const uint32_t mode );

    using DatabaseReplyHandler_t = std::function<void(
        const edNetActionClient::Reply &reply, const int32_t requestID )>;
    int32_t callDatabase( const edStore &request,
                          DatabaseReplyHandler_t &&onReply );
    // bEmptyReplyOK: e_* events answer with an empty a_callaction, handed to
    // onReply with a null pReply
    int32_t callDatabase( const edStore &request,
                          DatabaseReplyHandler_t &&onReply,
                          const uint32_t intervalMs,
                          const uint32_t retries,
                          const bool bEmptyReplyOK = false );
    int32_t callCustomChallenge( const edStore &request );
    void onCustomChallengeReply( edStore *pReply, const int32_t requestID );
    void onGetDriverInfosReply( edStore &reply, const int32_t requestID );
    void tickCustomChallengeCheck();
    int32_t sendCustomChallengeCheck( const uint32_t driverID );
    void notifyDatabaseListener( const uint16_t replyID,
                                 const uint8_t status,
                                 const int32_t requestID );
    void tickEbayCheck();
    int32_t sendEbayCheck( const uint32_t driverID );
    void onEbaySellComplete( edStore &reply,
                             const edNetActionClient::Reply &action,
                             const int32_t requestID );
    void onEbayRemoveSellComplete( edStore &reply,
                                   const edNetActionClient::Reply &action,
                                   const int32_t requestID );
    void onEbayCheckComplete( edStore &reply );
    void onEbayCountComplete( edStore &reply,
                              const uint16_t replyID,
                              const int32_t requestID );
    void onEbayListComplete( edStore &reply,
                             const uint16_t replyID,
                             const int32_t requestID );
    void onEbayBuyComplete( edStore &reply,
                            const edNetActionClient::Reply &action,
                            const int32_t requestID );
    void refreshUserMap();
    void refreshNews();
    bool sendGetLastNewsBuffer( const uint32_t driverID,
                                const uint32_t teamID,
                                const uint32_t languageCode,
                                const int32_t mode,
                                const uint32_t lastNewsID );
    void onNewsDownloaded( const bool bSuccess );
};

uint32_t GetCountryIndex();
uint16_t GetTeamInviteExpiryDate();

extern GSOnline gOnline;
extern GSOnline *gpOnline;
extern char gORBAddress[128];
