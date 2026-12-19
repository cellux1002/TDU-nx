#pragma once

#include "ai/ai_game_session.h"
#include <algorithm>
#include <atomic>

#include "core/color.h"
#include "core/ed_store.h"
#include "core/notifier.h"
#include "online/net/ed_net_action.h"
#include "online/net/ed_net_gps_tracker.h"
#include "online/net/ed_net_netbuffer.h"
#include "online/net/ed_net_proxy.h"
#include "online/net/ed_net_session_master.h"
#include "online/net/ed_net_socket.h"
#include "p2p_car.h"
#include "p2p_freeride_mgr.h"
#include "p2p_limits.h"
#include "p2p_net_stats.h"
#include "p2p_news_popup.h"
#include "replay_server_manager.h"
#include "p2p_transport.h"

class CP2PGameService;

inline void ReadMatrix( edStore &store, Matrix4x4f_t &matrix ) {
    // FUN_00418ec0
    for ( int32_t row = 0; row < 4; row++ ) {
        for ( int32_t column = 0; column < 4; column++ ) {
            matrix( row, column ) = store.readFloat();
        }
    }
}

inline void WriteMatrix( edStore &store, const Matrix4x4f_t &matrix ) {
    // FUN_00418f60
    for ( int32_t row = 0; row < 4; row++ ) {
        for ( int32_t column = 0; column < 4; column++ ) {
            store.writeFloat( matrix( row, column ) );
        }
    }
}

struct TimeOfDay;

// DAT_f85bc8
struct NetworkTimings {
    char Name[32];
    float QOSRetime;          // +0x20
    float QOSGameObjects;     // +0x24
    int32_t CorrectionActive; // +0x28
    float CorrectionDT;       // +0x2c
    bool bLoopbackActive;     // +0x30
    int32_t LoopbackSize;     // +0x34
    float RetimeDT;           // +0x38
};

static constexpr int32_t kNumNetworkTimings = 2;
extern NetworkTimings gNetworkTimings[kNumNetworkTimings];
extern int32_t gActiveNetworkTimings; // DAT_00f85bc0

struct BotNameLabel {
    float X;
    float Y;
    float Width;
    float Height;
    float Distance;
    int32_t Index;
};
OTDU_SIZE_MUST_MATCH( BotNameLabel, 0x18 );

// Session listener
class IP2PSessionListener {
public:
    virtual void onPlayerJoined( const int32_t playerIndex ) = 0;   // +0x00
    virtual void onPlayerRemoving( const int32_t playerIndex ) = 0; // +0x04
    virtual void onPlayerRemoved( const int32_t playerIndex ) = 0;  // +0x08
    virtual void onStartSignal( const int32_t gameMasterIndex ) {}  // +0x0c
    virtual bool onGameModeAction( const int32_t senderIndex,
                                   edStore &message,
                                   edStore &reply ) {
        return false;
    } // +0x10
    virtual void onActionAnswer( const int32_t senderIndex,
                                 const uint16_t requestCRC,
                                 const bool bAcked,
                                 edStore *pReply ) {}           // +0x14
    virtual void onSessionCreateOrJoin( const int32_t kind ) {} // +0x1c
    virtual void onSessionLost( const uint32_t gameID,
                                const int32_t reason ) = 0;      // +0x20
    virtual void onPlayerState( const int32_t playerIndex ) = 0; // +0x24
    virtual void onBecameGameMaster() = 0;                       // +0x28
};

struct ExtendedInfoGamespy {
    static constexpr uint32_t kBufferSize = 0x2c;

    edStore Store;
    uint64_t GamespyInfos = 0ull; // +0x30
    uint32_t PublicIP = 0u;       // +0x38
    uint16_t PublicPort = 0u;     // +0x3c
    uint32_t PrivateIP = 0u;      // +0x40
    uint16_t PrivatePort = 0u;    // +0x44
    uint8_t pBuffer[kBufferSize] = {};

    ExtendedInfoGamespy();
    ExtendedInfoGamespy( const ExtendedInfoGamespy & ) = delete;
    ExtendedInfoGamespy &operator=( const ExtendedInfoGamespy & ) = delete;

    void serialize();
    bool unserialize();
    bool unserialize( const uint8_t *pData, const uint32_t size );
    void copyFrom( const ExtendedInfoGamespy &other );

    inline edNetAddress getPublicAddress() const {
        return edNetAddress{ PublicIP, PublicPort };
    }
    inline edNetAddress getPrivateAddress() const {
        return edNetAddress{ PrivateIP, PrivatePort };
    }
};

// P2PPlayer
class P2PPlayer : public GameParticipant {
public:
    enum eState : int32_t {
        S_Inactive = 0,
        S_Joining = 1,
        S_WaitingStartSignal = 2,
        S_InGame = 3,
        S_Leaving = 4,
        S_Ranking = 5,
        S_KeptBySplit = 8
    };

    enum eFlags : uint8_t {
        F_Paused = 1 << 0,
        F_Lobby = 1 << 1,
        F_Playing = 1 << 2,
        F_Master = 1 << 3,
        F_Ready = 1 << 4,
        F_SimuMode = 1 << 7
    };

    static constexpr int32_t kNicknameLength = 16;
    static constexpr uint32_t kDescBufferSize = 0x100;
    static constexpr int32_t kNumPeers = kP2PMaxPlayers;
    static constexpr int32_t kMaxStrength = 50;

public:
    P2PPlayer();
    P2PPlayer( const P2PPlayer & ) = delete;
    P2PPlayer &operator=( const P2PPlayer & ) = delete;

