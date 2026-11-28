#include "shared.h"
#include "ed_net_custom_challenge.h"

#include "core/ed_store.h"

namespace edNetCustomChallenge {
    static constexpr uint32_t kMagicMDSC = 0x4d445343; // "MDSC"
    static constexpr uint32_t kMagicMDWV = 0x4d445756; // "MDWV"
    static constexpr size_t kMinIGEFileSize = 12u;

    static std::string ReadString( edStore &in, const uint32_t maxLength ) {
        // TODO: Quantify this AI slop
        std::vector<char> buffer( maxLength + 1u, '\0' );
        in.readStringNoAlloc( buffer.data(), maxLength );
        return std::string( buffer.data() );
    }

    static void WriteString( edStore &out,
                             const std::string &value,
                             const uint32_t maxLength ) {
        out.writeString( value.substr( 0, maxLength ).c_str() );
    }

    bool IsLowerScoreBetter( const uint32_t gameType ) {
        return gameType != GT_Speed && gameType != GT_Driving;
    }

    bool IsBetterScore( const uint32_t gameType,
                        const uint32_t score,
                        const uint32_t best ) {
        if ( score == 0u ) {
            return false;
        }
        if ( best == 0u ) {
            return true;
        }
        return IsLowerScoreBetter( gameType ) ? score < best : score > best;
    }

    bool IsValidIGEFile( const uint8_t *pData, const size_t size ) {
        if ( pData == nullptr || size < kMinIGEFileSize ||
             size > kMaxFileSize ) {
            return false;
        }
        const uint32_t magic =
            ( uint32_t( pData[0] ) << 24 ) | ( uint32_t( pData[1] ) << 16 ) |
            ( uint32_t( pData[2] ) << 8 ) | uint32_t( pData[3] );
        return magic == kMagicMDSC || magic == kMagicMDWV;
    }

