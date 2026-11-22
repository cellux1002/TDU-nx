#include "shared.h"
#include "team_requests.h"

#include "database/database.h"
#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"
#include "online/net/ed_net_team.h"

using namespace edNetTeam;

namespace {
    void WriteResult( RPCCall &call, const uint16_t replyID, const bool bOK ) {
        call.Reply.updateCRC( replyID );
        call.Reply.writeInteger( bOK ? kResultOK : kResultFailed );
    }

    TeamMemberDetails ToClientMember( TeamMemberDetails member ) {
        member.Field34 = ( member.Rights == kRightsPresident ) ? 1 : 0;
        return member;
    }

    bool IsOfficer( const TeamMemberDetails &member ) {
        return member.Rights == kRightsPresident ||
               member.Rights == kRightsVicePresident;
    }

    bool FindRank( Database &database,
                   const uint32_t userID,
                   const uint32_t teamID,
                   TeamMemberDetails &outMember ) {
        return database.findTeamMember( userID, outMember ) &&
               outMember.TeamID == teamID;
    }

    bool OnTeamExist( Server &server, RPCCall &call ) {
        // FUN_875850
        call.Request.readUInteger();
        TeamDetails team;
        if ( !team.parse( call.Request ) ) {
            return false;
        }
        const bool bTaken = server.getDatabase().isTeamNameTaken( team.Name );
        call.Reply.updateCRC( edNetRPC::ATeamExist() );
        call.Reply.writeInteger( bTaken ? kResultFailed : kResultOK );
        return true;
    }

    bool OnTeamAdd( Server &server, RPCCall &call ) {
        // FUN_8756b0
        call.Request.readUInteger();
        TeamDetails team;
        if ( !team.parse( call.Request ) || call.Session.AccountID == 0u ) {
            return false;
        }

        Database &database = server.getDatabase();
        TeamMemberDetails existing;
        Account account;
        const bool bValid =
            !team.Name.empty() && !database.isTeamNameTaken( team.Name ) &&
            !database.findTeamMember( call.Session.AccountID, existing ) &&
            database.findAccountByID( call.Session.AccountID, account );
        if ( bValid ) {
            TeamMemberDetails president;
            president.UserID = call.Session.AccountID;
            president.Nickname = account.Nick;
            president.Field30 = 1;
            president.Rights = kRightsPresident;
            team.TeamID = database.createTeam( team, president );
        }

        const bool bOK = bValid && team.TeamID != 0u;
        OTDU_LOG_INFO( "Clubs: '%s' creation by %u -> %s (team %u)\n",
                       team.Name.c_str(), call.Session.AccountID,
                       bOK ? "OK" : "refused", team.TeamID );
        WriteResult( call, edNetRPC::ATeamAdd(), bOK );
        if ( bOK ) {
            team.write( call.Reply );
        }
        return true;
    }

    bool OnTeamDelete( Server &server, RPCCall &call ) {
        // FUN_875520
        call.Request.readUInteger();
        const uint32_t teamID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        Database &database = server.getDatabase();
        TeamMemberDetails requester;
        const bool bOK =
            FindRank( database, call.Session.AccountID, teamID, requester ) &&
            requester.Rights == kRightsPresident &&
            database.deleteTeam( teamID );
        OTDU_LOG_INFO( "Clubs: team %u deletion by %u -> %s\n", teamID,
                       call.Session.AccountID, bOK ? "OK" : "refused" );
        WriteResult( call, edNetRPC::ATeamDelete(), bOK );
        return true;
    }

    bool OnTeamUpdate( Server &server, RPCCall &call ) {
        // FUN_875380
        call.Request.readUInteger();
        TeamDetails update;
        if ( !update.parse( call.Request ) ) {
            return false;
        }
        Database &database = server.getDatabase();
        TeamDetails team;
        TeamMemberDetails requester;
        bool bOK = database.findTeam( update.TeamID, team ) &&
                   FindRank( database, call.Session.AccountID, update.TeamID,
                             requester ) &&
                   requester.Rights == kRightsPresident;
        if ( bOK ) {
            update.Name = team.Name;
            bOK = database.updateTeam( update );
        }
        WriteResult( call, edNetRPC::ATeamUpdate(), bOK );
        return true;
    }

    bool OnTeamDetails( Server &server, RPCCall &call ) {
        // FUN_875250
        call.Request.readUInteger();
        const uint32_t teamID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        TeamDetails team;
        const bool bOK = server.getDatabase().findTeam( teamID, team );
        WriteResult( call, edNetRPC::ATeamDetails(), bOK );
        if ( bOK ) {
            team.write( call.Reply );
        }
        return true;
    }

