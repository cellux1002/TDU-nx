#pragma once

#include "online/net/ed_net_action.h"
#include "online/net/ed_net_friends.h"
#include "online/net/ed_net_session_master.h"
#include "online/ed_net_voice.h"

class P2PPlayer;

class edNetGamespyManager {
public:
    enum eState : int32_t {
        S_Idle = 0,
        S_AvailabilityCheck = 1,
        S_AvailabilityFailed = 2,
        S_ConnectRequested = 3,
        S_PeerConnecting = 4,
        S_PeerRetryWait = 5,
        S_PeerConnected = 6,
        S_PeerThinking = 7,
        S_Connected = 8,
        S_Failed = 9
    };

    enum eGPState : int32_t {
        GPS_Idle = 0,
        GPS_ConnectPending = 1,
        GPS_Connecting = 2,
        GPS_LoggedIn = 3,
        GPS_LoginFailed = 4,
        GPS_Creating = 5,
        GPS_Created = 6,
        GPS_CreateFailed = 7,
        GPS_ConnectingNewUser = 8,
        GPS_NewUserLoggedIn = 9,
        GPS_NewUserFailed = 10
    };

    enum eError : int32_t {
        E_None = 0,
        E_ServiceTemporarilyUnavailable = 2,
        E_ServiceUnavailable = 3,
        E_FriendsServiceUnavailable = 4,
        E_LoginTimeout = 5,
        E_InvalidNick = 6,
        E_InvalidEmail = 7,
        E_InvalidPassword = 8,
        E_InvalidProfile = 9,
        E_LoginFailed = 10,
        E_NickInUse = 0xc,
        E_PeerConnectionFailed = 0x12,
        E_AccountInUse = 0x18,
        E_InvalidCDKey = 0x1f
    };

    enum eLoginMode : int32_t {
        LM_Login = 0,
        LM_CreateAndLogin = 1,
        LM_Create = 2
    };

    static constexpr int32_t kPollConnectOK = 0;
    static constexpr int32_t kPollConnectFailed = 1;
    static constexpr int32_t kPollConnectPending = 2;

    static constexpr int32_t kPollCreateOK = 0;
    static constexpr int32_t kPollCreatePending = 1;
    static constexpr int32_t kPollCreateFailed = 2;

    static constexpr uint32_t kConnectTimeoutMs = 30000;

    // Peer +0x3bc: progress of the challenge session request
    enum eSessionProgress : int32_t {
        SPR_Idle = 0,
        SPR_Creating = 1,
        SPR_Created = 2,
        SPR_Joining = 3,
        SPR_Joined = 4,
        SPR_Failed = 5,
        SPR_Enumerating = 6,
        SPR_Enumerated = 7,
    };
    static constexpr uint32_t kSessionHeartbeatMs = 20000u;

public:
    inline bool isConnectedToGamespy() const { return state == S_Connected; }
    inline eState getState() const { return state; }
    inline eError getLastError() const { return lastError; }
    inline eGPState getGPState() const { return gpState; }
    inline uint32_t getProfileID() const { return profileID; }
    inline edNetSessionTDU &getSessionDesc() { return sessionDesc; }
    inline int32_t getSessionProgress() const { return sessionProgress; }
    inline void resetSessionProgress() { sessionProgress = SPR_Idle; }
    inline const std::vector<edNetSessionMaster::SearchReply::Row> &
    getSessionResults() const {
        return sessionResults;
    }
    inline const edNetSessionTDU &getJoinedSession() const {
        return joinedSession;
    }
    inline uint32_t getHostedGameID() const { return hostedGameID; }
    inline bool areFriendIDsSynced() const { return bFriendIDsSynced; }
    inline void setFriendIDsSynced( const bool bValue ) {
        bFriendIDsSynced = bValue;
    }
    // GP::GetBuddyCount FUN_00634a10 / GP::GetBuddy FUN_006349a0
    inline const std::vector<edNetFriends::Friend> &getBuddies() const {
        return buddies;
    }
    inline edNetVoice &getVoice() { return voice; }

public:
    edNetGamespyManager();
    ~edNetGamespyManager();

    void initialize();
    void tick();
    void disconnect();

    int32_t resetConnect();
    int32_t resetConnectNewAccount();
    int32_t pollConnect();
    int32_t pollConnectCreateAccount();

    void setNick( const char *pNick );
    void setEmail( const char *pEmail );
    void setPassword( const char *pPassword );
    void setCDKey( const char *pCDKey );

    void denyFriendRequest();
    void acceptFriendRequest();
    void addFriend( P2PPlayer *pPlayer );
    bool isBuddy( const uint32_t profileID ) const;

    bool createSessionMultiChallenge( const edNetSessionTDU &desc );
    bool enumerateSessionsMultiIntraclub( const uint32_t clubID,
                                          const uint32_t maxResults );
    bool enumerateSessionsMultiInterclub( const uint32_t clubID,
                                          const uint32_t maxResults );
    bool enumerateSessionsMultiByID( const uint32_t gameID );
    bool
    enumerateSessionsMultiChallenge( const edNetChallengeSearchFilter &filter,
                                     const uint32_t maxResults );
    bool joinSessionMultiChallenge( const uint32_t gameID,
                                    const char *pPassword );
    void deleteSessionMultiChallenge();
    bool reportSessionRules();
    bool reportSessionSpot();
    void setClubStatus( const int32_t status );
    void updateSessionInfo( const uint16_t numPlayers,
                            const uint32_t gameState );
    bool onSessionMasterAction( edStore &message );

    void applyVoiceSettings();
    bool onVoicePacket( edStore &message );

private:
    eState state;
    eError lastError;
    eLoginMode loginMode;
    eGPState gpState;
    uint32_t profileID;
    bool bPollArmed;
    bool bPollCreateArmed;
    uint32_t pollStartTicks;

    bool bIdentityRequestSent;
    uint32_t connectGeneration;

    char nick[32];     // config +0xb0
    char password[32]; // config +0xd0
    char email[52];    // config +0xf0
    char cdKey[66];    // config +0x13a

    edNetSessionTDU sessionDesc; // +0xa10
    int32_t sessionProgress;     // Peer +0x3bc
    uint32_t sessionCounter;
    uint32_t hostedGameID; // +0xd10
    uint16_t hostedNumPlayers;
    uint32_t hostedGameState;
    uint32_t lastHeartbeatMs;
    uint32_t pendingJoinGameID;
    edNetSessionTDU joinedSession;
    std::vector<edNetSessionMaster::SearchReply::Row> sessionResults;

    std::vector<edNetFriends::Friend> buddies; // GP +0x4c
    bool bFriendIDsSynced;                     // +0xf87
    uint32_t friendRequestProfileID;           // +0xf98
    char friendRequestNick[0x80];              // +0xf9c
    char friendRequestText[0x80];              // +0x101c

    edNetVoice voice;           // +0x1bc
    uint8_t voicePacket[0x400]; // +0x1c0

private:
    bool startConnect();
    void tickSessionHeartbeat();
    void onIdentityReply( const edNetActionClient::Reply &reply );

    void sendBuddyRequest( const uint32_t profileID );
    void answerBuddyRequest( const bool bAccept );
    void requestBuddyList();
    void onBuddyRequest( const uint32_t fromProfileID );
    void onFriendsListed();

    static void OnVoiceCaptured( const int32_t sourceIndex,
                                 const uint8_t *pPacket,
                                 const int32_t packetSize,
                                 const uint16_t frameStamp );
};

extern edNetGamespyManager *gpEdNetGamespyManager;
