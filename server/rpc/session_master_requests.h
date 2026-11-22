#pragma once

#include <unordered_map>

#include <map>
#include <random>

#include "online/net/ed_net_session_master.h"

class Server;
class ActionService;
class ProxyService;
struct ClientSession;
struct RPCCall;

// SessionMaster (freeride matchmaking and session management)
class SessionMasterService {
public:
    static constexpr uint8_t kFreeRideMaxPlayers = 16;
    // OpenTDU: relayed sessions (-relay 1/2) take 32 players.
    static constexpr uint8_t kRelayedFreeRideMaxPlayers = 32;
    static constexpr uint64_t kSessionTimeoutMs = 60000ull;
    static constexpr uint64_t kOwnerWindowMs = 3000ull;
    static constexpr uint64_t kOwnerConfirmRepeatMs = 7000ull;
    static constexpr uint64_t kPendingJoinMs = 5000ull;
    // A host refreshes its session every 3 s (r_update_freeride, even when
    // alone): older records are not offered to joiners.
    static constexpr uint64_t kMatchableUpdateMs = 10000ull;
    static constexpr uint64_t kAnswerReuseMs = 5000ull;
    static constexpr uint32_t kNatForwardCopies = 4u;
    static constexpr uint64_t kNatForwardIntervalMs = 250ull;

public:
    SessionMasterService( Server &server,
                          ActionService &actions,
                          ProxyService &proxy );

    void registerRequests();
    void tick();
    // A client connection closed (timeout, re-handshake or same account
    // logged in again).
    void onClientClosed( const ClientSession &client );

private:
    struct FreeRideSession {
        edNetSessionFreeRide Desc;
        uint32_t OwnerUserID = 0u;
        edNetAddress OwnerAddress;
        // Proxy session of the owner: a record only belongs to a live
        // connection (an invalid OwnerAddress = owner gone, claimable).
        uint32_t OwnerSessionID = 0u;
        edNetAddress PreviousOwnerAddress;
        uint64_t LastUpdateMs = 0ull;
        uint64_t OwnerConfirmUntilMs = 0ull;
        std::map<uint32_t, uint64_t> PendingJoins;
        edNetGameSessionExtraInfos Members;
    };

    struct ChallengeSession {
        edNetSessionTDU Desc;
        uint32_t OwnerUserID = 0u;
        edNetAddress OwnerAddress;
        uint64_t LastUpdateMs = 0ull;
        std::vector<std::pair<uint32_t, std::string>> Members;
    };

    struct ScheduledSend {
        edNetAddress ClientAddress;
        std::vector<uint8_t> Payload;
        uint64_t DueMs = 0ull;
    };

    struct LastAnswer {
        uint32_t GameID = 0u;
        uint8_t ErrorCode = 0u;
        uint64_t TimeMs = 0ull;
    };

private:
    Server &server;
    ActionService &actions;
    ProxyService &proxy;
    std::map<uint32_t, FreeRideSession> sessions;
    std::map<uint32_t, ChallengeSession> challenges;
    // Spot hashcode -> index in the client world spot array (density buffer)
    std::unordered_map<uint64_t, int32_t> spotIndices;
    int32_t numTableSpots = 0;
    std::map<uint32_t, LastAnswer> lastAnswers;
    std::vector<ScheduledSend> scheduledSends;
    std::mt19937 random;

private:
    static bool isSameSessionKind( const edNetSessionFreeRide &session,
                                   const edNetSessionFreeRide &wanted );
    static uint32_t GetRequesterID( const ClientSession &session,
                                    const uint64_t descID,
                                    const uint32_t extraUserID );

    uint8_t getFreeRideMaxPlayers() const;
    bool onCreateOrJoinFreeRide( RPCCall &call );
    bool onUpdateFreeRide( RPCCall &call );
    bool onGetSessionInfos( RPCCall &call );
    bool onSessionDensity( RPCCall &call );
    bool onUpdateSpotDensity( RPCCall &call );
    bool onUpdatePlayerInfos( RPCCall &call );
    bool onCreate( RPCCall &call );
    bool onSearch( RPCCall &call );
    bool onJoinFree( RPCCall &call );
    bool onUpdate( RPCCall &call );
    bool onDelete( RPCCall &call );
    ChallengeSession *findOwnedChallenge( RPCCall &call,
                                          const uint32_t gameID );

    FreeRideSession *findSession( const uint32_t gameID );
    FreeRideSession *matchSession(
        const edNetSessionMaster::CreateOrJoinFreeRideRequest &request,
        const uint32_t requesterID,
        const edNetAddress &requesterAddress );
    uint32_t getEffectivePlayers( const FreeRideSession &session ) const;
    uint32_t allocateGameID();

    void addJoiner( FreeRideSession &session,
                    ClientSession &joiner,
                    const uint32_t joinerID );
    void scheduleNatForward( const edNetAddress &clientAddress,
                             const uint32_t gameID,
                             const uint32_t peerUserID,
                             const edNetAddress &peerAddress );
    void send( ClientSession &session,
               const edNetAddress &endpoint,
               const edStore &message );
    void sendCreateOrJoinReply( RPCCall &call,
                                const uint8_t errorCode,
                                const FreeRideSession *pSession );
    void sendNotify( RPCCall &call,
                     const uint32_t gameID,
                     const uint8_t code,
                     const edNetAddress &address );
};
