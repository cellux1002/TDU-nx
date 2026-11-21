#include "shared.h"
#include "ed_net_ranking.h"

#include "core/ed_store.h"
#include "ed_net_rpc.h"

namespace edNetRanking {
    static bool ReadRows( edStore &in, std::vector<Row> &outRows ) {
        const int32_t count = in.readInteger();
        if ( in.getStatus() != 0 || count < 0 || count > kMaxRows ) {
            return false;
        }
        outRows.resize( size_t( count ) );
        for ( Row &row : outRows ) {
            if ( !row.parse( in ) ) {
                return false;
            }
        }
        return true;
    }

    static void WriteRows( edStore &out, const std::vector<Row> &rows ) {
        const int32_t count =
            int32_t( std::min<size_t>( rows.size(), kMaxRows ) );
        out.writeInteger( count );
        for ( int32_t i = 0; i < count; i++ ) {
            rows[size_t( i )].write( out );
        }
    }

    void Filters::write( edStore &out ) const {
        out.writeByte( Mode );
        out.writeInteger( Country );
        out.writeInteger( Level );
    }

    bool Filters::parse( edStore &in ) {
        Mode = in.readByte();
        Country = in.readInteger();
        Level = in.readInteger();
        return in.getStatus() == 0;
    }

    void Row::write( edStore &out ) const {
        out.writeInteger( Rank );
        out.writeInteger( int32_t( UserID ) );
        char nickname[kNicknameLength + 1] = {};
        memcpy( nickname, Nickname, kNicknameLength );
        out.writeString( nickname );
        out.writeInteger( Country );
        out.writeInteger( Level );
        out.writeInteger( Score );
        out.writeInteger( CarID );
    }

    bool Row::parse( edStore &in ) {
        Rank = in.readInteger();
        UserID = in.readUInteger();
        char nickname[kNicknameLength + 1] = {};
        in.readStringNoAlloc( nickname, kNicknameLength );
        memcpy( Nickname, nickname, kNicknameLength );
        Country = in.readInteger();
        Level = in.readInteger();
        Score = in.readInteger();
        CarID = in.readInteger();
        return in.getStatus() == 0;
    }

