#include "shared.h"
#include "friends_requests.h"

#include "database/database.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_friends.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/opentdu_rpc.h"

#include <algorithm>

namespace {
    void PushToAccount( Server &server,
                        const uint32_t accountID,
                        const edStore &message ) {
        ProxyService &proxy = server.getProxyService();
        ClientSession *pSession = proxy.findSessionByAccount( accountID );
        if ( pSession == nullptr || pSession->CoreEndpoint.IP == 0u ) {
            return;
        }
        proxy.getActionService().sendUnreliable(
            *pSession, pSession->CoreEndpoint, message );
    }

    void PushChanged( Server &server, const uint32_t accountID ) {
        edStore message;
        message.updateCRC(
            edNetRPC::MessageID( OpenTDURPC::kFriendsChangedEvent ) );
        PushToAccount( server, accountID, message );
    }

    void
    PushRequest( Server &server, const uint32_t fromID, const uint32_t toID ) {
        edStore message;
        message.updateCRC(
            edNetRPC::MessageID( OpenTDURPC::kFriendRequestEvent ) );
        message.writeInteger( int32_t( fromID ) );
        PushToAccount( server, toID, message );
    }

    void WriteError( RPCCall &call, const char *pReply, const uint8_t error ) {
        call.Reply.updateCRC( edNetRPC::MessageID( pReply ) );
        call.Reply.writeByte( error );
    }

    bool OnFriendsRequest( Server &server, RPCCall &call ) {
        const uint32_t targetID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 || call.Session.AccountID == 0u ) {
            return false;
        }

        const uint32_t localID = call.Session.AccountID;
        Database &database = server.getDatabase();
        Account target;
        edNetFriends::eRequestError error = edNetFriends::RE_Sent;
        if ( targetID == localID ) {
            error = edNetFriends::RE_Self;
        } else if ( !database.findAccountByID( targetID, target ) ) {
            error = edNetFriends::RE_UnknownUser;
        } else if ( database.areFriends( localID, targetID ) ) {
            error = edNetFriends::RE_AlreadyFriends;
        } else if ( database.hasFriendRequest( targetID, localID ) ) {
            error = database.addFriendship( localID, targetID )
                        ? edNetFriends::RE_Accepted
                        : edNetFriends::RE_Failed;
        } else if ( !database.addFriendRequest( localID, targetID ) ) {
            error = edNetFriends::RE_Failed;
        }

        OTDU_LOG_INFO( "Friends: %u asks %u -> %u\n", localID, targetID,
                       error );
        WriteError( call, OpenTDURPC::kFriendsRequestReply, error );
        if ( error == edNetFriends::RE_Sent ) {
            PushRequest( server, localID, targetID );
        } else if ( error == edNetFriends::RE_Accepted ) {
            PushChanged( server, localID );
            PushChanged( server, targetID );
        }
        return true;
    }

    bool OnFriendsAnswer( Server &server, RPCCall &call ) {
        const uint32_t fromID = call.Request.readUInteger();
        const bool bAccept = call.Request.readByte() != 0u;
        if ( call.Request.getStatus() != 0 || call.Session.AccountID == 0u ) {
            return false;
        }

        const uint32_t localID = call.Session.AccountID;
        Database &database = server.getDatabase();
        uint8_t error = edNetFriends::RE_Sent;
        if ( !database.hasFriendRequest( fromID, localID ) ) {
            error = database.areFriends( fromID, localID )
                        ? edNetFriends::RE_AlreadyFriends
                        : edNetFriends::RE_UnknownUser;
        } else if ( bAccept ) {
            error = database.addFriendship( fromID, localID )
                        ? edNetFriends::RE_Accepted
                        : edNetFriends::RE_Failed;
        } else {
            database.removeFriendRequest( fromID, localID );
        }

        OTDU_LOG_INFO( "Friends: %u %s %u -> %u\n", localID,
                       bAccept ? "accepts" : "denies", fromID, error );
        WriteError( call, OpenTDURPC::kFriendsAnswerReply, error );
        if ( error == edNetFriends::RE_Accepted ) {
            PushChanged( server, fromID );
            PushChanged( server, localID );
        }
        return true;
    }

    bool OnFriendsList( Server &server, RPCCall &call ) {
        if ( call.Session.AccountID == 0u ) {
            return false;
        }

        edNetFriends::ListReply reply;
        for ( const FriendEntry &entry : server.getDatabase().getFriends(
                  call.Session.AccountID, edNetFriends::kMaxFriends ) ) {
            reply.Friends.push_back( { entry.UserID, entry.Nick } );
        }
        reply.write( call.Reply );
        return true;
    }

    bool OnFriendsGetIDs( Server &server, RPCCall &call ) {
        edNetFriends::FriendIDsRequest request;
        if ( !request.parse( call.Request ) ) {
            return false;
        }

        // Profile ids are TDU user ids. Ids that aren't the caller's friends
        // are dropped, so the reply can't be used to probe accounts.
        edNetFriends::FriendIDsReply reply;
        const std::vector<FriendEntry> friends =
            server.getDatabase().getFriends( call.Session.AccountID,
                                             edNetFriends::kMaxFriends );
        for ( const uint64_t xuid : request.XUIDs ) {
            const bool bFriend =
                std::any_of( friends.begin(), friends.end(),
                             [xuid]( const FriendEntry &entry ) {
                                 return uint64_t( entry.UserID ) == xuid;
                             } );
            if ( bFriend ) {
                reply.Entries.push_back( { uint32_t( xuid ), xuid } );
            }
        }
        reply.write( call.Reply );
        return true;
    }
} // namespace

void RegisterFriendsRequests( Server &server, ActionService &actions ) {
    actions.registerRPC( OpenTDURPC::kFriendsRequest,
                         [&server]( RPCCall &call ) {
                             return OnFriendsRequest( server, call );
                         } );
    actions.registerRPC( OpenTDURPC::kFriendsAnswer,
                         [&server]( RPCCall &call ) {
                             return OnFriendsAnswer( server, call );
                         } );
    actions.registerRPC( OpenTDURPC::kFriendsList, [&server]( RPCCall &call ) {
        return OnFriendsList( server, call );
    } );
    actions.registerRPC( edNetRPC::RFriendsGetIDs(),
                         "coreresquests::r_friends_getids",
                         [&server]( RPCCall &call ) {
                             return OnFriendsGetIDs( server, call );
                         } );
}