    void serialize();
    bool unserialize( Matrix4x4f_t *pOutMatrix );

    inline edStore &getDesc() { return desc; }
    inline ExtendedInfoGamespy &getExtendedInfo() { return extInfo; }

    void activate( const edNetAddress &peerAddress, const bool bMaster );
    void setupForP2PLogin( const edNetSessionClientDesc &session );

    inline int32_t getRemoteSlotIndex() const { return remoteSlotIndex; }
    inline void setAddress( const edNetAddress &value ) { address = value; }
    inline void setLocal( const bool bValue ) { bLocal = bValue; }
    inline void setReachable( const bool bValue ) { bReachable = bValue; }
    inline void setNatNegotiated( const bool bValue ) {
        bNatNegotiated = bValue;
    }
    inline void setUserID( const uint32_t value ) { userID = value; }
    inline void setNickname( const char *pValue ) {
        strncpy( pNickname, pValue, kNicknameLength );
        pNickname[kNicknameLength] = '\0';
    }
    inline uint8_t getFlags() const { return flags; }
    inline void setFlags( const uint8_t value ) { flags = value; }
    inline uint32_t getLastReceiveTick() const { return lastReceiveTick; }
    inline void setLastReceiveTick( const uint32_t tick ) {
        lastReceiveTick = tick;
    }
    inline void setNatType( const int32_t value ) { natType = value; }
    inline void setCountry( const int32_t value ) { country = value; }
    inline void setLevel( const int32_t value ) { level = value; }

    bool isActive() const override { return bActive; }
    bool isMaster() const override { return hasFlag( F_Master ); }
    bool isInLobby() const override { return hasFlag( F_Lobby ); }
    void addToWorld() override {}
    void removeFromWorld() override;
    char *getName() override { return pNickname; }
    CarState *getCarState() const override { return car.getCarState(); }

    void notifyRemoveCarState();
    Matrix4x4f_t getCarTransform() const;

    inline CP2PCar &getCar() { return car; }
    inline const CP2PCar &getCar() const { return car; }
    inline P2PReplicationState &getReplication() { return replication; }
    inline P2PNetStats &getNetStats() { return netStats; }
    inline const P2PNetStats &getNetStats() const { return netStats; }
    inline void addProbeAnswer() { probeAnswerCount++; }
    inline uint32_t getProbeAnswerCount() const { return probeAnswerCount; }
    inline uint32_t getLastProbeTick() const { return lastProbeTick; }
    inline void setLastProbeTick( const uint32_t tick ) {
        lastProbeTick = tick;
    }
    inline int32_t getSlotIndex() const { return slotIndex; }
    inline bool isPausedGhost() const { return bPausedGhost; }
    inline void setPausedGhost( const bool bValue ) { bPausedGhost = bValue; }
    inline const Eigen::Vector4f &getLastKnownPosition() const {
        return lastKnownPosition;
    }
    inline uint32_t getViewpointSendTick() const { return viewpointSendTick; }
    inline void setViewpointSendTick( const uint32_t tick ) {
        viewpointSendTick = tick;
    }
    inline void setLastKnownPosition( const Eigen::Vector4f &value ) {
        lastKnownPosition = value;
    }
    inline uint32_t getLobbyScore() const { return lobbyScore; }
    inline int32_t getGroupIndex() const { return groupIndex; }
    inline void setGroupIndex( const int32_t value ) { groupIndex = value; }
    inline const Eigen::Vector4f &getFreeRidePosition() const {
        return freeRidePosition;
    }
    inline void setFreeRidePosition( const Eigen::Vector4f &value ) {
        freeRidePosition = value;
    }
    inline int32_t getStrength( const int32_t peer ) const {
        return strength[peer];
    }
    inline bool isLockedWith( const int32_t peer ) const {
        return bLocked[peer];
    }
    inline void setLockedWith( const int32_t peer, const bool bValue ) {
        bLocked[peer] = bValue;
    }
    inline uint32_t getElectConfirmTick() const { return electConfirmTick; }
    inline void setElectConfirmTick( const uint32_t tick ) {
        electConfirmTick = tick;
    }
    inline void addStrength( const int32_t peer, const int32_t delta ) {
        // FUN_0085feb0 / FUN_0085fe80
        strength[peer] = std::clamp( strength[peer] + delta, 0, kMaxStrength );
    }
    inline void clearPeer( const int32_t peer ) {
        strength[peer] = 0;
        bLocked[peer] = false;
    }
    inline uint32_t getNextStrengthTick() const { return nextStrengthTick; }
    inline void setNextStrengthTick( const uint32_t tick ) {
        nextStrengthTick = tick;
    }
    inline void setLobbyScore( const uint32_t value ) { lobbyScore = value; }
    inline void setICERank( const uint64_t value ) { iceRank = value; }
    inline uint64_t getICERank() const { return iceRank; }
    inline uint32_t getGamespyProfileID() const { return gamespyProfileID; }
    inline void setGamespyProfileID( const uint32_t value ) {
        gamespyProfileID = value;
    }
    inline int32_t getAIGroup() const { return aiGroup; }
    inline void setAIGroup( const int32_t value ) { aiGroup = value; }
    inline bool isAIGroupLeader() const { return bAIGroupLeader; }
    inline void setAIGroupLeader( const bool bValue ) {
        bAIGroupLeader = bValue;
    }
    inline int32_t getAIGroupMemberCount() const { return aiGroupMemberCount; }
    inline void setAIGroupMemberCount( const int32_t value ) {
        aiGroupMemberCount = value;
    }

