#include "shared.h"
#include "replay_stream_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_replay_stream.h"
#include "online/net/ed_net_rpc.h"

using namespace edNetReplayStream;

namespace {
    std::string ReadString( edStore &in, const uint32_t maxLength ) {
        std::vector<char> buffer( maxLength + 1u, '\0' );
        in.readStringNoAlloc( buffer.data(), maxLength );
        return std::string( buffer.data() );
    }

    Resource MakeResource( const std::string &name,
                           const edNetAddress &owner ) {
        Resource resource;
        resource.Name = std::string( kTDUTVPrefix ) + name;
        resource.Owner = owner;
        resource.Type = kTDUTVResourceType;
        resource.Revision = ReplayStreamService::kResourceRevision;
        resource.DisplayName = name;
        return resource;
    }

    void WriteIDReply( RPCCall &call,
                       const uint16_t replyID,
                       const bool bSuccess,
                       const uint32_t streamID ) {
        call.Reply.updateCRC( replyID );
        call.Reply.writeByte( bSuccess ? kErrorOK : kErrorFailed );
        call.Reply.writeInteger( int32_t( streamID ) );
    }
} // namespace

ReplayStreamService::ReplayStreamService( Server &server,
                                          ActionService &actions )
    : server( server ), actions( actions ) {}

void ReplayStreamService::registerRequests() {
    actions.registerRPC( edNetRPC::RCreateReplayStream(),
                         "coreresquests::r_create_replay_stream",
                         [this]( RPCCall &call ) { return onCreate( call ); } );
    actions.registerRPC( edNetRPC::ROpenReplayStream(),
                         "coreresquests::r_open_replay_stream",
                         [this]( RPCCall &call ) { return onOpen( call ); } );
    actions.registerRPC(
        edNetRPC::RReliableAppendReplayStream(),
        "coreresquests::r_reliableappend_replay_stream",
        [this]( RPCCall &call ) { return onAppend( call, true ); } );
    actions.registerRPC(
        edNetRPC::EUnreliableAppendReplayStream(),
        "coreresquests::e_unreliableappend_replay_stream",
        [this]( RPCCall &call ) { return onAppend( call, false ); } );
    actions.registerRPC( edNetRPC::RCloseReplayStream(),
                         "coreresquests::r_close_replay_stream",
                         [this]( RPCCall &call ) { return onClose( call ); } );
    actions.registerRPC(
        edNetRPC::ROpenViewerStream(), "coreresquests::r_open_viewer_stream",
        [this]( RPCCall &call ) { return onOpenViewer( call ); } );
    actions.registerRPC(
        edNetRPC::RGetNextResource(), "coreresquests::r_getnext_resource",
        [this]( RPCCall &call ) { return onGetNextResource( call ); } );
}

bool ReplayStreamService::onCreate( RPCCall &call ) {
    const uint32_t userID = call.Request.readUInteger();
    const std::string userName = ReadString( call.Request, kMaxNameLength );
    const std::string streamName = ReadString( call.Request, kMaxNameLength );
    if ( call.Request.getStatus() != 0 ) {
        return false;
    }

    const Resource resource = MakeResource( streamName, call.Session.Address );
    const uint32_t streamID = resource.getStreamID();
    if ( streamName.empty() || streams.count( streamID ) != 0u ) {
        OTDU_LOG_WARN( "Replay stream '%s' refused for user %u\n",
                       streamName.c_str(), userID );
        WriteIDReply( call, edNetRPC::ACreateReplayStream(), false, 0u );
        return true;
    }

    Stream &stream = streams[streamID];
    stream.ID = streamID;
    stream.Name = streamName;
    stream.CreatorSessionID = call.Session.SessionID;
    stream.Owner = call.Session.Address;
    stream.MemberSessionIDs.insert( call.Session.SessionID );
    OTDU_LOG_INFO( "Replay stream %08X '%s' created by %s (user %u)\n",
                   streamID, resource.Name.c_str(), userName.c_str(), userID );
    WriteIDReply( call, edNetRPC::ACreateReplayStream(), true, streamID );
    return true;
}

bool ReplayStreamService::onOpen( RPCCall &call ) {
    const uint32_t userID = call.Request.readUInteger();
    const std::string userName = ReadString( call.Request, kMaxNameLength );
    const uint32_t streamID = call.Request.readUInteger();
    if ( call.Request.getStatus() != 0 ) {
        return false;
    }

    auto it = streams.find( streamID );
    if ( it == streams.end() ) {
        WriteIDReply( call, edNetRPC::AOpenReplayStream(), false, streamID );
        return true;
    }

    it->second.MemberSessionIDs.insert( call.Session.SessionID );
    OTDU_LOG_INFO( "Replay stream %08X opened by %s (user %u, %u member(s))\n",
                   streamID, userName.c_str(), userID,
                   uint32_t( it->second.MemberSessionIDs.size() ) );
    WriteIDReply( call, edNetRPC::AOpenReplayStream(), true, streamID );
    return true;
}