    void SetRequest::write( edStore &out ) const {
        // FUN_00883e10
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( Duration ) );
        out.writeInteger( int32_t( Fee ) );
        out.writeInteger( int32_t( Reward ) );
        out.writeInteger( int32_t( Field4 ) );
        WriteString( out, Name, kMaxSetNameLength );
        out.writeInteger( int32_t( GameType ) );
        out.writeInteger( int32_t( Field7 ) );
    }

    bool SetRequest::parse( edStore &in ) {
        UserID = in.readUInteger();
        Duration = in.readUInteger();
        Fee = in.readUInteger();
        Reward = in.readUInteger();
        Field4 = in.readUInteger();
        Name = ReadString( in, kMaxSetNameLength );
        GameType = in.readUInteger();
        Field7 = in.readUInteger();
        return in.getStatus() == 0;
    }

    void TimeRequest::write( edStore &out ) const {
        // FUN_00883d50
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( ChallengeID ) );
        out.writeInteger( int32_t( Score ) );
        out.writeInteger( int32_t( CarID ) );
        out.writeInteger( int32_t( IGECRC ) );
    }

    bool TimeRequest::parse( edStore &in ) {
        UserID = in.readUInteger();
        ChallengeID = in.readUInteger();
        Score = in.readUInteger();
        CarID = in.readUInteger();
        IGECRC = in.readUInteger();
        return in.getStatus() == 0;
    }

    void CheckpointsRequest::write( edStore &out ) const {
        // FUN_00883c70
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( ChallengeID ) );
        out.writeInteger( int32_t( Score ) );
        out.writeInteger( int32_t( CarID ) );
        for ( const uint32_t checkpoint : Checkpoints ) {
            out.writeInteger( int32_t( checkpoint ) );
        }
        out.writeInteger( int32_t( IGECRC ) );
    }

    bool CheckpointsRequest::parse( edStore &in ) {
        UserID = in.readUInteger();
        ChallengeID = in.readUInteger();
        Score = in.readUInteger();
        CarID = in.readUInteger();
        for ( uint32_t &checkpoint : Checkpoints ) {
            checkpoint = in.readUInteger();
        }
        IGECRC = in.readUInteger();
        return in.getStatus() == 0;
    }

    void TimeReply::write( edStore &out ) const {
        out.writeByte( Status );
        out.writeInteger( int32_t( BestScore ) );
        out.writeInteger( int32_t( BestDriverID ) );
    }

    bool TimeReply::parse( edStore &in ) {
        // FUN_008854a0
        Status = in.readByte();
        if ( in.isWithinBounds() ) {
            BestScore = in.readUInteger();
        }
        if ( in.isWithinBounds() ) {
            BestDriverID = in.readUInteger();
        }
        return in.getStatus() == 0;
    }

    void ValidReply::write( edStore &out ) const {
        out.writeByte( bValid ? 1u : 0u );
        if ( !bValid ) {
            return;
        }
        out.writeInteger( int32_t( Popularity ) );
        WriteString( out, Name, kMaxValidNameLength );
        out.writeInteger( int32_t( TimeLeft ) );
        out.writeInteger( int32_t( Fee ) );
        out.writeInteger( int32_t( Reward ) );
        out.writeInteger( int32_t( GameType ) );
    }

    bool ValidReply::parse( edStore &in ) {
        // FUN_008854a0
        *this = ValidReply();
        bValid = in.readByte() == 1u;
        if ( !bValid ) {
            return in.getStatus() == 0;
        }
        Popularity = in.readUInteger();
        Name = ReadString( in, kMaxValidNameLength + 1u );
        uint32_t *pOptional[] = { &TimeLeft, &Fee, &Reward, &GameType };
        for ( uint32_t *pValue : pOptional ) {
            if ( !in.isWithinBounds() ) {
                break;
            }
            *pValue = in.readUInteger();
        }
        return in.getStatus() == 0;
    }

    void ListRecord::write( edStore &out ) const {
        out.writeInteger( int32_t( CreatorID ) );
        out.writeInteger( int32_t( TimeLeft ) );
        out.writeInteger( int32_t( Fee ) );
        out.writeInteger( int32_t( Reward ) );
        out.writeInteger( int32_t( BestScore ) );
        out.writeInteger( int32_t( BestDriverID ) );
        WriteString( out, Name, kMaxListNameLength );
        out.writeInteger( int32_t( BestCarID ) );
        out.writeInteger( int32_t( GameType ) );
        out.writeInteger( int32_t( ChallengeID ) );
        out.writeByte( bFileByID ? 1u : 0u );
        out.writeInteger( int32_t( Popularity ) );
        out.writeULongLong( CreatorXUID );
        out.writeULongLong( BestDriverXUID );
        out.writeByte( Hardcore );
    }

    bool ListRecord::parse( edStore &in ) {
        // FUN_0079cea0
        CreatorID = in.readUInteger();
        TimeLeft = in.readUInteger();
        Fee = in.readUInteger();
        Reward = in.readUInteger();
        BestScore = in.readUInteger();
        BestDriverID = in.readUInteger();
        Name = ReadString( in, kMaxListNameLength + 1u );
        BestCarID = in.readUInteger();
        GameType = in.readUInteger();
        ChallengeID = in.readUInteger();
        bFileByID = in.readByte() == 1u;
        Popularity = in.readUInteger();
        CreatorXUID = in.readULongLong();
        BestDriverXUID = in.readULongLong();
        Hardcore = in.readByte();
        return in.getStatus() == 0;
    }

    void ListReply::write( edStore &out ) const {
        out.writeByte( Status );
        out.writeInteger( int32_t( Total ) );
        for ( const ListRecord &record : Records ) {
            record.write( out );
        }
    }

    bool ListReply::parse( edStore &in ) {
        Status = in.readByte();
        Total = in.readUInteger();
        Records.clear();
        while ( in.isWithinBounds() && Records.size() < kMaxListRecords ) {
            ListRecord record;
            if ( !record.parse( in ) ) {
                return false;
            }
            Records.push_back( record );
        }
        return in.getStatus() == 0;
    }

    void CheckRecord::write( edStore &out ) const {
        out.writeByte( Kind );
        out.writeInteger( int32_t( Field1 ) );
        out.writeInteger( int32_t( Field2 ) );
        out.writeInteger( int32_t( Field3 ) );
        out.writeInteger( int32_t( Field4 ) );
        out.writeInteger( int32_t( Field5 ) );
        WriteString( out, Text, kMaxCheckTextLength );
        out.writeInteger( int32_t( Field7 ) );
    }

    bool CheckRecord::parse( edStore &in ) {
        // FUN_008854a0
        Kind = in.readByte();
        Field1 = in.readUInteger();
        Field2 = in.readUInteger();
        Field3 = in.readUInteger();
        Field4 = in.readUInteger();
        Field5 = in.readUInteger();
        Text = ReadString( in, kMaxCheckTextLength + 1u );
        Field7 = in.readUInteger();
        return in.getStatus() == 0;
    }

    void DriverInfosReply::write( edStore &out ) const {
        out.writeByte( Status );
        if ( Status == 0u ) {
            return;
        }
        out.writeInteger( int32_t( Infos.DriverID ) );
        out.writeString( Infos.pName );
        out.writeInteger( int32_t( Infos.Field24 ) );
        out.writeULongLong( Infos.TeamSpotHash );
    }

    bool DriverInfosReply::parse( edStore &in ) {
        // FUN_008854a0
        Status = in.readByte();
        if ( Status == 0u ) {
            return in.getStatus() == 0;
        }
        Infos.DriverID = in.readUInteger();
        in.readStringNoAlloc( Infos.pName, DriverInfos::kNameSize );
        Infos.pName[DriverInfos::kNameSize - 1u] = '\0';
        Infos.Field24 = in.readUInteger();
        Infos.TeamSpotHash = in.readULongLong();
        return in.getStatus() == 0;
    }
} // namespace edNetCustomChallenge