    void reset();

    inline bool isLocal() const { return bLocal; }
    inline bool isPaused() const { return hasFlag( F_Paused ); }
    inline bool isPlaying() const { return hasFlag( F_Playing ); }
    inline bool isReady() const { return hasFlag( F_Ready ); }
    inline bool isSimuMode() const { return hasFlag( F_SimuMode ); }
    inline int32_t getLevel() const { return level; }
    inline int32_t getCountry() const { return country; }
    inline bool isReachable() const { return bReachable; }
    inline uint32_t getRelayFallbackTick() const { return relayFallbackTick; }
    inline uint32_t getLastCheckTick() const { return lastCheckTick; }
    inline void setLastCheckTick( const uint32_t tick ) {
        lastCheckTick = tick;
    }
    inline int32_t getNatType() const { return natType; }
    inline uint32_t getUserID() const { return userID; }
    inline const edNetAddress &getAddress() const { return address; }

    inline void setMaster( const bool bValue ) { setFlag( F_Master, bValue ); }
    inline void setPlaying( const bool bValue ) {
        setFlag( F_Playing, bValue );
    }
    inline void setInLobby( const bool bValue ) { setFlag( F_Lobby, bValue ); }
    inline void setPaused( const bool bValue ) { setFlag( F_Paused, bValue ); }
    inline bool isIgnored() const { return bIgnored; }
    inline void toggleIgnored() { bIgnored = !bIgnored; }
    inline void setReady( const bool bValue ) { setFlag( F_Ready, bValue ); }
    inline void setSimuMode( const bool bValue ) {
        setFlag( F_SimuMode, bValue );
    }

    inline void bindService( CP2PGameService *pOwner, const int32_t index ) {
        pService = pOwner;
        slotIndex = index;
    }

private:
    edNetAddress address;                    // +0x34 / +0x38
    uint16_t netClientVersion;               // +0x70 [?]
    edStore desc;                            // +0x74
    uint8_t pDescBuffer[kDescBufferSize];    // +0xa4
    P2PPlayerNetStats netStats;              // +0x1a8
    P2PReplicationState replication;         // +0x2100
    CP2PCar car;                             // +0x1d90
    int32_t aiGroup;                         // +0x2044
    bool bAIGroupLeader;                     // +0x2048
    int32_t aiGroupMemberCount;              // +0x204c
    std::array<int32_t, kNumPeers> strength; // +0x2050
    std::array<bool, kNumPeers> bLocked;     // +0x2090
    int32_t groupIndex;                      // +0x20a0
    Eigen::Vector4f freeRidePosition;        // +0x20b0
    uint32_t electConfirmTick;               // +0x20c0
    uint32_t nextStrengthTick;               // +0x20cc
    bool bPausedGhost;                       // +0x20dc
    Eigen::Vector4f lastKnownPosition;       // +0x21d0
    uint32_t viewpointSendTick;              // +0x21e0
    int32_t country;                         // +0x20d8
    int32_t slotIndex;                       // +0x21a4
    int32_t remoteSlotIndex;                 // +0x21e4
    uint64_t iceRank;                        // +0x24b8
    uint32_t gamespyProfileID;               // +0x24c0
    ExtendedInfoGamespy extInfo;             // +0x24c8
    bool bActive;                            // +0x20d0
    bool bLocal;                             // +0x20d1
    bool bNatNegotiated;                     // +0x20d2
    int32_t level;                           // +0x20d4
    uint32_t probeAnswerCount;               // +0x20e4
    uint32_t lastProbeTick;                  // +0x20e8
    uint8_t flags;                           // +0x20dd
    int32_t natType;                         // +0x20e0
    char pNickname[kNicknameLength + 1];     // +0x20ec
    uint32_t userID;                         // +0x20fc
    CP2PGameService *pService;               // +0x21a0
    uint32_t lastReceiveTick;                // +0x21a8
    bool bReachable;                         // +0x24ac
    bool bIgnored;                           // +0x24c4
    uint32_t lastCheckTick;                  // +0x24b0
    uint32_t lobbyScore;                     // +0x24b4
    // OpenTDU addition: relay fallback deadline (P2P_RELAY_FALLBACK_DT).
    uint32_t relayFallbackTick;

private:
    inline bool hasFlag( const eFlags flag ) const {
        return ( flags & flag ) != 0;
    }
    inline void setFlag( const eFlags flag, const bool bValue ) {
        flags = bValue ? ( flags | flag ) : ( flags & ~flag );
    }
};

static constexpr const char *kFreeRideProtocolName =
    "TestDriveV2.30"; // DAT_f85d08
static constexpr int32_t kClubSessionMaxPlayers = 16;
static constexpr float kClubSessionBBoxMin = 1000.0f; // DAT_00f41718
static constexpr float kClubSessionBBoxMax = 2000.0f; // DAT_00f419a8

uint32_t GetLocalUserID();
void BuildLocalGamespyKeys( edNetGamespyKeys &outKeys );

