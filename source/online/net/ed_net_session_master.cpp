#include "shared.h"
#include "ed_net_session_master.h"

#include "core/ed_store.h"
#include "ed_net_rpc.h"

static void WriteNestedObject( edStore &out,
                               const std::vector<uint8_t> &data ) {
    std::vector<uint8_t> copy( data );
    edStore object;
    object.bindExternalBuffer( copy.data(), uint32_t( copy.size() ) );
    out.writeObject( object );
}

template <typename Object_t>
static void WriteObject( edStore &out, const Object_t &object ) {
    edStore store;
    object.write( store );
    out.writeObject( store );
}

template <typename Object_t>
static bool PopObject( edStore &in, Object_t &outObject ) {
    uint8_t buffer[edNetSocket::kMaxDatagramSize];
    edStore store;
    store.bindExternalBuffer( buffer, sizeof( buffer ) );
    return in.popObjectNoAlloc( store ) && outObject.parse( store );
}

void edNetSessionClientDesc::write( edStore &out ) const {
    // FUN_0062b880
    out.updateCRC( edNetRPC::SessionClientV3() );
    out.writeString( Nickname );
    out.writeByte( Unknown1 );
    for ( const uint32_t value : Unknown2 ) {
        out.writeInteger( int32_t( value ) );
    }
    out.writeInteger( int32_t( Address.IP ) );
    out.writeUShort( Address.Port );
    out.writeUShort( Unknown0 );
    if ( ExtendedInfoSize > 0u ) {
        out.writeBuffer( ExtendedInfo, kExtendedInfoCapacity );
    }
}

bool edNetSessionClientDesc::parse( edStore &in ) {
    // FUN_0062b7b0
    if ( in.getStreamCRC() != edNetRPC::SessionClientV3() ) {
        return false;
    }
    in.readStringNoAlloc( Nickname, kNicknameLength );
    Unknown1 = in.readByte();
    for ( uint32_t &value : Unknown2 ) {
        value = in.readUInteger();
    }
    Address.IP = in.readULong();
    Address.Port = in.readUShort();
    Unknown0 = in.readUShort();
    if ( in.isWithinBounds() ) {
        ExtendedInfoSize =
            in.readBufferNoAlloc( ExtendedInfo, kExtendedInfoCapacity );
    }
    return true;
}

void edNetGamespyKeys::write( edStore &out ) const {
    // FUN_008528e0
    out.updateCRC( edNetRPC::ExtendedInfoGamespy() );
    out.writeULongLong( GamespyInfos );
    out.writeInteger( int32_t( PublicAddress.IP ) );
    out.writeUShort( PublicAddress.Port );
    out.writeInteger( int32_t( PrivateAddress.IP ) );
    out.writeUShort( PrivateAddress.Port );
}

bool edNetGamespyKeys::parse( edStore &in ) {
    // FUN_00852890
    if ( in.getStreamCRC() != edNetRPC::ExtendedInfoGamespy() ) {
        return false;
    }
    GamespyInfos = in.readULongLong();
    PublicAddress.IP = in.readUInteger();
    PublicAddress.Port = in.readUShort();
    PrivateAddress.IP = in.readUInteger();
    PrivateAddress.Port = in.readUShort();
    return in.getStatus() == 0;
}

bool edNetSessionMasterBlackList::contains( const uint32_t gameID ) const {
    for ( uint32_t i = 0; i < NumEntries; i++ ) {
        if ( Entries[i].GameID == gameID ) {
            return true;
        }
    }
    return false;
}

void edNetSessionMasterBlackList::write( edStore &out ) const {
    // FUN_00628920
    out.updateCRC( edNetRPC::SessionMasterBlackList() );
    for ( uint32_t i = 0; i < NumEntries; i++ ) {
        out.writeInteger( int32_t( Entries[i].GameID ) );
        out.writeFloat( Entries[i].TimeoutRelative );
    }
}

bool edNetSessionMasterBlackList::parse( edStore &in ) {
    // FUN_00628990
    if ( in.getStreamCRC() != edNetRPC::SessionMasterBlackList() ) {
        return false;
    }
    NumEntries = 0u;
    while ( in.isWithinBounds() && NumEntries < kMaxEntries ) {
        Entry &entry = Entries[NumEntries++];
        entry.GameID = in.readUInteger();
        entry.TimeoutRelative = in.readFloat();
    }
    return in.getStatus() == 0;
}

bool edNetSessionFreeRide::setKeys( const edNetGamespyKeys &keys ) {
    memset( Keys, 0, sizeof( Keys ) );
    edStore store;
    keys.write( store );
    if ( store.getStatus() != 0 || store.getWrittenSize() > kKeysSize ) {
        return false;
    }
    memcpy( Keys, store.getBuffer(), store.getWrittenSize() );
    return true;
}

