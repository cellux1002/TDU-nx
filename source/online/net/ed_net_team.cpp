#include "shared.h"
#include "ed_net_team.h"

#include "core/ed_store.h"
#include "online/net/ed_net_rpc.h"

namespace edNetTeam {
    static constexpr const char *kTeamDetailsSignature =
        "STeamDetails 09/06/2006";
    static constexpr const char *kTeamMemberDetailsSignature =
        "STeamMemberDetails 06/07/2006";

    static std::string ReadString( edStore &in, const uint32_t maxLength ) {
        std::vector<char> buffer( maxLength + 1u, '\0' );
        in.readStringNoAlloc( buffer.data(), maxLength );
        return std::string( buffer.data() );
    }

    static void WriteString( edStore &out,
                             const std::string &value,
                             const uint32_t maxLength ) {
        out.writeString( value.substr( 0, maxLength ).c_str() );
    }

    static bool
    PopObject( edStore &in, std::vector<uint8_t> &buffer, edStore &outStore ) {
        outStore.bindExternalBuffer( buffer.data(), uint32_t( buffer.size() ) );
        outStore.clear();
        return in.popObjectNoAlloc( outStore );
    }

    void TeamDetails::write( edStore &out ) const {
        // FUN_00417cd0
        edStore details;
        details.updateCRC( edNetRPC::MessageID( kTeamDetailsSignature ) );
        WriteString( details, Description, kMaxDescriptionLength );
        WriteString( details, Name, kMaxNameLength );
        WriteString( details, Text2, kMaxNameLength );
        WriteString( details, Text3, kMaxNameLength );
        details.writeInteger( int32_t( TeamID ) );
        details.writeInteger( int32_t( Reputation ) );
        details.writeInteger( int32_t( Level ) );
        details.writeInteger( int32_t( Field5C ) );
        details.writeInteger( int32_t( Field60 ) );
        details.writeULongLong( SpotHashcode );
        out.writeObject( details );
    }

    bool TeamDetails::parse( edStore &in ) {
        // FUN_417c20
        std::vector<uint8_t> buffer( kMaxDetailsObjectSize );
        edStore details;
        if ( !PopObject( in, buffer, details ) ||
             details.compareStreamCRC(
                 edNetRPC::MessageID( kTeamDetailsSignature ) ) != 0 ) {
            return false;
        }
        Description = ReadString( details, kMaxDescriptionLength );
        Name = ReadString( details, kMaxNameLength );
        Text2 = ReadString( details, kMaxNameLength );
        Text3 = ReadString( details, kMaxNameLength );
        TeamID = details.readUInteger();
        Reputation = details.readUInteger();
        Level = details.readUInteger();
        Field5C = details.readUInteger();
        Field60 = details.readUInteger();
        SpotHashcode = details.readULongLong();
        return details.getStatus() == 0;
    }

    void TeamMemberDetails::write( edStore &out ) const {
        // FUN_417b90
        edStore member;
        member.updateCRC( edNetRPC::MessageID( kTeamMemberDetailsSignature ) );
        member.writeInteger( int32_t( UserID ) );
        member.writeInteger( int32_t( TeamID ) );
        member.writeULongLong( Field08 );
        WriteString( member, Nickname, kMaxNameLength );
        WriteString( member, Text2, kMaxNameLength );
        member.writeInteger( Field30 );
        member.writeInteger( Field34 );
        member.writeInteger( int32_t( Rights ) );
        member.writeInteger( int32_t( Field3C ) );
        member.writeInteger( int32_t( Field40 ) );
        out.writeObject( member );
    }

    bool TeamMemberDetails::parse( edStore &in ) {
        // FUN_417af0
        std::vector<uint8_t> buffer( kMaxDetailsObjectSize );
        edStore member;
        if ( !PopObject( in, buffer, member ) ||
             member.compareStreamCRC(
                 edNetRPC::MessageID( kTeamMemberDetailsSignature ) ) != 0 ) {
            return false;
        }
        UserID = member.readUInteger();
        TeamID = member.readUInteger();
        Field08 = member.readULongLong();
        Nickname = ReadString( member, kMaxNameLength );
        Text2 = ReadString( member, kMaxNameLength );
        Field30 = member.readInteger();
        Field34 = member.readInteger();
        Rights = member.readUInteger();
        Field3C = member.readUInteger();
        Field40 = member.readUInteger();
        return member.getStatus() == 0;
    }

    void WriteMemberList( edStore &out,
                          const std::vector<TeamMemberDetails> &members ) {
        edStore list;
        list.updateCRC( 0u );
        for ( const TeamMemberDetails &member : members ) {
            member.write( list );
        }
        out.writeObject( list );
    }

    bool ParseMemberList( edStore &in,
                          const int32_t count,
                          std::vector<TeamMemberDetails> &outMembers ) {
        // FUN_874460 (a_teammember_enum)
        outMembers.clear();
        std::vector<uint8_t> buffer( kMaxListObjectSize );
        edStore list;
        if ( !in.isWithinBounds() || !PopObject( in, buffer, list ) ) {
            return count == 0;
        }
        while ( list.isWithinBounds() &&
                int32_t( outMembers.size() ) < count ) {
            TeamMemberDetails member;
            if ( !member.parse( list ) ) {
                break;
            }
            outMembers.push_back( member );
        }
        return int32_t( outMembers.size() ) == count;
    }

    void WriteFriendTeams( edStore &out,
                           const std::vector<FriendTeam> &teams ) {
        edStore list;
        list.updateCRC( 0u );
        for ( const FriendTeam &entry : teams ) {
            entry.Team.write( list );
            list.writeInteger( int32_t( entry.UserID ) );
            list.writeInteger( entry.NumMembers );
        }
        out.writeObject( list );
    }

    bool ParseFriendTeams( edStore &in,
                           const int32_t count,
                           std::vector<FriendTeam> &outTeams ) {
        // FUN_873940 (a_friends_teams)
        outTeams.clear();
        std::vector<uint8_t> buffer( kMaxListObjectSize );
        edStore list;
        if ( !in.isWithinBounds() || !PopObject( in, buffer, list ) ) {
            return count == 0;
        }
        while ( list.isWithinBounds() && int32_t( outTeams.size() ) < count ) {
            FriendTeam entry;
            if ( !entry.Team.parse( list ) ) {
                break;
            }
            entry.UserID = list.readUInteger();
            entry.NumMembers = list.readInteger();
            outTeams.push_back( entry );
        }
        return int32_t( outTeams.size() ) == count;
    }
} // namespace edNetTeam
