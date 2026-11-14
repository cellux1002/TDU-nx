#pragma once

#include "online/net/ed_net_action.h"

class IP2PTransport {
public:
    virtual ~IP2PTransport() = default;

    virtual bool sendReliable( const edNetAddress &destination,
                               const edStore &message,
                               const uint64_t nowMs,
                               const uint32_t intervalMs,
                               const uint32_t retries,
                               edNetActionClient::Callback_t callback ) = 0;
    virtual bool sendUnreliable( const edNetAddress &destination,
                                 const edStore &message ) = 0;
};

class P2PDirectTransport : public IP2PTransport {
public:
    explicit P2PDirectTransport( edNetActionClient &client )
        : actionClient( client ) {}

    bool sendReliable( const edNetAddress &destination,
                       const edStore &message,
                       const uint64_t nowMs,
                       const uint32_t intervalMs,
                       const uint32_t retries,
                       edNetActionClient::Callback_t callback ) override {
        // FUN_00626310
        actionClient.callAction( destination, message, std::move( callback ),
                                 nowMs, intervalMs, retries );
        return true;
    }

    bool sendUnreliable( const edNetAddress &destination,
                         const edStore &message ) override {
        // FUN_00625aa0
        actionClient.callActionUnreliable( destination, message );
        return true;
    }

private:
    edNetActionClient &actionClient;
};
