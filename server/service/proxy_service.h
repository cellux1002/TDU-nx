#pragma once

#include <map>
#include <memory>
#include <random>

#include "core/crypto/blowfish.h"
#include "online/net/ed_net_socket.h"

class Server;
class edStore;
class ActionService;

// A client that completed (or is completing) the edNetProxy handshake.
struct ClientSession {
    edNetAddress Address;
    uint32_t SessionID = 0u;
    uint32_t Challenges[3] = {};
    bool bConnected = false;
    BlowFishCrypto Cipher;
    uint64_t LastSeenMs = 0ull;
    std::string PlayerName;
    std::string Version;
    // Set by OpenTDU::Identity::r_login (0 = not logged in).
    uint32_t AccountID = 0u;
    // Service endpoint the client logged in through (server pushes).
    edNetAddress CoreEndpoint;

    // Relay forwarding budget and counters.
    double RelayTokens = 0.0;
    uint64_t RelayRefillMs = 0ull;
    uint64_t RelayedFrames = 0ull;
    uint64_t RelayedBytes = 0ull;
    uint64_t RelayDropped = 0ull;
    uint64_t LoggedRelayedFrames = 0ull;
};

class ProxyService {
public:
    explicit ProxyService( Server &server );
    ~ProxyService();

    void onDatagram( const edNetAddress &sender,
                     const uint8_t *pData,
                     const uint32_t size );
    void tick();

    bool sendToClient( ClientSession &session,
                       const edNetAddress &sourceEndpoint,
                       const edStore &message );
    bool sendToClient( ClientSession &session,
                       const edNetAddress &sourceEndpoint,
                       const uint8_t *pPayload,
                       const uint32_t length );

    inline ActionService &getActionService() { return *pActionService; }

    ClientSession *findSession( const edNetAddress &address );
    ClientSession *findSessionByAccount( const uint32_t accountID );
    // Drops every other connection logged in on this account (the client
    // restarted or reconnected from elsewhere).
    void closeOtherSessionsOf( const ClientSession &current );

private:
    static constexpr uint64_t kSessionTimeoutMs = 30ull * 60ull * 1000ull;
    static constexpr uint64_t kRelayStatsIntervalMs = 10000ull;

private:
    Server &server;
    std::unique_ptr<ActionService> pActionService;
    std::map<uint64_t, std::unique_ptr<ClientSession>> sessions;
    std::mt19937 random;
    uint32_t nextSessionID;
    uint64_t lastRelayStatsMs;

private:
    static uint64_t GetSessionKey( const edNetAddress &address );

    void sendOutdatedClientChallenge( const edNetAddress &sender );
    void onHello( const edNetAddress &sender,
                  const uint8_t *pData,
                  const uint32_t size );
    void onChallengeResponse( const edNetAddress &sender,
                              const uint8_t *pData,
                              const uint32_t size );
    void onRelay( const edNetAddress &sender,
                  const uint8_t *pData,
                  const uint32_t size );
    bool forwardToPeer( ClientSession &source,
                        const edNetAddress &destination,
                        const uint8_t *pPayload,
                        const uint32_t length );
    void logRelayStats();
};
