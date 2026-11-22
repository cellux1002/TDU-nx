#include "shared.h"
#include "news_requests.h"

#include "database/database.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_news.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/ed_net_team.h"

#include <ctime>

namespace {
    uint16_t GetTodayDate() {
        const time_t now = time( nullptr );
        const struct tm *pNow = gmtime( &now );
        if ( pNow == nullptr ) {
            return 0u;
        }
        return edNetNews::PackDate( uint32_t( pNow->tm_year + 1900 ),
                                    uint32_t( pNow->tm_mon + 1 ),
                                    uint32_t( pNow->tm_mday ) );
    }

    bool OnGetLastNewsBuffer( Server &server, RPCCall &call ) {
        // FUN_00878030
        const uint32_t driverID = call.Request.readUInteger();
        const uint32_t teamID = call.Request.readUInteger();
        const uint16_t language = uint16_t( call.Request.readUInteger() );
        call.Request.readInteger();
        const uint32_t lastNewsID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 || call.Session.AccountID == 0u ) {
            return false;
        }
        if ( driverID != call.Session.AccountID ) {
            OTDU_LOG_WARN( "News: driver id %u sent by account %u\n", driverID,
                           call.Session.AccountID );
        }

        const std::vector<edNetNews::Entry> news =
            server.getDatabase().getNewsAfter(
                lastNewsID, call.Session.AccountID, teamID, language,
                NewsRequests::kMaxNewsPerReply );

        call.Reply.updateCRC( edNetRPC::AGetLastNewsBuffer() );
        call.Reply.writeByte( 0u );
        call.Reply.writeInteger( 0 );
        call.Reply.writeInteger( int32_t( news.size() ) );
        if ( !news.empty() ) {
            edStore buffer;
            edNetNews::WriteBuffer( buffer, news );
            call.NetBuffer.assign( buffer.getBuffer(),
                                   buffer.getBuffer() +
                                       buffer.getWrittenSize() );
            call.bUseNetBuffer = true;
        }

        OTDU_LOG_DEBUG( "News: %u news after %u for account %u\n",
                        uint32_t( news.size() ), lastNewsID,
                        call.Session.AccountID );
        return true;
    }

    bool OnCreateNews( Server &server, RPCCall &call ) {
        // News::r_createnews long form FUN_00877e70 (club code: GMClub,
        // GMLiving "answ"): sender, target user, target team, date text,
        // then the news entry fields. Reply 0x873390: u8 status (0 = OK),
        // u32, u32.
        NewsRow row;
        edNetNews::Entry &entry = row.Entry;
        entry.SenderID = call.Request.readUInteger();
        row.TargetUser = call.Request.readUInteger();
        row.TargetTeam = call.Request.readUInteger();
        char date[0x20] = {};
        call.Request.readStringNoAlloc( date, sizeof( date ) - 1 );
        entry.Title.parse( call.Request, edNetNews::kMaxTitleLength );
        entry.Text.parse( call.Request, edNetNews::kMaxTextLength );
        entry.Kind = call.Request.readByte();
        entry.SubKind = call.Request.readByte();
        char text[0x100] = {};
        call.Request.readStringNoAlloc( text, edNetNews::kMaxLineLength );
        entry.Line0 = text;
        memset( text, 0, sizeof( text ) );
        call.Request.readStringNoAlloc( text, edNetNews::kMaxLineLength );
        entry.Line1 = text;
        entry.SpotHashcode = call.Request.readULongLong();
        memset( text, 0, sizeof( text ) );
        call.Request.readStringNoAlloc( text, edNetNews::kMaxClubNameLength );
        entry.ClubName = text;
        memset( text, 0, sizeof( text ) );
        call.Request.readStringNoAlloc( text, edNetNews::kMaxSenderNameLength );
        entry.SenderName = text;
        entry.TeamID = call.Request.readUInteger();
        entry.TargetID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 || call.Session.AccountID == 0u ) {
            return false;
        }

        // OTDU: only club news, sent as the logged-in account, to a user or
        // to the sender's own team
        Database &database = server.getDatabase();
        edNetTeam::TeamMemberDetails member;
        // GMClub posts the leaving news after its member delete (case 9):
        // the sender may only speak for themselves then
        const bool bLeavingNews = entry.TargetID == call.Session.AccountID &&
                                  entry.TeamID == row.TargetTeam;
        const bool bTeamOK =
            row.TargetTeam == 0u || bLeavingNews ||
            ( database.findTeamMember( call.Session.AccountID, member ) &&
              member.TeamID == row.TargetTeam );
        const bool bOK = entry.Kind == edNetNews::K_Club &&
                         entry.SenderID == call.Session.AccountID &&
                         ( row.TargetUser != 0u || row.TargetTeam != 0u ) &&
                         bTeamOK;
        uint32_t newsID = 0u;
        if ( bOK ) {
            entry.Date = GetTodayDate();
            newsID = database.addNews( row );
        }
        OTDU_LOG_INFO( "News: club news from %u to user %u / team %u (sub "
                       "kind %u) -> %u\n",
                       entry.SenderID, row.TargetUser, row.TargetTeam,
                       uint32_t( entry.SubKind ), newsID );
        call.Reply.updateCRC( edNetRPC::ACreateNews() );
        call.Reply.writeByte( newsID != 0u ? 0u : 1u );
        call.Reply.writeInteger( int32_t( newsID ) );
        call.Reply.writeInteger( 0 );
        return true;
    }

    bool OnDebugPostNews( Server &server, RPCCall &call ) {
        uint8_t entryBuffer[0x1000] = {};
        edStore entryStore;
        entryStore.bindExternalBuffer( entryBuffer, sizeof( entryBuffer ) );
        entryStore.clear();
        if ( !call.Request.popObjectNoAlloc( entryStore ) ) {
            return false;
        }

        NewsRow row;
        if ( !row.Entry.parse( entryStore ) ) {
            return false;
        }
        row.TargetUser = call.Request.readUInteger();
        row.TargetTeam = call.Request.readUInteger();
        row.Language = call.Request.readUShort();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        if ( row.Entry.Date == 0u ) {
            row.Entry.Date = GetTodayDate();
        }

        const uint32_t newsID = server.getDatabase().addNews( row );
        OTDU_LOG_INFO( "News: debug post %u (target user %u)\n", newsID,
                       row.TargetUser );
        call.Reply.updateCRC(
            edNetRPC::MessageID( NewsRequests::kDebugPostNewsReply ) );
        call.Reply.writeInteger( int32_t( newsID ) );
        return true;
    }
    bool PushToSession( Server &server,
                        ClientSession &session,
                        const edStore &message ) {
        if ( session.CoreEndpoint.IP == 0u ) {
            return false;
        }
        return server.getProxyService().getActionService().sendUnreliable(
            session, session.CoreEndpoint, message );
    }

    bool OnNotifyUser( Server &server, RPCCall &call ) {
        const uint32_t userID = call.Request.readUInteger();
        uint8_t objectBuffer[NewsRequests::kMaxNotifyObjectSize] = {};
        edStore object;
        object.bindExternalBuffer( objectBuffer, sizeof( objectBuffer ) );
        object.clear();
        if ( call.Request.getStatus() != 0 ||
             !call.Request.popObjectNoAlloc( object ) ) {
            return false;
        }

        ClientSession *pTarget =
            server.getProxyService().findSessionByAccount( userID );
        const bool bDelivered =
            pTarget != nullptr && PushToSession( server, *pTarget, object );
        OTDU_LOG_INFO( "r_notify_user: 0x%04X from account %u to %u (%s)\n",
                       object.getStreamCRC(), call.Session.AccountID, userID,
                       bDelivered ? "sent" : "not online" );
        call.Reply.updateCRC( edNetRPC::RNotifyUser() );
        call.Reply.writeByte( bDelivered ? 1u : 0u );
        return true;
    }
} // namespace