class CP2PGameService : public IReplayStreamListener {
public:
    static constexpr uint16_t kDefaultPort = 8889;
    static constexpr int32_t kMaxPlayers = kP2PMaxPlayers;
    static constexpr int32_t kDefaultMaxPlayers = 8;
    static constexpr int32_t kFreeRideMaxPlayers = kP2PRetailMaxPlayers;
    static constexpr int32_t kRelayedFreeRideMaxPlayers = kP2PMaxPlayers;
    static constexpr int32_t kNumBotNameLabels = 16;
    static constexpr int32_t kChallengeNameLength = 32;
    static constexpr int32_t kCheckKickPopupUserData = 0x7e;
    static constexpr int32_t kCheckPopupDatabaseIndex = 0xb;
    static constexpr uint64_t kCheckBadPhysMessage = 0x5c6a9cull;
    static constexpr uint64_t kCheckInvalidPackMessage = 0x5df13cull;
    static constexpr const char *kCheckBadPhysDefaultMessage =
        "_Vous avez ete deconnecte suite a une incoherence de donnees du "
        "jeu"; // DAT_f24ca8
    static constexpr const char *kCheckInvalidPackDefaultMessage =
        "_Votre contenu telecharge n'a pas ete enregistre, vous allez etre "
        "deconnecte"; // DAT_f24cf0

    enum eSessionMode : int32_t {
        SM_None = -1,
        SM_FromLobbyList = 0,
        SM_FromIsolateList = 1,
        SM_FromIsolateListKeepCarstate = 2,
        SM_FromCurrentList = 3,
        SM_FromCurrentListKeepCarstate = 4,
        SM_CreateP2P = 5,
        SM_JoinP2P = 6,
        SM_GameMasterQuery = 7,
        SM_ClearSession = 8
    };

    enum eGameState : int32_t {
        GS_None = -1,
        GS_Ready = 0,
        GS_P2PLoginInFlight = 1,
        GS_JoinFailed = 2
    };

public:
    inline edNetSocket &getSocket() { return socket; }
    inline P2PNewsPopup &getNewsPopup() { return newsPopup; }
    inline ReplayServerManager &getReplayServer() { return replayServer; }
    void resetSpeedSamples();
    int32_t getFreeRideMaxPlayers() const;
    int32_t getMaxRemoteCars() const;
    bool hasRemoteCarBudget();
    inline edNetProxy &getProxy() { return proxy; }
    inline edNetActionClient &getActionClient() { return actionClient; }
    inline edNetNetBufferClient &getNetBufferClient() {
        return netBufferClient;
    }
    inline edNetNetBufferBank &getNetBufferBank() { return netBufferBank; }
    inline void setTransport( IP2PTransport *pValue ) {
        pTransport = ( pValue != nullptr ) ? pValue : &directTransport;
    }
    inline void setProxyHostInterface( edNetProxyListener *pListener ) {
        pProxyHostInterface = pListener;
    }
    inline edNetProxyListener *getProxyHostInterface() const {
        return pProxyHostInterface;
    }

    inline bool isRefreshEnabled() const { return bRefreshEnabled; }
    inline int32_t getMaxPlayers() const { return maxPlayers; }
    inline int32_t getSessionPlayerCount() const { return sessionPlayerCount; }
    inline bool isInSession() const {
        // FUN_00406f50
        return sessionPlayerCount > 0 && bRefreshEnabled;
    }
    inline int32_t getLocalPlayerIndex() const { return localPlayerIndex; }
    inline bool isClubSessionActive() const { return bClubSessionActive; }
    inline bool isProbeInProgress() const { return bProbeInProgress; }
    inline void setClubSessionActive( const bool bActive ) {
        bClubSessionActive = bActive;
    }
    inline int32_t getSessionMode() const { return sessionMode; }
    inline uint32_t getGameID() const { return gameID; }
    inline int32_t getGameMasterIndex() const { return gameMasterIndex; }
    inline bool isGameMasterConfirmed() const { return bGameMasterConfirmed; }
    inline bool isSessionIsolated() const { return bIsolated; }
    inline int32_t getKeepAliveTolerance() const { return keepAliveTolerance; }
    inline void setSpectatedPlayerIndex( const int32_t index ) {
        spectatedPlayerIndex = index;
    }
    inline void setSessionListener( IP2PSessionListener *pListener ) {
        pSessionListener = pListener;
    }
    inline void setSecondaryListener( IP2PSessionListener *pListener ) {
        pSecondaryListener = pListener;
    }
    inline IP2PSessionListener *getSessionListener() const {
        return pSessionListener;
    }
    inline void setGameState( const int32_t state ) { gameState = state; }
    inline int32_t getGameState() const { return gameState; }
    inline void setCorrectionMode( const int32_t mode ) {
        qosConfig.CorrectionActive = mode;
    }
    inline uint64_t getLocalICERank() const { return localICERank; }
    inline void setLocalICERank( const uint64_t value ) {
        localICERank = value;
    }
    inline int32_t getICLaunchPlayerCount() const {
        return icLaunchPlayerCount;
    }
    inline void setICLaunchPlayerCount( const int32_t value ) {
        icLaunchPlayerCount = value;
    }

    inline int32_t getNumTrackUsers() const { return numTrackUsers; }
    inline const edNetGPSTracker::TrackUser &
    getTrackUser( const int32_t index ) const {
        return trackUsers[index];
    }
    inline const uint8_t *getPlayerDensityMap() const {
        return playerDensityMap.data();
    }
    inline uint32_t getDensityMapNumPlayers() const {
        return densityMapNumPlayers;
    }
    inline int32_t getSpotDensityNumSpots() const {
        return spotDensityNumSpots;
    }
    inline int32_t getSpotDensityMaxGames() const {
        return spotDensityMaxGames;
    }
    inline uint8_t getSpotDensity( const int32_t worldIndex ) const {
        return spotDensity[worldIndex];
    }
    inline const char *getSessionChallengeName() const {
        return pSessionChallengeName;
    }
    inline void setSessionChallengeName( const char *pName ) {
        strncpy( pSessionChallengeName, pName, kChallengeNameLength );
        pSessionChallengeName[kChallengeNameLength] = '\0';
    }
    inline void setLobbying( const bool bValue ) { bIsLobbying = bValue; }
    inline bool isLobbying() const { return bIsLobbying; }
    inline void setSessionSpotHashcode( const uint64_t hashcode ) {
        sessionSpotHashcode = hashcode;
    }
    inline bool consumeTrackUsersDirty() {
        const bool bDirty = bTrackUsersDirty;
        bTrackUsersDirty = false;
        return bDirty;
    }