    bool OnMemberAdd( Server &server, RPCCall &call ) {
        // FUN_874cf0
        const uint32_t authorizerID = call.Request.readUInteger();
        TeamMemberDetails member;
        if ( !member.parse( call.Request ) || call.Session.AccountID == 0u ) {
            return false;
        }

        Database &database = server.getDatabase();
        TeamDetails team;
        TeamMemberDetails existing;
        TeamMemberDetails officer;
        Account account;
        const uint32_t requesterID = call.Session.AccountID;
        const bool bAuthorized =
            ( FindRank( database, requesterID, member.TeamID, officer ) &&
              IsOfficer( officer ) ) ||
            ( requesterID == member.UserID &&
              FindRank( database, authorizerID, member.TeamID, officer ) &&
              IsOfficer( officer ) );
        const bool bOK = bAuthorized &&
                         database.findTeam( member.TeamID, team ) &&
                         !database.findTeamMember( member.UserID, existing ) &&
                         database.findAccountByID( member.UserID, account ) &&
                         database.countTeamMembers( member.TeamID ) <
                             server.getConfig().TeamMemberCap;
        if ( bOK ) {
            member.Nickname = account.Nick;
            member.Rights = kRightsMember;
            database.addTeamMember( member );
        }
        OTDU_LOG_INFO( "Clubs: user %u joins team %u (by %u) -> %s\n",
                       member.UserID, member.TeamID, requesterID,
                       bOK ? "OK" : "refused" );
        WriteResult( call, edNetRPC::ATeamMemberAdd(), bOK );
        if ( bOK ) {
            member.write( call.Reply );
        }
        return true;
    }

    bool OnMemberDelete( Server &server, RPCCall &call ) {
        // FUN_874b50
        call.Request.readUInteger();
        const uint32_t teamID = call.Request.readUInteger();
        const uint32_t memberID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        Database &database = server.getDatabase();
        const uint32_t requesterID = call.Session.AccountID;
        TeamMemberDetails target;
        TeamMemberDetails requester;
        bool bOK = FindRank( database, memberID, teamID, target ) &&
                   FindRank( database, requesterID, teamID, requester );
        if ( bOK && requesterID == memberID ) {
            bOK = target.Rights != kRightsPresident ||
                  database.countTeamMembers( teamID ) == 1u;
        } else if ( bOK ) {
            bOK = IsOfficer( requester ) && target.Rights < requester.Rights;
        }
        if ( bOK ) {
            bOK = database.removeTeamMember( memberID );
            if ( bOK && database.countTeamMembers( teamID ) == 0u ) {
                database.deleteTeam( teamID );
            }
        }
        OTDU_LOG_INFO( "Clubs: user %u leaves team %u (by %u) -> %s\n",
                       memberID, teamID, requesterID, bOK ? "OK" : "refused" );
        WriteResult( call, edNetRPC::ATeamMemberDelete(), bOK );
        return true;
    }

    bool OnMemberUpdate( Server &server, RPCCall &call ) {
        // FUN_8749b0
        call.Request.readUInteger();
        TeamMemberDetails update;
        if ( !update.parse( call.Request ) ) {
            return false;
        }

        Database &database = server.getDatabase();
        TeamMemberDetails target;
        TeamMemberDetails requester;
        const bool bRightsValid = update.Rights == kRightsMember ||
                                  update.Rights == kRightsVicePresident ||
                                  update.Rights == kRightsPresident;
        bool bOK = bRightsValid &&
                   database.findTeamMember( update.UserID, target ) &&
                   FindRank( database, call.Session.AccountID, target.TeamID,
                             requester ) &&
                   requester.Rights == kRightsPresident;
        if ( bOK && target.Rights == kRightsPresident &&
             update.Rights != kRightsPresident ) {
            uint32_t numPresidents = 0u;
            for ( const TeamMemberDetails &member : database.getTeamMembers(
                      target.TeamID, server.getConfig().TeamMemberCap ) ) {
                numPresidents +=
                    ( member.Rights == kRightsPresident ) ? 1u : 0u;
            }
            bOK = numPresidents > 1u;
        }
        if ( bOK && update.Rights == kRightsPresident &&
             target.Rights != kRightsPresident &&
             requester.UserID != target.UserID ) {
            requester.Rights = kRightsMember;
            bOK = database.updateTeamMember( requester );
        }
        if ( bOK ) {
            target.Rights = update.Rights;
            target.Field30 = update.Field30;
            target.Field34 = update.Field34;
            target.Field3C = update.Field3C;
            target.Field40 = update.Field40;
            bOK = database.updateTeamMember( target );
        }
        OTDU_LOG_INFO( "Clubs: user %u rights %X (by %u) -> %s\n",
                       update.UserID, update.Rights, call.Session.AccountID,
                       bOK ? "OK" : "refused" );
        WriteResult( call, edNetRPC::ATeamMemberUpdate(), bOK );
        return true;
    }