    void SoloWriteRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRUpdateStatsSolo() );
        out.writeInteger( int32_t( UserID ) );
        out.writeByte( Theme );
        out.writeULongLong( SpotHashcode );
        out.writeInteger( Region );
        out.writeInteger( Level );
        out.writeInteger( Score );
        out.writeInteger( CarID );
        out.writeString( Nickname );
    }

    bool SoloWriteRequest::parse( edStore &in ) {
        UserID = in.readUInteger();
        Theme = in.readByte();
        SpotHashcode = in.readULongLong();
        Region = in.readInteger();
        Level = in.readInteger();
        Score = in.readInteger();
        CarID = in.readInteger();
        in.readStringNoAlloc( Nickname, kNicknameLength );
        return in.getStatus() == 0;
    }

    void MultiWriteRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRUpdateStatsMulti() );
        out.writeByte( Type );
        out.writeInteger( int32_t( LocalUserID ) );
        out.writeInteger( int32_t( UserID ) );
        const int32_t count = std::min( Count, kMaxMultiPlayers );
        out.writeInteger( count );
        for ( int32_t i = 0; i < count; i++ ) {
            out.writeInteger( int32_t( UserIDs[i] ) );
            out.writeByte( Ranks[i] );
            out.writeInteger( int32_t( Countries[i] ) );
            out.writeInteger( int32_t( Levels[i] ) );
            char nickname[kNicknameLength + 1] = {};
            memcpy( nickname, Nicknames[i], kNicknameLength );
            out.writeString( nickname );
        }
    }

    bool MultiWriteRequest::parse( edStore &in ) {
        Type = in.readByte();
        LocalUserID = in.readUInteger();
        UserID = in.readUInteger();
        Count = in.readInteger();
        if ( in.getStatus() != 0 || Count < 0 || Count > kMaxMultiPlayers ) {
            return false;
        }
        for ( int32_t i = 0; i < Count; i++ ) {
            UserIDs[i] = in.readUInteger();
            Ranks[i] = in.readByte();
            Countries[i] = in.readUInteger();
            Levels[i] = in.readUInteger();
            char nickname[kNicknameLength + 1] = {};
            in.readStringNoAlloc( nickname, kNicknameLength );
            memcpy( Nicknames[i], nickname, kNicknameLength );
        }
        return in.getStatus() == 0;
    }

    void WriteReply::write( edStore &out, const uint16_t replyID ) const {
        out.updateCRC( replyID );
        out.writeInteger( Value );
    }

    bool WriteReply::parse( edStore &in ) {
        Value = in.readInteger();
        return in.getStatus() == 0;
    }

    void SoloRankRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRReadSoloChallRank() );
        out.writeByte( Type );
        out.writeULongLong( SpotHashcode );
        out.writeInteger( StartRank );
        out.writeInteger( NumRows );
    }

    bool SoloRankRequest::parse( edStore &in ) {
        Type = in.readByte();
        SpotHashcode = in.readULongLong();
        StartRank = in.readInteger();
        NumRows = in.readInteger();
        return in.getStatus() == 0;
    }

    void SoloAroundRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRReadSoloChallAround() );
        out.writeByte( Type );
        out.writeULongLong( SpotHashcode );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( NumRows );
        out.writeInteger( NumLines );
    }

    bool SoloAroundRequest::parse( edStore &in ) {
        Type = in.readByte();
        SpotHashcode = in.readULongLong();
        UserID = in.readUInteger();
        NumRows = in.readInteger();
        NumLines = in.readInteger();
        return in.getStatus() == 0;
    }

    void GlobalRankRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRReadGlobalRank() );
        out.writeByte( Type );
        out.writeInteger( StartRank );
        out.writeInteger( NumRows );
        Filter.write( out );
    }

    bool GlobalRankRequest::parse( edStore &in ) {
        Type = in.readByte();
        StartRank = in.readInteger();
        NumRows = in.readInteger();
        return Filter.parse( in );
    }

    void GlobalAroundRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRReadGlobalAround() );
        out.writeByte( Type );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( NumRows );
        out.writeInteger( NumLines );
        Filter.write( out );
    }

    bool GlobalAroundRequest::parse( edStore &in ) {
        Type = in.readByte();
        UserID = in.readUInteger();
        NumRows = in.readInteger();
        NumLines = in.readInteger();
        return Filter.parse( in );
    }

    void GlobalUsersRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingRReadGlobalUsers() );
        out.writeByte( Type );
        const int32_t count =
            int32_t( std::min<size_t>( UserIDs.size(), kMaxUserIDs ) );
        out.writeInteger( count );
        for ( int32_t i = 0; i < count; i++ ) {
            out.writeInteger( int32_t( UserIDs[size_t( i )] ) );
        }
    }

    bool GlobalUsersRequest::parse( edStore &in ) {
        Type = in.readByte();
        const int32_t count = in.readInteger();
        if ( in.getStatus() != 0 || count < 0 || count > kMaxUserIDs ) {
            return false;
        }
        UserIDs.resize( size_t( count ) );
        for ( uint32_t &userID : UserIDs ) {
            userID = in.readUInteger();
        }
        return in.getStatus() == 0;
    }

    void SoloReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingAReadSoloChall() );
        out.writeULongLong( Header );
        WriteRows( out, Rows );
    }

    bool SoloReply::parse( edStore &in ) {
        Header = in.readULongLong();
        return in.getStatus() == 0 && ReadRows( in, Rows );
    }

    void GlobalReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RankingAReadGlobal() );
        out.writeByte( Header );
        WriteRows( out, Rows );
    }

    bool GlobalReply::parse( edStore &in ) {
        Header = in.readByte();
        return in.getStatus() == 0 && ReadRows( in, Rows );
    }
} // namespace edNetRanking