    inline P2PPlayer *getPlayer( const int32_t index ) {
        return ( index < 0 || index >= kMaxPlayers ) ? nullptr
                                                     : &players[index];
    }
    inline P2PPlayer *getLocalPlayer() { return getPlayer( localPlayerIndex ); }
    inline int32_t getSpectatedPlayerIndex() const {
        return spectatedPlayerIndex;
    }

    inline bool isGhostingDisabled() const {
        // FUN_00418c80
        return bGhostingDisabled;
    }
    inline void setGhostingDisabled( const bool bValue ) {
        // FUN_00418c70
        bGhostingDisabled = bValue;
    }
    inline bool isRemoteCarInstallAllowed() const {
        return bRemoteCarInstallAllowed;
    }
    inline void setRemoteCarInstallAllowed( const bool bValue ) {
        bRemoteCarInstallAllowed = bValue;
    }
    inline PhysicsDrivingControl &getCarReceiver() { return carReceiver; }
    inline PhysicsDrivingControl &getCarSender() { return carSender; }
    inline P2PCorrectionRecord &getCorrection( const int32_t index ) {
        return correctionRecords[index];
    }
    inline P2PPoseRing &getPoseRing( const int32_t index ) {
        return poseRings[index];
    }
    inline std::recursive_mutex &getReplicationMutex() {
        return replicationMutex;
    }

public:
    CP2PGameService();

    bool init();
    void term();
    void refresh();
    void pollSocket();

    bool changeSessionMode( const int32_t mode );
    void setPlayersPhotoMode( const bool bPhotoMode );
    inline edNetSessionBlackListTable &getSessionBlackList() {
        return sessionBlackList;
    }
    void sendLeavingPlayer();
    void setKeepAliveTolerance( const int32_t tolerance );
    int32_t countPlayersInState( const int32_t state );
    bool sendMessageToPlayer( const int32_t index, const edStore &message );
    bool sendMessageToOthers( const edStore &message );
    bool sendActionToPlayer( const int32_t index,
                             const edStore &message,
                             const uint32_t intervalMs,
                             const uint32_t retries );
    bool sendSimpleActionToPlayer( const int32_t index, const uint16_t crc );
    bool sendUnreliableToPlayer( const int32_t index, const edStore &message );
    inline bool sendActionToPlayer( const int32_t index,
                                    const edStore &message ) {
        return sendActionToPlayer( index, message,
                                   edNetActionClient::DefaultIntervalMs,
                                   edNetActionClient::DefaultRetries );
    }
    int32_t sendActionToOthers( const edStore &message,
                                const int32_t exceptIndex,
                                const uint32_t intervalMs,
                                const uint32_t retries );
    bool uninstallPlayer( const int32_t index );
    inline int32_t sendActionToOthers( const edStore &message ) {
        return sendActionToOthers( message, -1,
                                   edNetActionClient::DefaultIntervalMs,
                                   edNetActionClient::DefaultRetries );
    }
    int32_t onGameSessionEvent( const int32_t eventID );
    void resetCorrection( const int32_t index );
    void resetAllCorrections();
    void resetRanks();
    void addRankPoints();
    void dropGameMasters();
    inline void markInstallStart() {
        // FUN_0042e1c0
        installStartTick = GetTimeMs();
    }
    inline uint32_t getInstallStartTick() const { return installStartTick; }
    int32_t countPlayersWithCar();
    P2PPlayer *findPlayerByUserID( const uint32_t userID );

    void setNetClock( const uint32_t serverTimeSeconds );
    void getSessionTimeOfDay( TimeOfDay &outTime ) const;
    void startProxy( const edNetAddress &orbAddress );
    void stopProxy();
    bool sendPlayerState();
    bool hasGameMaster();
    bool callGameMaster( const edStore &message,
                         const uint32_t intervalMs,
                         const uint32_t retries );

    // clobby::r_declare_event payload (FUN_0087fbe0)
    struct LobbyEventParams {
        uint32_t Values[5] = {};
        uint64_t Value64[2] = {};
        int32_t Value = 0;
    };
    bool declareEvent( const uint16_t eventID, const LobbyEventParams &params );
    bool uninstallRemoteCar( const int32_t index );
    void installDeclaredCar( const int32_t index,
                             const LobbyEventParams &params );
    inline Notifiable &getGameDataNotifiable() { return gameDataNotifiable; }
    inline bool isRaceLaunched() const { return bRaceLaunched; }
    inline void setRaceLaunched( const bool bValue ) { bRaceLaunched = bValue; }
    int32_t sendUnreliableToOthers( const edStore &message );
    uint32_t getNetTimeMs() const;
    static uint32_t GetTimeMs();
    static double GetTimeSeconds();
    float getPeerRoundTripSeconds( const int32_t index ) const;
    float getPeerRoundTripDeviation( const int32_t index ) const;
    float getPeerRoundTripMean( const int32_t index ) const;
    float getPeerRoundTripVariance( const int32_t index ) const;

