#pragma once

#include <functional>
#include <vector>

#include "ed_net_socket.h"

class edNetProxy;
class edStore;

class edNetActionClient {
public:
    enum eCallResult : int32_t {
        CR_Success = 0,
        CR_Timeout = 1,
    };

    struct Reply {
        eCallResult Result = CR_Timeout;
        edStore *pReply = nullptr;
        uint32_t BufferID = 0u;
        uint32_t BufferSize = 0u;
    };
    using Callback_t = std::function<void( const Reply &reply )>;

    // r_callaction / r_callaction_unreliable
    struct Request {
        const edNetAddress &Sender;
        uint32_t ReqID;
        edStore &Message;
        edStore &Reply;
        uint32_t BufferID = 0u;
        uint32_t BufferSize = 0u;
    };
    using RequestHandler_t = std::function<bool( Request &request )>;

    static uint32_t DefaultIntervalMs;
    static uint32_t DefaultRetries;

public:
    explicit edNetActionClient( edNetProxy &transport );
    ~edNetActionClient();

    uint32_t callAction( const edNetAddress &destination,
                         const edStore &request,
                         Callback_t callback,
                         const uint64_t nowMs,
                         const uint32_t intervalMs = DefaultIntervalMs,
                         const uint32_t retries = DefaultRetries );
    void callActionUnreliable( const edNetAddress &destination,
                               const edStore &request );

    bool onMessage( const edNetAddress &sender, edStore &message );
    void tick( const uint64_t nowMs );

    void cancelAll();
    inline bool hasPendingCalls() const { return !pendingCalls.empty(); }
    inline void setRequestHandler( RequestHandler_t handler ) {
        requestHandler = std::move( handler );
    }

private:
    struct PendingCall {
        uint32_t ReqID = 0u;
        edNetAddress Destination;
        std::vector<uint8_t> Datagram;
        Callback_t Callback;
        uint64_t StartMs = 0ull;
        uint32_t IntervalMs = 0u;
        uint32_t Retries = 0u;
        uint32_t NumResends = 0u;
    };

    struct CachedReply {
        edNetAddress Destination;
        uint32_t ReqID = 0u;
        std::vector<uint8_t> Datagram;
        uint64_t ExpireMs = 0ull;
    };

    static constexpr uint64_t kReplyCacheMarginMs = 5000ull;

private:
    edNetProxy &transport;
    std::vector<PendingCall> pendingCalls;
    std::vector<CachedReply> replyCache;
    RequestHandler_t requestHandler;
    uint32_t nextReqID;
    uint64_t lastTickMs;

private:
    bool onReply( const edNetAddress &sender,
                  edStore &message,
                  const bool bWithNetBuffer );
    void onRequest( const edNetAddress &sender,
                    edStore &message,
                    const bool bReliable );
    void onAck( const edNetAddress &sender, edStore &message );
    void send( const edNetAddress &destination,
               const uint8_t *pData,
               const uint32_t size );
};
