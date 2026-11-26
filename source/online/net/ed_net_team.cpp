#include "shared.h"
#include "ed_net_team.h"

#include <algorithm>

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

    uint64_t ComputeClubRatingDelta( const bool bTheyWereBetter,
                                     const uint64_t mine,
                                     const uint64_t theirs ) {
        // FUN_00881160
        static constexpr int64_t kBaseDelta = 111;

        const uint64_t gap = ( mine >= theirs ) ? mine - theirs : theirs - mine;
        const int64_t scaled = int64_t( gap * 5ull / 10000ull );
        const bool bUnexpected =
            bTheyWereBetter ? theirs <= mine : mine < theirs;
        const int64_t delta =
            bUnexpected ? kBaseDelta + scaled : kBaseDelta - scaled;
        return uint64_t(
            std::clamp( delta, kMinClubRatingDelta, kMaxClubRatingDelta ) );
    }

    void StatsTeamFilter::write( edStore &out ) const {
        out.writeByte( Mode );
        out.writeInteger( int32_t( Country ) );
        out.writeInteger( int32_t( LevelMin ) );
        out.writeInteger( int32_t( LevelMax ) );
    }

    void StatsTeamFilter::parse( edStore &in ) {
        Mode = in.readByte();
        Country = in.readUInteger();
        LevelMin = in.readUInteger();
        LevelMax = in.readUInteger();
    }

    void StatsTeamRequest::write( edStore &out ) const {
        out.writeInteger( int32_t( StartOrTeam ) );
        out.writeInteger( int32_t( Count ) );
        Filter.write( out );
    }

    void StatsTeamRequest::parse( edStore &in ) {
        StartOrTeam = in.readUInteger();
        Count = in.readUInteger();
        Filter.parse( in );
    }

    void StatsTeamReply::write( edStore &out ) const {
        out.writeByte( Header );
        for ( const StatsTeamRow &row : Rows ) {
            out.writeString( row.Name.substr( 0, 16 ).c_str() );
            out.writeInteger( int32_t( row.TeamID ) );
            out.writeInteger( int32_t( row.Level ) );
            out.writeInteger( int32_t( row.Country ) );
            out.writeInteger( row.Score );
            out.writeInteger( int32_t( row.SortKey ) );
            out.writeInteger( int32_t( row.Rank ) );
        }
    }

    bool StatsTeamReply::parse( edStore &in ) {
        Header = in.readByte();
        Rows.clear();
        while ( in.isWithinBounds() && Rows.size() < kMaxStatsTeamRows ) {
            StatsTeamRow row;
            char name[17] = {};
            in.readStringNoAlloc( name, 16 );
            row.Name = name;
            row.TeamID = in.readUInteger();
            row.Level = in.readUInteger();
            row.Country = in.readUInteger();
            row.Score = in.readInteger();
            row.SortKey = in.readUInteger();
            row.Rank = in.readUInteger();
            if ( in.getStatus() != 0 ) {
                return false;
            }
            Rows.push_back( row );
        }
        return in.getStatus() == 0;
    }

    void StatsMemberReply::write( edStore &out ) const {
        out.writeInteger( int32_t( Header ) );
        for ( const StatsMemberRow &row : Rows ) {
            out.writeInteger( int32_t( row.UserID ) );
            out.writeInteger( int32_t( row.Level ) );
            out.writeInteger( row.Score );
            out.writeString( row.Name.substr( 0, 16 ).c_str() );
            out.writeInteger( int32_t( row.Unknown1C ) );
            out.writeULongLong( row.Xuid );
        }
    }

    bool StatsMemberReply::parse( edStore &in, const bool bWithXuid ) {
        Header = in.readUInteger();
        Rows.clear();
        while ( in.isWithinBounds() && Rows.size() < kMaxStatsMemberRows ) {
            StatsMemberRow row;
            row.UserID = in.readUInteger();
            row.Level = in.readUInteger();
            row.Score = in.readInteger();
            char name[17] = {};
            in.readStringNoAlloc( name, 16 );
            row.Name = name;
            if ( bWithXuid ) {
                row.Unknown1C = in.readUInteger();
                row.Xuid = in.readULongLong();
            }
            if ( in.getStatus() != 0 ) {
                return false;
            }
            Rows.push_back( row );
        }
        return in.getStatus() == 0;
    }

    void StatsMemberScoreUpdate::write( edStore &out ) const {
        out.writeInteger( int32_t( TeamID ) );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( Level ) );
        out.writeInteger( int32_t( Rating ) );
    }

    void StatsMemberScoreUpdate::parse( edStore &in ) {
        TeamID = in.readUInteger();
        UserID = in.readUInteger();
        Level = in.readUInteger();
        Rating = in.readUInteger();
    }

    void StatsTeamScoreUpdate::write( edStore &out ) const {
        out.writeString( Name.c_str() );
        out.writeInteger( int32_t( TeamID ) );
        out.writeInteger( int32_t( Level ) );
        out.writeInteger( int32_t( Region ) );
        out.writeInteger( int32_t( Rating ) );
    }

    void StatsTeamScoreUpdate::parse( edStore &in ) {
        char name[kMaxNameLength + 2] = {};
        in.readStringNoAlloc( name, kMaxNameLength + 1 );
        Name = name;
        TeamID = in.readUInteger();
        Level = in.readUInteger();
        Region = in.readUInteger();
        Rating = in.readUInteger();
    }
} // namespace edNetTeam