bool edNetSessionFreeRide::getKeys( edNetGamespyKeys &outKeys ) const {
    uint8_t copy[kKeysSize];
    memcpy( copy, Keys, sizeof( copy ) );
    edStore store;
    store.bindExternalBuffer( copy, sizeof( copy ) );
    return outKeys.parse( store );
}

bool edNetSessionFreeRide::overlaps( const float otherBBox[4] ) const {
    return BBox[0] <= otherBBox[2] && otherBBox[0] <= BBox[2] &&
           BBox[1] <= otherBBox[3] && otherBBox[1] <= BBox[3];
}

void edNetSessionFreeRide::write( edStore &out ) const {
    // FUN_00626ec0
    out.updateCRC( edNetRPC::SessionFreeRide() );
    out.writeULongLong( ID );
    out.writeInteger( int32_t( GameID ) );
    out.writeInteger( int32_t( HostAddress.IP ) );
    out.writeInteger( int32_t( HostAddress.Port ) );
    out.writeString( Protocol );
    out.writeString( Version );
    out.writeByte( NumPlayers );
    out.writeByte( MaxPlayers );
    out.writeByte( Level );
    for ( const float value : BBox ) {
        out.writeFloat( value );
    }
    out.writeBuffer( Keys, kKeysSize );
    if ( !Extra.empty() ) {
        WriteNestedObject( out, Extra );
    }
}

bool edNetSessionFreeRide::parse( edStore &in ) {
    // FUN_00626fd0
    if ( in.getStreamCRC() != edNetRPC::SessionFreeRide() ) {
        return false;
    }
    ID = in.readULongLong();
    GameID = in.readUInteger();
    HostAddress.IP = in.readUInteger();
    HostAddress.Port = uint16_t( in.readUInteger() );
    if ( in.readStringNoAlloc( Protocol, kStringLength ) == 0u ||
         in.readStringNoAlloc( Version, kStringLength ) == 0u ) {
        return false;
    }
    NumPlayers = in.readByte();
    MaxPlayers = in.readByte();
    Level = in.readByte();
    for ( float &value : BBox ) {
        value = in.readFloat();
    }
    memset( Keys, 0, sizeof( Keys ) );
    in.readBufferNoAlloc( Keys, kKeysSize );

    Extra.clear();
    if ( in.isWithinBounds() ) {
        uint8_t buffer[kMaxExtraSize];
        edStore extra;
        extra.bindExternalBuffer( buffer, sizeof( buffer ) );
        if ( in.popObjectNoAlloc( extra ) ) {
            Extra.assign( buffer, buffer + extra.getWrittenSize() );
        }
    }
    return in.getStatus() == 0;
}

void edNetCreateOrJoinExtraInfos::write( edStore &out ) const {
    // FUN_00861760
    out.updateCRC( edNetRPC::CreateOrJoinExtraInfosEx() );
    out.writeInteger( int32_t( LocalUserID ) );
    out.writeByte( NatType );
    out.writeUShort( ClientType );
    out.writeByte( Language );
    out.writeInteger( int32_t( DBCarID ) );
    out.writeByte( Level );
    out.writeByte( Reputation );
    for ( const uint32_t userID : GroupUserIDs ) {
        out.writeInteger( int32_t( userID ) );
    }
    out.writeInteger( int32_t( TeamID ) );
    out.writeInteger( int32_t( FilterSubcat ) );
    for ( const uint32_t friendID : FriendIDs ) {
        out.writeInteger( int32_t( friendID ) );
    }
}

bool edNetCreateOrJoinExtraInfos::parse( edStore &in ) {
    if ( in.getStreamCRC() != edNetRPC::CreateOrJoinExtraInfosEx() ) {
        return false;
    }
    LocalUserID = in.readUInteger();
    NatType = in.readByte();
    ClientType = in.readUShort();
    Language = in.readByte();
    DBCarID = in.readUInteger();
    Level = in.readByte();
    Reputation = in.readByte();
    for ( uint32_t &userID : GroupUserIDs ) {
        userID = in.readUInteger();
    }
    TeamID = in.readUInteger();
    FilterSubcat = in.readUInteger();
    for ( uint32_t &friendID : FriendIDs ) {
        friendID = in.isWithinBounds() ? in.readUInteger() : 0u;
    }
    return in.getStatus() == 0;
}

void edNetGameSessionExtraInfos::write( edStore &out ) const {
    out.updateCRC( edNetRPC::GameSessionExtraInfos() );
    for ( const Member &member : Members ) {
        out.writeByte( member.NatType );
        out.writeInteger( int32_t( member.UserID ) );
        out.writeUShort( member.ClientType );
        out.writeByte( member.Language );
        out.writeInteger( int32_t( member.DBCarID ) );
        out.writeByte( member.Level );
    }
}

bool edNetGameSessionExtraInfos::parse( edStore &in ) {
    if ( in.getStreamCRC() != edNetRPC::GameSessionExtraInfos() ) {
        return false;
    }
    Members.clear();
    while ( in.isWithinBounds() ) {
        Member member;
        member.NatType = in.readByte();
        member.UserID = in.readUInteger();
        member.ClientType = in.readUShort();
        member.Language = in.readByte();
        member.DBCarID = in.readUInteger();
        member.Level = in.readByte();
        if ( in.getStatus() != 0 ) {
            return false;
        }
        Members.push_back( member );
    }
    return true;
}

