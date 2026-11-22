#pragma once

#include <functional>
#include <map>
#include <unordered_map>
#include <vector>

#include "online/net/ed_net_socket.h"

class Server;
class ProxyService;
class edStore;
struct ClientSession;

// One incoming RPC. The handler writes the a_ reply edStore (its own CRC
// header included) into Reply, and/or fills NetBuffer to have the payload
// pulled by the client through edNetServiceNetBuffer
// (a_callaction_with_netbufferid).
struct RPCCall {
    ClientSession &Session;
    const edNetAddress &Endpoint;
    edStore &Request;
    edStore &Reply;
    std::vector<uint8_t> NetBuffer;
    bool bUseNetBuffer = false;
};

// Server side of edNetServiceHandlerAction
class ActionService {
public:
    // Returns true to answer, false to leave the call unanswered (the client
    // then times out, like an unimplemented retail service).
    using RPCHandler_t = std::function<bool( RPCCall &call )>;

    static constexpr uint32_t kNetBufferChunkSize = 1200;

public:
    ActionService( Server &server, ProxyService &proxy );
    ~ActionService();

    // servicePort != 0: only for calls sent to that service endpoint (the
    // 16-bit ids of different retail services collide, e.g. 0xEF1F =
    // Database::r_login_pc and team_r_teammember_enum)
    void registerRPC( const uint16_t messageID,
                      const char *pName,
                      RPCHandler_t handler,
                      const uint16_t servicePort = 0u );
    void registerRPC( const char *pSignature, RPCHandler_t handler );
    bool sendUnreliable( ClientSession &session,
                         const edNetAddress &sourceEndpoint,
                         const edStore &message );

    void onMessage( ClientSession &session,
                    const edNetAddress &endpoint,
                    edStore &message );
    void onSessionClosed( const ClientSession &session );
    void tick();

private:
    // Longer than the slowest client retry window (1500 ms x 7 retries), so
    // a late duplicate request still finds its reply.
    static constexpr uint64_t kReplyCacheLifetimeMs = 60ull * 1000ull;
    static constexpr uint64_t kNetBufferLifetimeMs = 5ull * 60ull * 1000ull;

    struct RPCEntry {
        std::string Name;
        RPCHandler_t Handler;
    };

    struct CachedReply {
        edNetAddress Endpoint;
        std::vector<uint8_t> Payload;
        uint64_t TimeMs = 0ull;
    };

    struct NetBuffer {
        std::vector<uint8_t> Data;
        uint64_t TimeMs = 0ull;
    };

private:
    Server &server;
    ProxyService &proxy;
    // ( service port << 16 ) | message id; service port 0 = any service
    std::unordered_map<uint32_t, RPCEntry> rpcs;
    // Keyed by ( session id << 32 ) | reqId. Retail retries resend the same
    // reqId, so a duplicate gets the cached reply instead of re-running the
    // RPC.
    std::map<uint64_t, CachedReply> replyCache;
    // Keyed by ( session id << 32 ) | buffer id.
    std::map<uint64_t, NetBuffer> netBuffers;
    uint32_t nextNetBufferID;

private:
    static uint64_t GetSessionKey( const ClientSession &session,
                                   const uint32_t id );

    void onCallAction( ClientSession &session,
                       const edNetAddress &endpoint,
                       edStore &message,
                       const bool bReliable );
    void onGetNetBuffer( ClientSession &session,
                         const edNetAddress &endpoint,
                         edStore &message );
    bool dispatchRPC( RPCCall &call );
};