    bool OnMemberDetails( Server &server, RPCCall &call ) {
        // FUN_874880
        call.Request.readUInteger();
        const uint32_t memberID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        TeamMemberDetails member;
        const bool bOK =
            server.getDatabase().findTeamMember( memberID, member );
        call.Reply.updateCRC( edNetRPC::ATeamMemberDetails() );
        call.Reply.writeInteger( bOK ? kResultOK : kResultNotMember );
        if ( bOK ) {
            ToClientMember( member ).write( call.Reply );
        }
        return true;
    }

    bool OnMemberEnum( Server &server, RPCCall &call ) {
        // FUN_8745a0
        call.Request.readUInteger();
        const uint32_t teamID = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        std::vector<TeamMemberDetails> members =
            server.getDatabase().getTeamMembers(
                teamID, server.getConfig().TeamMemberCap );
        for ( TeamMemberDetails &member : members ) {
            member = ToClientMember( member );
        }
        call.Reply.updateCRC( edNetRPC::ATeamMemberEnum() );
        call.Reply.writeInteger( int32_t( members.size() ) );
        WriteMemberList( call.Reply, members );
        return true;
    }

    bool OnFriendsTeams( Server &server, RPCCall &call ) {
        // FUN_873ae0
        call.Request.readUInteger();
        const uint32_t numFriends = call.Request.readUInteger();
        std::vector<uint32_t> friendIDs;
        for ( uint32_t i = 0; i < numFriends && call.Request.isWithinBounds();
              i++ ) {
            friendIDs.push_back( call.Request.readUInteger() );
        }
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        Database &database = server.getDatabase();
        std::vector<FriendTeam> teams;
        for ( const uint32_t friendID : friendIDs ) {
            TeamMemberDetails member;
            FriendTeam entry;
            if ( teams.size() >= TeamRequests::kMaxFriendTeams ||
                 !database.findTeamMember( friendID, member ) ||
                 !database.findTeam( member.TeamID, entry.Team ) ) {
                continue;
            }
            entry.UserID = friendID;
            entry.NumMembers =
                int32_t( database.countTeamMembers( member.TeamID ) );
            teams.push_back( entry );
        }
        call.Reply.updateCRC( edNetRPC::AFriendsTeams() );
        call.Reply.writeInteger( kResultOK );
        call.Reply.writeInteger( int32_t( teams.size() ) );
        WriteFriendTeams( call.Reply, teams );
        return true;
    }
} // namespace

void RegisterTeamRequests( Server &server, ActionService &actions ) {
    struct Entry {
        uint16_t ID;
        const char *pName;
        bool ( *pHandler )( Server &, RPCCall & );
    };
    const Entry entries[] = {
        {edNetRPC::RTeamExist(),         "club_r_team_exist",         OnTeamExist   },
        {edNetRPC::RTeamAdd(),           "team_r_team_add",           OnTeamAdd     },
        {edNetRPC::RTeamDelete(),        "club_r_team_delete",        OnTeamDelete  },
        {edNetRPC::RTeamUpdate(),        "club_r_team_update",        OnTeamUpdate  },
        {edNetRPC::RTeamDetails(),       "club_r_team_details",       OnTeamDetails },
        {edNetRPC::RTeamMemberAdd(),     "team_r_teammember_add",     OnMemberAdd   },
        {edNetRPC::RTeamMemberDelete(),  "club_r_teammember_delete",
         OnMemberDelete                                                             },
        {edNetRPC::RTeamMemberUpdate(),  "team_r_teammember_update",
         OnMemberUpdate                                                             },
        {edNetRPC::RTeamMemberDetails(), "team_r_teammember_details",
         OnMemberDetails                                                            },
        {edNetRPC::RTeamMemberEnum(),    "team_r_teammember_enum",    OnMemberEnum  },
        {edNetRPC::RFriendsTeams(),      "club_r_friends_teams",      OnFriendsTeams},
    };
    for ( const Entry &entry : entries ) {
        auto pHandler = entry.pHandler;
        actions.registerRPC(
            entry.ID, entry.pName,
            [&server, pHandler]( RPCCall &call ) {
                return pHandler( server, call );
            },
            Server::kTeamServicePort );
    }
}