    void sendPosToOthers( const bool bLobby );
    void attachLocalCar( CarState *pCarState );
    void sendCarHasChanged( const int32_t carID,
                            const int32_t paint,
                            const int32_t rim,
                            const int32_t interior );
    void sendHonk();
    void sendLightSignals( const uint8_t signals ); // OTDU_ADDITION
    void queueUnreliableSend( const int32_t index, const edStore &message );
    inline void setGameID( const uint32_t value ) { gameID = value; }
    inline char *getSessionPassword() { return sessionPassword; } // vt +0x38
    inline void setHostAddress( const edNetAddress &value ) {
        hostAddress = value;
    }
    inline void setMaxPlayers( const int32_t value ) {
        maxPlayers = std::clamp( value, 0, kMaxPlayers );
    }

    bool sendToGameMaster( const edStore &message );
    bool sendToGPSTracker( const edStore &message );
    bool sendToUserMap( const edStore &message );
    void clearTrackUsers();
    void resetTrackerTables();
    bool sendGetSessionInfos( const uint32_t gameID );
    void sendPlayerInfosUpdate( const edNetCreateOrJoinExtraInfos &infos );

public:
    // e_new_config
    struct QoSConfig {
        float RetimeBandwidth = 0.0f;      // +0x2e7f4
        float GameObjectsBandwidth = 0.0f; // +0x2e7f8
        float Unknown0 = 0.0f;             // +0x2e7fc
        float CorrectionDT = 0.0f;         // +0x2e800
        float Unknown1 = 0.0f;             // +0x2e804
        float RetimeDT = 0.0f;             // +0x2e808
        float CorrectionRange = 0.0f;      // +0x2e80c
        int32_t DebugMode = 0;             // +0x2e814
        int32_t CorrectionActive = 0;      // +0x2e818
    };

    inline const QoSConfig &getQoSConfig() const { return qosConfig; }

public:
    CP2PFreeRideMgr FreeRideMgr;                               // +0x29a00
    bool bNameTagGateScreenshot;                               // +0x2e5dc
    bool bNameTagGateCinematic;                                // +0x2e5dd
    bool bNameTagGateMission;                                  // +0x2e5de
    std::array<BotNameLabel, kNumBotNameLabels> BotNameLabels; // +0x2e5e0
    std::array<BotNameLabel, kMaxPlayers> PlayerNameLabels;

private:
    static constexpr uint32_t kRemoteCarBudgetIntervalMs = 500u;
    static constexpr float kRemoteCarSwapHysteresisSq = 1.5f * 1.5f;
    uint32_t nextRemoteCarBudgetTick = 0u;

public:
private:
    edNetSocket socket;                      // +0x7c
    edNetProxy proxy;                        // +0x718
    edNetProxyListener *pProxyHostInterface; // +0x82c
    edNetActionClient actionClient;          // +0x26b94
    edNetNetBufferClient netBufferClient;    // +0x3e86c
    edNetNetBufferBank netBufferBank;        // 0x0102b428
    P2PDirectTransport directTransport;
    IP2PTransport *pTransport;

    bool bRefreshEnabled;                                            // +0x78
    bool bClubSessionActive;                                         // +0x3f4b9
    bool bGhostingDisabled;                                          // +0x79
    int32_t sessionMode;                                             // +0x8c4
    bool bIsLobbying;                                                // +0x8c8
    Notifiable gameDataNotifiable;                                   // +0x5c
    bool bRaceLaunched;                                              // +0x3f458
    int32_t gameState;                                               // +0x8cc
    std::array<P2PPlayer, kMaxPlayers> players;                      // +0x1a80
    char sessionPassword[edNetSessionTDU::kPasswordLength + 1] = {}; // +0x2e7e1
    int32_t localPlayerIndex;                                        // +0x26b80
    int32_t spectatedPlayerIndex;                                    // +0x26b84
    int32_t incomingPlayerCount;                                     // +0x26b88
    int32_t sessionPlayerCount;                                      // +0x26b8c
    int32_t gameMasterIndex;                                         // +0x26b90
    int32_t keepAliveTolerance;                                      // +0x28a00
    uint32_t gameID;                                                 // +0x28a04
    edNetSessionBlackListTable sessionBlackList;                     // +0x28b38
    edNetAddress hostAddress;                                        // +0x2bcc8
    uint32_t sessionUpdateTick;                                      // +0x2bd08
    bool bIsolated;                                                  // +0x2bd0c
    IP2PSessionListener *pSessionListener;                           // +0x2efb8
    IP2PSessionListener *pSecondaryListener;                         // +0x2efbc
    uint32_t netClockLocalMs;                                        // +0x2efd0
    uint32_t netClockServerMs;                                       // +0x2efd4
    uint32_t densityUpdateTick;                                      // +0x2efd8
    bool bGameMasterConfirmed;                                       // +0x2efdc
    uint32_t probeStartTick;                                         // +0x2efe8
    bool bP2PLoginInProgress;                                        // +0x2efec
    bool bProbeInProgress;                                           // +0x2efed
    uint64_t localICERank;                                           // +0x30bd0
    int32_t icLaunchPlayerCount;                                     // +0x30bd8
    int32_t maxPlayers;                                              // +0x30ca0
    P2PCarReceiver carReceiver;                                      // +0x28324
    P2PCarSender carSender;                                          // +0x28334
    std::array<P2PCorrectionRecord, kMaxPlayers> correctionRecords;  // +0x30cb0
    std::array<P2PPoseRing, kMaxPlayers> poseRings;                  // +0x349b0
    bool bRemoteCarInstallAllowed;                                   // +0x3eeac
    P2PNetStats netStats;                                            // +0x2eff0
    std::recursive_mutex replicationMutex;                           // +0x3f45c