bool ReplayStreamService::onAppend( RPCCall &call, const bool bReliable ) {
    const uint32_t streamID = call.Request.readUInteger();
    uint8_t buffer[edNetSocket::kMaxDatagramSize] = {};
    edStore message;
    message.bindExternalBuffer( buffer, sizeof( buffer ) );
    message.clear();
    const bool bHasMessage = call.Request.popObjectNoAlloc( message );

    auto it = streams.find( streamID );
    const bool bAccepted =
        bHasMessage && it != streams.end() &&
        it->second.MemberSessionIDs.count( call.Session.SessionID ) != 0u;
    if ( bAccepted ) {
        Stream &stream = it->second;
        const uint32_t size = message.getWrittenSize();
        stream.NumAppends++;
        if ( stream.NumBytes + size <= kMaxStreamBytes ) {
            stream.Appends.emplace_back( message.getBuffer(),
                                         message.getBuffer() + size );
            stream.NumBytes += size;
        } else {
            stream.NumDropped++;
        }
        OTDU_LOG_DEBUG( "Replay stream %08X: %s append 0x%04X (%u bytes, "
                        "%u total)\n",
                        streamID, bReliable ? "reliable" : "unreliable",
                        message.getStreamCRC(), size, stream.NumBytes );
    }

    if ( !bReliable ) {
        return false;
    }
    call.Reply.updateCRC( edNetRPC::AReliableAppendReplayStream() );
    call.Reply.writeByte( bAccepted ? kErrorOK : kErrorFailed );
    return true;
}

bool ReplayStreamService::onClose( RPCCall &call ) {
    const uint32_t streamID = call.Request.readUInteger();
    if ( call.Request.getStatus() != 0 ) {
        return false;
    }

    auto it = streams.find( streamID );
    const bool bMember =
        it != streams.end() &&
        it->second.MemberSessionIDs.erase( call.Session.SessionID ) != 0u;
    if ( bMember && ( it->second.CreatorSessionID == call.Session.SessionID ||
                      it->second.MemberSessionIDs.empty() ) ) {
        dropStream( it, "closed" );
    }
    WriteIDReply( call, edNetRPC::ACloseReplayStream(), bMember, streamID );
    return true;
}

bool ReplayStreamService::onOpenViewer( RPCCall &call ) {
    const uint32_t userID = call.Request.readUInteger();
    const std::string userName = ReadString( call.Request, kMaxNameLength );
    const uint32_t streamID = call.Request.readUInteger();
    if ( call.Request.getStatus() != 0 ) {
        return false;
    }

    auto it = streams.find( streamID );
    call.Reply.updateCRC( edNetRPC::AOpenViewerStream() );
    if ( it == streams.end() ) {
        call.Reply.writeByte( kErrorFailed );
        return true;
    }

    const Stream &stream = it->second;
    edStore state;
    state.updateCRC( edNetRPC::MessageID( kStreamStateSignature ) );
    state.writeInteger( int32_t( stream.ID ) );
    state.writeInteger( int32_t( stream.MemberSessionIDs.size() ) );
    state.writeInteger( int32_t( stream.NumAppends ) );
    state.writeInteger( int32_t( stream.NumBytes ) );
    call.Reply.writeByte( kErrorOK );
    call.Reply.writeObject( state );
    OTDU_LOG_INFO( "Replay stream %08X viewed by %s (user %u)\n", streamID,
                   userName.c_str(), userID );
    return true;
}

bool ReplayStreamService::onGetNextResource( RPCCall &call ) {
    const uint32_t currentID = call.Request.readUInteger();
    const std::string prefix = ReadString( call.Request, kMaxNameLength );
    const uint16_t type = call.Request.readUShort();
    if ( call.Request.getStatus() != 0 ) {
        return false;
    }

    const Stream *pNext = nullptr;
    const Stream *pFirst = nullptr;
    for ( const auto &entry : streams ) {
        const Stream &stream = entry.second;
        const Resource resource = MakeResource( stream.Name, stream.Owner );
        if ( type != kTDUTVResourceType ||
             resource.Name.compare( 0, prefix.size(), prefix ) != 0 ) {
            continue;
        }
        if ( pFirst == nullptr ) {
            pFirst = &stream;
        }
        if ( pNext == nullptr && stream.ID > currentID ) {
            pNext = &stream;
        }
    }
    if ( pNext == nullptr ) {
        pNext = pFirst;
    }

    call.Reply.updateCRC( edNetRPC::AGetNextResource() );
    if ( pNext == nullptr ) {
        call.Reply.writeByte( kErrorFailed );
        return true;
    }
    call.Reply.writeByte( kErrorOK );
    MakeResource( pNext->Name, pNext->Owner ).write( call.Reply );
    return true;
}

void ReplayStreamService::onClientClosed( const ClientSession &client ) {
    for ( auto it = streams.begin(); it != streams.end(); ) {
        auto current = it++;
        Stream &stream = current->second;
        stream.MemberSessionIDs.erase( client.SessionID );
        if ( stream.CreatorSessionID == client.SessionID ||
             stream.MemberSessionIDs.empty() ) {
            dropStream( current, "creator or last member left" );
        }
    }
}

void ReplayStreamService::dropStream( std::map<uint32_t, Stream>::iterator it,
                                      const char *pReason ) {
    const Stream &stream = it->second;
    OTDU_LOG_INFO( "Replay stream %08X '%s' dropped (%s): %u append(s), %u "
                   "byte(s) kept, %u dropped\n",
                   stream.ID, stream.Name.c_str(), pReason, stream.NumAppends,
                   stream.NumBytes, stream.NumDropped );
    streams.erase( it );
}