void SendLoginNewsBroadcasts( Server &server, ClientSession &session ) {
    for ( const std::string &text : server.getConfig().NewsBroadcasts ) {
        edStore message;
        edNetNews::WriteNotifyText( message, text );
        PushToSession( server, session, message );
    }
}

void PostStartupNews( Server &server ) {
    for ( const std::string &post : server.getConfig().NewsPosts ) {
        NewsRow row;
        const size_t separator = post.find( '|' );
        row.Entry.Title.Text = post.substr( 0, separator );
        if ( separator != std::string::npos ) {
            row.Entry.Text.Text = post.substr( separator + 1 );
        }

        row.Entry.Kind = edNetNews::K_System;
        row.Entry.SubKind = edNetNews::kLayoutPlain;
        row.Entry.SenderName = "OpenTDU";
        row.Entry.Date = GetTodayDate();

        const uint32_t newsID = server.getDatabase().addNews( row );
        OTDU_LOG_ALWAYS( "News %u posted: '%s'\n", newsID,
                         row.Entry.Title.Text.c_str() );
    }
}

void RegisterNewsRequests( Server &server, ActionService &actions ) {
    actions.registerRPC( edNetRPC::RGetLastNewsBuffer(),
                         "News::r_getlastnewsbuffer",
                         [&server]( RPCCall &call ) {
                             return OnGetLastNewsBuffer( server, call );
                         } );
    actions.registerRPC(
        edNetRPC::RCreateNews(), "News::r_createnews",
        [&server]( RPCCall &call ) { return OnCreateNews( server, call ); } );
    if ( server.getConfig().bDebugRPCs ) {
        actions.registerRPC( edNetRPC::RNotifyUser(),
                             "coreresquests::r_notify_user",
                             [&server]( RPCCall &call ) {
                                 return OnNotifyUser( server, call );
                             } );
        actions.registerRPC( NewsRequests::kDebugPostNews,
                             [&server]( RPCCall &call ) {
                                 return OnDebugPostNews( server, call );
                             } );
    }
}
