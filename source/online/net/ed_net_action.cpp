#include "shared.h"
#include "ed_net_action.h"

#include "core/ed_store.h"
#include "ed_net_proxy.h"
#include "ed_net_rpc.h"

uint32_t edNetActionClient::DefaultIntervalMs = 1000; // DAT_00f56aa8
uint32_t edNetActionClient::DefaultRetries = 5;       // DAT_00f56aac

edNetActionClient::edNetActionClient( edNetProxy &transport )
    : transport( transport ),
      pendingCalls(),
      replyCache(),
      requestHandler(),
      nextReqID( 1u ),
      lastTickMs( 0ull ) {}

edNetActionClient::~edNetActionClient() {}

void edNetActionClient::send( const edNetAddress &destination,
                              const uint8_t *pData,
                              const uint32_t size ) {
    edStore message;
    message.bindExternalBuffer( const_cast<uint8_t *>( pData ), size );
    transport.send( destination, message );
}

uint32_t edNetActionClient::callAction( const edNetAddress &destination,
                                        const edStore &request,
                                        Callback_t callback,
                                        const uint64_t nowMs,
                                        const uint32_t intervalMs,
                                        const uint32_t retries ) {
    // FUN_00625b30
    const uint32_t reqID = nextReqID++;
    if ( nextReqID == 0u ) {
        nextReqID = 1u;
    }

    edStore message;
    message.updateCRC( edNetRPC::RCallAction() );
    message.writeInteger( int32_t( reqID ) );
    message.writeInteger( int32_t( intervalMs * retries ) );
    message.writeObject( const_cast<edStore &>( request ) );

    PendingCall call;
    call.ReqID = reqID;
    call.Destination = destination;
    call.Datagram.assign( message.getBuffer(),
                          message.getBuffer() + message.getWrittenSize() );
    call.Callback = std::move( callback );
    call.StartMs = nowMs;
    call.IntervalMs = intervalMs;
    call.Retries = retries;

    send( destination, call.Datagram.data(), uint32_t( call.Datagram.size() ) );
    pendingCalls.push_back( std::move( call ) );
    return reqID;
}

void edNetActionClient::callActionUnreliable( const edNetAddress &destination,
                                              const edStore &request ) {
    edStore message;
    message.updateCRC( edNetRPC::RCallActionUnreliable() );
    message.writeObject( const_cast<edStore &>( request ) );
    transport.send( destination, message );
}

bool edNetActionClient::onMessage( const edNetAddress &sender,
                                   edStore &message ) {
    // FUN_00626560
    const uint16_t messageID = message.getStreamCRC();
    if ( messageID == edNetRPC::ACallAction() ) {
        return onReply( sender, message, false );
    }
    if ( messageID == edNetRPC::ACallActionWithNetBufferID() ) {
        return onReply( sender, message, true );
    }
    if ( messageID == edNetRPC::RCallAction() ) {
        onRequest( sender, message, true );
        return true;
    }
    if ( messageID == edNetRPC::RCallActionUnreliable() ) {
        onRequest( sender, message, false );
        return true;
    }
    if ( messageID == edNetRPC::ECallActionAck() ) {
        onAck( sender, message );
        return true;
    }
    return false;
}