    std::array<uint8_t, edNetGPSTracker::kDensityMapSize>
        playerDensityMap; // +0x2c36c
    std::array<uint8_t, edNetSessionMaster::SessionDensityReply::kMaxBufferSize>
        spotDensity;                  // +0x2c8b5
    int32_t densityMapUnknown;        // +0x2ce30
    uint32_t densityMapNumPlayers;    // +0x2ce34
    int32_t spotDensityMaxGames;      // +0x2ce38
    int32_t spotDensityNumSpots;      // +0x2ce3c
    P2PNewsPopup newsPopup;           // +0x2ce40
    ReplayServerManager replayServer; // +0x38c70
    bool bReplayStreamCreator;        // +0x3e868
    int32_t numTrackUsers;            // +0x2e0c8
    std::array<edNetGPSTracker::TrackUser, edNetGPSTracker::kMaxTrackUsers>
        trackUsers;                                       // +0x2e0d0
    char pSessionChallengeName[kChallengeNameLength + 1]; // +0x30c71
    uint64_t sessionSpotHashcode;                         // +0x30c98
    uint32_t installStartTick;                            // +0x3f4bc
    bool bCheckInvalidPack;                               // +0x3f4c0
    uint32_t checkKickTick;                               // +0x3f4c4
    static constexpr uint32_t kNumSpeedSamples = 6;
    Eigen::Vector4f speedSamplePrevPosition;     // +0x30be0
    Eigen::Vector4f speedSamplePosition;         // +0x30bf0
    int32_t speedSampleCarID;                    // +0x30c00
    uint32_t speedSampleLastTick;                // +0x30c04
    uint32_t speedSampleStartTick;               // +0x30c08
    float speedSampleSpeeds[kNumSpeedSamples];   // +0x30c0c
    float speedSampleHeights[kNumSpeedSamples];  // +0x30c24
    uint32_t speedSampleTicks[kNumSpeedSamples]; // +0x30c3c
    float speedSamplePeaks[3];                   // +0x30c54
    float speedSampleSessionPeaks[3];            // +0x30c60
    uint32_t speedSampleIndex;                   // +0x30c6c
    bool bSpeedSamplesReady;                     // +0x30c70
    bool bTrackUsersDirty;                       // +0x3f4b8
    double lastTrackUsersSeconds;                // DAT_016a2d38
    double lastSessionDensitySeconds;            // DAT_016a2d3c
    double lastDensityMapSeconds;                // DAT_016a2d40

private:
    // A message built on the physics thread, sent by refresh()
    struct QueuedSend {
        static constexpr uint32_t kCapacity = 0x100;
        static constexpr int32_t kToCarPeers = -1;

        int32_t Destination = kToCarPeers;
        uint32_t Size = 0u;
        std::array<uint8_t, kCapacity> Data = {};
    };

    static constexpr uint32_t kKeepAliveIntervalMs = 3000;
    static constexpr uint32_t kQoSUpdateIntervalMs = 100;
    static constexpr uint32_t kSessionInfosLifetimeMs = 5000;
    static constexpr uint32_t kSessionInfosCapacity = 0x4000;
    static_assert( kSessionInfosCapacity >=
                   kMaxPlayers * ( P2PPlayer::kDescBufferSize + 8 ) );
    static constexpr uint32_t kLoginIntervalMs = 250;
    static constexpr uint32_t kLoginRetries = 20;
    static constexpr uint32_t kSessionEventIntervalMs = 1000;
    static constexpr uint32_t kSessionEventRetries = 10;
    static constexpr uint32_t kGameMessageIntervalMs = 250;
    static constexpr uint32_t kGameMessageRetries = 20;
    static constexpr uint32_t kSessionModeKeepAliveGraceMs = 3000;
    static constexpr uint8_t kCheckedPlayerCarStateFlags = 0xb;
    static constexpr uint32_t kSessionUpdateIntervalMs = 3000;
    static constexpr uint32_t kGetSessionInfosIntervalMs = 1000;
    static constexpr uint32_t kGetSessionInfosRetries = 2;

private:
    std::array<uint8_t, kSessionInfosCapacity> sessionInfosDownload;
    QoSConfig qosConfig;      // +0x2e7f4
    uint32_t lastQoSUpdateMs; // +0x38c68
    uint32_t loginStartTick;  // DAT_010e7600
    std::mutex queuedSendsMutex;
    std::vector<QueuedSend> queuedSends;

private:
    friend class P2PPlayerNetStats;
    friend class CP2PFreeRideMgr;
    friend class GameObjectDico;