namespace edNetSessionMaster {
    void CreateOrJoinFreeRideRequest::write( edStore &out ) const {
        // FUN_006296b0
        out.updateCRC( edNetRPC::RCreateOrJoinFreeRideEx() );
        WriteObject( out, Client );
        WriteObject( out, BlackList );
        WriteObject( out, Session );
        if ( bHasExtraInfos ) {
            WriteObject( out, ExtraInfos );
        }
    }

    bool CreateOrJoinFreeRideRequest::parse( edStore &in ) {
        // Retail server side: 0x0062ab9f
        if ( !PopObject( in, Client ) || !PopObject( in, BlackList ) ||
             !PopObject( in, Session ) ) {
            return false;
        }
        bHasExtraInfos = in.isWithinBounds() && PopObject( in, ExtraInfos );
        return true;
    }

    void CreateOrJoinFreeRideReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::ACreateOrJoinFreeRide() );
        out.writeByte( ErrorCode );
        if ( bHasSession ) {
            WriteObject( out, Session );
        }
    }

    bool CreateOrJoinFreeRideReply::parse( edStore &in ) {
        ErrorCode = in.readByte();
        bHasSession = in.isWithinBounds() && PopObject( in, Session );
        return in.getStatus() == 0;
    }

    void UpdateFreeRideRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RUpdateFreeRide() );
        WriteObject( out, Session );
    }

    bool UpdateFreeRideRequest::parse( edStore &in ) {
        return PopObject( in, Session );
    }

    void NotifyEvent::write( edStore &out ) const {
        out.updateCRC( edNetRPC::ENotify() );
        out.writeInteger( int32_t( GameID ) );
        out.writeByte( Code );
        out.writeInteger( int32_t( Address.IP ) );
        out.writeUShort( Address.Port );
    }

    bool NotifyEvent::parse( edStore &in ) {
        GameID = in.readUInteger();
        Code = in.readByte();
        Address.IP = in.readUInteger();
        Address.Port = in.readUShort();
        return in.getStatus() == 0;
    }

    void GetSessionInfosRequest::write( edStore &out ) const {
        out.updateCRC( edNetRPC::RGetSessionInfos() );
        out.writeInteger( int32_t( GameID ) );
    }

    bool GetSessionInfosRequest::parse( edStore &in ) {
        GameID = in.readUInteger();
        return in.getStatus() == 0;
    }

    void GetSessionInfosReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::AGetSessionInfos() );
        out.writeInteger( int32_t( GameID ) );
        if ( bHasSession ) {
            WriteObject( out, Session );
        }
    }

    bool GetSessionInfosReply::parse( edStore &in ) {
        GameID = in.readUInteger();
        bHasSession = in.isWithinBounds() && PopObject( in, Session );
        return in.getStatus() == 0;
    }

    void SessionDensityReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::ASessionDensity() );
        out.writeInteger( NumSpots );
        out.writeInteger( MaxGames );
        if ( NumSpots > 0 && MaxGames > 0 ) {
            out.writeBuffer( Buffer.data(), uint32_t( Buffer.size() ) );
        }
    }

    bool SessionDensityReply::parse( edStore &in ) {
        NumSpots = in.readInteger();
        MaxGames = in.readInteger();
        Buffer.clear();
        if ( NumSpots > 0 && MaxGames > 0 ) {
            uint8_t buffer[kMaxBufferSize];
            const uint32_t size =
                in.readBufferNoAlloc( buffer, kMaxBufferSize );
            Buffer.assign( buffer, buffer + size );
        }
        return in.getStatus() == 0;
    }

    void UpdateSpotDensityEvent::write( edStore &out ) const {
        // FUN_00629480
        out.updateCRC( edNetRPC::EUpdateSpotDensityByID() );
        out.writeULongLong( SpotHashcode );
        out.writeByte( NumPlayers );
    }

    bool UpdateSpotDensityEvent::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::EUpdateSpotDensityByID() ) {
            return false;
        }
        SpotHashcode = in.readULongLong();
        NumPlayers = in.readByte();
        return in.getStatus() == 0;
    }

    void RequestNatForwardEvent::write( edStore &out ) const {
        out.updateCRC( edNetRPC::ERequestNatForward() );
        out.writeInteger( int32_t( GameID ) );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( Address.IP ) );
        out.writeInteger( int32_t( Address.Port ) );
    }

    bool RequestNatForwardEvent::parse( edStore &in ) {
        GameID = in.readUInteger();
        UserID = in.readUInteger();
        Address.IP = in.readUInteger();
        Address.Port = uint16_t( in.readUInteger() );
        return in.getStatus() == 0;
    }
} // namespace edNetSessionMaster