void edNetActionClient::onRequest( const edNetAddress &sender,
                                   edStore &message,
                                   const bool bReliable ) {
    uint32_t reqID = 0u;
    uint32_t timeoutMs = 0u;
    if ( bReliable ) {
        reqID = message.readUInteger();
        timeoutMs = message.readUInteger();
    }

    if ( reqID != 0u ) {
        auto cached = std::find_if( replyCache.begin(), replyCache.end(),
                                    [&]( const CachedReply &entry ) {
                                        return entry.ReqID == reqID &&
                                               entry.Destination == sender;
                                    } );
        if ( cached != replyCache.end() ) {
            send( sender, cached->Datagram.data(),
                  uint32_t( cached->Datagram.size() ) );
            return;
        }
    }

    uint8_t requestBuffer[edNetSocket::kMaxDatagramSize];
    edStore requestStore;
    requestStore.bindExternalBuffer( requestBuffer, sizeof( requestBuffer ) );
    if ( !message.popObjectNoAlloc( requestStore ) ) {
        OTDU_LOG_WARN( "r_callaction %u from %s has no payload\n", reqID,
                       sender.toString().c_str() );
        return;
    }

    edStore replyStore;
    Request request{ sender, reqID, requestStore, replyStore };
    // A refused request is left unanswered, so the caller retries it
    const bool bConsumed = requestHandler && requestHandler( request );
    if ( !bConsumed ) {
        OTDU_LOG_DEBUG( "Unhandled action %04X from %s\n",
                        requestStore.getStreamCRC(),
                        sender.toString().c_str() );
        return;
    }
    if ( reqID == 0u ) {
        return;
    }

    edStore answer;
    if ( request.BufferID != 0u ) {
        answer.updateCRC( edNetRPC::ACallActionWithNetBufferID() );
        answer.writeInteger( int32_t( reqID ) );
        answer.writeInteger( int32_t( request.BufferID ) );
        answer.writeInteger( int32_t( request.BufferSize ) );
    } else {
        answer.updateCRC( edNetRPC::ACallAction() );
        answer.writeInteger( int32_t( reqID ) );
    }
    if ( replyStore.getWrittenSize() > 0 ) {
        answer.writeObject( replyStore );
    }
    if ( answer.getStatus() != 0 ) {
        OTDU_LOG_ERROR( "Failed to serialize the reply to %u\n", reqID );
        return;
    }

    CachedReply entry;
    entry.Destination = sender;
    entry.ReqID = reqID;
    entry.Datagram.assign( answer.getBuffer(),
                           answer.getBuffer() + answer.getWrittenSize() );
    entry.ExpireMs = lastTickMs + timeoutMs + kReplyCacheMarginMs;
    send( sender, entry.Datagram.data(), uint32_t( entry.Datagram.size() ) );
    replyCache.push_back( std::move( entry ) );
}

void edNetActionClient::onAck( const edNetAddress &sender, edStore &message ) {
    const uint32_t reqID = message.readUInteger();
    replyCache.erase( std::remove_if( replyCache.begin(), replyCache.end(),
                                      [&]( const CachedReply &entry ) {
                                          return entry.ReqID == reqID &&
                                                 entry.Destination == sender;
                                      } ),
                      replyCache.end() );
}

bool edNetActionClient::onReply( const edNetAddress &sender,
                                 edStore &message,
                                 const bool bWithNetBuffer ) {
    const uint32_t reqID = message.readUInteger();
    auto it = std::find_if( pendingCalls.begin(), pendingCalls.end(),
                            [&]( const PendingCall &call ) {
                                return call.ReqID == reqID &&
                                       call.Destination == sender;
                            } );
    if ( it == pendingCalls.end() ) {
        return true;
    }

    Reply reply;
    reply.Result = CR_Success;
    if ( bWithNetBuffer ) {
        reply.BufferID = message.readUInteger();
        reply.BufferSize = message.readUInteger();
    }

    if ( reqID != 0u ) {
        edStore ack;
        ack.updateCRC( edNetRPC::ECallActionAck() );
        ack.writeInteger( int32_t( reqID ) );
        transport.send( sender, ack );
    }

    uint8_t replyBuffer[edNetSocket::kMaxDatagramSize];
    edStore replyStore;
    replyStore.bindExternalBuffer( replyBuffer, sizeof( replyBuffer ) );
    if ( message.getReadCursor() < message.getWrittenSize() &&
         message.popObjectNoAlloc( replyStore ) ) {
        reply.pReply = &replyStore;
    }

    PendingCall call = std::move( *it );
    pendingCalls.erase( it );
    if ( call.Callback ) {
        call.Callback( reply );
    }
    return true;
}

void edNetActionClient::tick( const uint64_t nowMs ) {
    // FUN_00626490
    lastTickMs = nowMs;
    replyCache.erase( std::remove_if( replyCache.begin(), replyCache.end(),
                                      [&]( const CachedReply &entry ) {
                                          return entry.ExpireMs <= nowMs;
                                      } ),
                      replyCache.end() );

    for ( size_t i = 0; i < pendingCalls.size(); ) {
        PendingCall &call = pendingCalls[i];
        const uint64_t nextResendMs =
            call.StartMs +
            uint64_t( call.IntervalMs ) * uint64_t( call.NumResends + 1 );
        if ( nowMs < nextResendMs ) {
            i++;
            continue;
        }

        if ( call.NumResends >= call.Retries ) {
            PendingCall expired = std::move( call );
            pendingCalls.erase( pendingCalls.begin() + i );
            if ( expired.Callback ) {
                expired.Callback( Reply() );
            }
            continue;
        }

        call.NumResends++;
        send( call.Destination, call.Datagram.data(),
              uint32_t( call.Datagram.size() ) );
        i++;
    }
}

void edNetActionClient::cancelAll() {
    pendingCalls.clear();
    replyCache.clear();
}