    bool onServiceMessage( const edNetAddress &source, edStore &message );
    bool onIncomingAction( edNetActionClient::Request &request );
    void refreshTrackerPolls();
    void refreshSpotDensity();
    bool sendSessionDensityRequest();
    bool sendDensityMapRequest();
    bool sendTrackUsersRequest( const Eigen::Vector4f &position );
    bool onTrackUsers( edStore &message );
    bool onDensityMap( edStore &message );
    bool onSessionDensity( edStore &message );
    bool onP2PLogin( edNetActionClient::Request &request,
                     const int32_t senderIndex );
    bool onIncomingPlayer( edNetActionClient::Request &request );
    bool onKeepAlive( edStore &message, const int32_t senderIndex );
    bool onLeavingPlayer( edStore &message, const int32_t senderIndex );
    bool onPlayerState( edStore &message, const int32_t senderIndex );
    bool onNewConfig( edStore &message, const int32_t senderIndex );
    bool onPlayerPos( edStore &message,
                      const int32_t senderIndex,
                      const bool bLobby );
    bool onCarHasChanged( edStore &message, const int32_t senderIndex );
    bool onPlayerHonking( edStore &message );
    bool onPlayerLights( edStore &message ); // OTDU_ADDITION
    bool onChatMessage( edStore &message );
    bool onPlayerWindows( edStore &message );
    bool onWeatherSync( edStore &message );
    bool onViewpointUpdate( edStore &message, const int32_t senderIndex );
    void sendViewpointUpdate( P2PPlayer &local );
    void refreshViewpoint();
    bool onCarStateMessage( edStore &message,
                            const uint16_t messageID,
                            const int32_t senderIndex );
    bool onRequestNatForward( edStore &message );
    bool onIamTheNewGameMaster( edStore &message, const int32_t senderIndex );
    bool onRoundTripRequest( edStore &message, const int32_t senderIndex );
    bool onRoundTripAnswer( edStore &message, const int32_t senderIndex );
    bool onP2PProbeRequest( edStore &message, const int32_t senderIndex );
    bool onP2PProbeAnswer( edStore &message, const int32_t senderIndex );
    int32_t countProbedPlayers();
    void tickProbe();
    bool onGameObjectDico( edStore &message, const int32_t senderIndex );
    bool onCheckThisPlayerRequest( edStore &message,
                                   const int32_t senderIndex );
    bool onDeclareEvent( edStore &message );
    bool onDeclarePlayerState( edStore &message, const int32_t senderIndex );
    bool onStartSignal( edStore &message, const int32_t senderIndex );
    bool onCheckThisPlayerAnswer( edStore &message, const int32_t senderIndex );
    bool onNotifyNews( edStore &message );
    bool onOpenReplayStreamCmd( edNetActionClient::Request &request );
    bool onCloseReplayStreamCmd( edNetActionClient::Request &request );
    void sendReplayStreamCmd( const uint16_t messageID );
    void tickDebugReplayStream();
    void onReplayStreamOpened( const int32_t error ) override;
    void onReplayStreamCreated( const int32_t error ) override;
    void onReplayStreamClosed( const int32_t error ) override;
    bool onCheckMessage( edStore &message, const uint16_t messageID );
    void onCheckPhysAndPack( const int32_t userID,
                             const int32_t mode,
                             const int32_t withAddonKey );
    void refreshCheckKick();
    void refreshSpeedSamples();
    void dropOffline();
    void sendCheckThisPlayer( const int32_t index );
    void snapUnreachablePlayer( const int32_t index,
                                const Matrix4x4f_t &transform );
    bool onNotify( edStore &message );
    void sendUpdateFreeRide();
    void sendUpdateClubSession();
    void fillSessionExtraInfos( edNetSessionFreeRide &session,
                                const int32_t maxPlayers );

    bool queryP2PLogin( const edNetAddress &host,
                        const edNetSessionClientDesc &session,
                        const uint32_t sessionGameID,
                        P2PPlayer &loginPlayer );
    void onP2PLoginAnswer( const edNetActionClient::Reply &reply,
                           const edNetAddress &host );
    void onSessionInfos( const edNetAddress &host, edStore &infos );
    void onJoinSessionFailed( const int32_t code );
    uint32_t buildSessionInfos( const int32_t joinerIndex,
                                uint8_t *pBuffer,
                                const uint32_t netTime );

    void installPlayer( const int32_t index,
                        const edNetSessionClientDesc &desc,
                        const bool bMaster );
    void activatePlayer( const int32_t index,
                         const edNetAddress &peerAddress,
                         const bool bMaster );
    void resetSlot( const int32_t index );
    void newGameMasterRequired();
    void makeLocalSessionDesc( edNetSessionClientDesc &outDesc );

    int32_t findIndexByAddress( const edNetAddress &peerAddress );
    int32_t findIndexByUserID( const uint32_t userID );
    int32_t findFreeSlot();
    bool isLocalGameMaster();
    void onActionComplete( const edNetAddress &destination,
                           const uint16_t requestCRC,
                           const edNetActionClient::Reply &reply );
    bool sendToPeer(
        const edNetAddress &destination,
        const edStore &message,
        const bool bReliable,
        const uint32_t intervalMs = edNetActionClient::DefaultIntervalMs,
        const uint32_t retries = edNetActionClient::DefaultRetries,
        edNetActionClient::Callback_t callback = {} );
    int32_t sendUnreliableToCarPeers( const edStore &message );
    void flushQueuedSends();
    int32_t sendActionToLockedPlayers( const edStore &message );
    bool sendIncomingPlayer( const int32_t index );
    void sendDirectProbes( const edStore &keepAlive );
    void refreshRemoteCarBudget();
    void sendKeepAlive();
    void sendNewConfig();
    void splitQoSBandwidth();
    void tickDebugSession();
    void refreshRelayedPeers();

    void clearCurrentSession();
    void resetSession();
    void desactivateIsolatedPlayers( const bool bKeepCarState );
    int32_t installSessionResources();
    bool areSessionResourcesInstalled();
    void validateInstalledResources();
    bool sendLeavingPlayerTo( const int32_t index );
    void sendIamTheNewGameMaster();
};

extern CP2PGameService *gpCP2PGameService;

#ifdef OTDU_DEVBUILD
extern std::atomic<uint32_t> gDebugP2PNameTagsDrawn; // -p2p_trace
#endif
