#include "shared.h"
#include "core_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

#include <ctime>

static bool OnGetRequestHandlersEx( Server &server, RPCCall &call ) {
    ClientSession &session = call.Session;
    edStore &request = call.Request;
    edStore &reply = call.Reply;

    const uint32_t userID = request.readUInteger();
    const uint64_t sessionID = request.readULongLong();

    uint16_t requestedIDs[edNetRPC::kMaxRequestHandlers] = {};
    uint32_t numRequested = 0;
    for ( uint32_t i = 0; i < edNetRPC::kMaxRequestHandlers; i++ ) {
        requestedIDs[i] = request.readUShort();
        if ( requestedIDs[i] != 0 ) {
            numRequested = i + 1;
        }
    }
    if ( request.getStatus() != 0 ) {
        OTDU_LOG_WARN( "Malformed r_get_request_handlers_ex from session "
                       "%08X\n",
                       session.SessionID );
        return false;
    }

    OTDU_LOG_INFO( "Service discovery for session %08X (user %u, session "
                   "%llu, %u handlers)\n",
                   session.SessionID, userID, sessionID, numRequested );

    // Every service lives in this process; TEAM has a virtual endpoint.
    const uint16_t teamID = edNetRPC::RTeamAdd();
    reply.updateCRC( edNetRPC::AGetRequestHandlersEx() );
    for ( uint32_t i = 0; i < numRequested; i++ ) {
        const bool bAvailable = requestedIDs[i] != 0;
        const edNetAddress address = ( requestedIDs[i] == teamID )
                                         ? server.getTeamServiceAddress()
                                         : server.getPublicAddress();
        reply.writeUShort( requestedIDs[i] );
        reply.writeInteger( int32_t( bAvailable ? address.IP : 0u ) );
        reply.writeUShort( bAvailable ? address.Port : 0u );
    }
    return true;
}

static bool OnLogStat( RPCCall &call ) {
    edStore &request = call.Request;
    char pClientName[64];
    char pApplicationName[64];
    char pSection[128];
    char pEvent[128];
    request.readStringNoAlloc( pClientName, sizeof( pClientName ) - 1 );
    request.readStringNoAlloc( pApplicationName,
                               sizeof( pApplicationName ) - 1 );
    request.readStringNoAlloc( pSection, sizeof( pSection ) - 1 );
    request.readStringNoAlloc( pEvent, sizeof( pEvent ) - 1 );
    const uint16_t status = request.readUShort();
    const uint32_t count = request.readUInteger();
    if ( request.getStatus() != 0 ) {
        OTDU_LOG_WARN( "Malformed r_logstat from session %08X\n",
                       call.Session.SessionID );
        return false;
    }

    OTDU_LOG_INFO( "r_logstat: account %u (%s, %s) %s / %s status %u count "
                   "%u\n",
                   call.Session.AccountID, pClientName, pApplicationName,
                   pSection, pEvent, status, count );
    return false;
}

// Stats::a_getservertime: the client reads uint, 4 bytes, uint, 4 bytes, uint
// (FUN_00875e70) but only uses the first uint (seconds); the fields in between
// are unknown and sent as 0.
static bool OnGetServerTime( RPCCall &call ) {
    const time_t now = time( nullptr );
    struct tm local = {};
#if defined( OTDU_WIN32 )
    localtime_s( &local, &now );
#else
    localtime_r( &now, &local );
#endif
#if defined( OTDU_WIN32 )
    const int64_t gmtOffset = int64_t( _mkgmtime( &local ) ) - int64_t( now );
#else
    const int64_t gmtOffset = int64_t( local.tm_gmtoff );
#endif

    edStore &reply = call.Reply;
    reply.updateCRC( edNetRPC::AGetServerTime() );
    reply.writeInteger( int32_t( uint32_t( int64_t( now ) + gmtOffset ) ) );
    for ( int32_t i = 0; i < 4; i++ ) {
        reply.writeByte( 0u );
    }
    reply.writeInteger( 0 );
    for ( int32_t i = 0; i < 4; i++ ) {
        reply.writeByte( 0u );
    }
    reply.writeInteger( int32_t( uint32_t( now ) ) );
    return true;
}

void RegisterCoreRequests( Server &server, ActionService &actions ) {
    actions.registerRPC( edNetRPC::RGetRequestHandlersEx(),
                         "coreresquests::r_get_request_handlers_ex",
                         [&server]( RPCCall &call ) {
                             return OnGetRequestHandlersEx( server, call );
                         } );
    actions.registerRPC( edNetRPC::RLogStat(), "coreresquests::r_logstat",
                         OnLogStat );
    actions.registerRPC( edNetRPC::RGetServerTime(), "Stats::r_getservertime",
                         OnGetServerTime );
}
