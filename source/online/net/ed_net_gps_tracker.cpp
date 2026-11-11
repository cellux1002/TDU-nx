#include "shared.h"
#include "ed_net_gps_tracker.h"

#include "core/ed_store.h"
#include "ed_net_rpc.h"

namespace edNetGPSTracker {
    void UpdateUserEvent::write( edStore &out ) const {
        // FUN_008759a0
        out.updateCRC( edNetRPC::EUpdateUser() );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( TeamID ) );
        out.writeString( Gamertag );
        out.writeByte( NatType );
        out.writeULongLong( XUID );
        out.writeUShort( ClientType );
        out.writeFloat( X );
        out.writeFloat( Z );
        out.writeInteger( int32_t( Level ) );
        out.writeInteger( int32_t( CarType ) );
        out.writeInteger( int32_t( GameID ) );
        out.writeULongLong( CarCategory );
        out.writeInteger( int32_t( Locale ) );
    }

    bool UpdateUserEvent::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::EUpdateUser() ) {
            return false;
        }
        UserID = in.readUInteger();
        TeamID = in.readUInteger();
        in.readStringNoAlloc( Gamertag, kGamertagLength );
        NatType = in.readByte();
        XUID = in.readULongLong();
        ClientType = in.readUShort();
        X = in.readFloat();
        Z = in.readFloat();
        Level = in.readUInteger();
        CarType = in.readUInteger();
        GameID = in.readUInteger();
        CarCategory = in.readULongLong();
        Locale = in.isWithinBounds() ? in.readUInteger() : 0u;
        return in.getStatus() == 0;
    }

    void TrackUsersRequest::write( edStore &out ) const {
        // FUN_0086f070
        out.updateCRC( edNetRPC::RTrackUsers() );
        out.writeUShort( ClientType );
        out.writeInteger( int32_t( UserID ) );
        out.writeInteger( int32_t( TeamID ) );
        out.writeInteger( int32_t( GameID ) );
        out.writeInteger( int32_t( NumUsers ) );
        out.writeFloat( X );
        out.writeFloat( Y );
        out.writeFloat( Z );
        out.writeULongLong( FilterSubcat );
        for ( const uint32_t friendID : FriendIDs ) {
            out.writeInteger( int32_t( friendID ) );
        }
    }

    bool TrackUsersRequest::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::RTrackUsers() ) {
            return false;
        }
        ClientType = in.readUShort();
        UserID = in.readUInteger();
        TeamID = in.readUInteger();
        GameID = in.readUInteger();
        NumUsers = in.readUInteger();
        X = in.readFloat();
        Y = in.readFloat();
        Z = in.readFloat();
        FilterSubcat = in.readULongLong();
        FriendIDs.clear();
        while ( in.isWithinBounds() && FriendIDs.size() < kMaxFriendIDs ) {
            FriendIDs.push_back( in.readUInteger() );
        }
        return in.getStatus() == 0;
    }

    void TrackUser::clear() {
        // FUN_00431f40
        memset( Name, 0, sizeof( Name ) );
        X = Y = Z = W = 0.0f;
        NatType = 0u;
        CarID = 0u;
        Level = 0u;
        UserID = 0;
        XUID = 0ull;
        bFriend = 0u;
        bSameClub = 0u;
        bUnreachable = 0u;
    }

    void TrackUsersReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::ATrackUsers() );
        const size_t numUsers =
            std::min<size_t>( Users.size(), kMaxTrackUsers );
        out.writeByte( uint8_t( numUsers ) );
        for ( size_t i = 0; i < numUsers; i++ ) {
            const TrackUser &user = Users[i];
            char name[kTrackUserNameLength] = {};
            strncpy( name, user.Name, kTrackUserNameLength - 1 );
            out.writeFloat( user.X );
            out.writeFloat( user.Y );
            out.writeFloat( user.Z );
            out.writeString( name );
            out.writeInteger( int32_t( user.GameID ) );
            out.writeByte( user.NatType );
            out.writeUShort( uint16_t( user.CarID ) );
            out.writeByte( uint8_t( user.Level ) );
            out.writeInteger( user.UserID );
            out.writeULongLong( user.XUID );
            out.writeByte( user.bFriend );
            out.writeByte( user.bSameClub );
        }
    }

    bool TrackUsersReply::parse( edStore &in ) {
        // FUN_00859d30
        if ( in.getStreamCRC() != edNetRPC::ATrackUsers() ) {
            return false;
        }
        Users.clear();
        const uint32_t numUsers = in.readByte();
        if ( !in.isWithinBounds() ) {
            return in.getStatus() == 0;
        }

        for ( uint32_t i = 0; i < numUsers && i < kMaxTrackUsers; i++ ) {
            TrackUser user;
            user.X = in.readFloat();
            user.Y = in.readFloat();
            user.Z = in.readFloat();
            in.readStringNoAlloc( user.Name, kTrackUserNameLength - 1 );
            user.GameID = in.readUInteger();
            user.NatType = in.readByte();
            user.CarID = in.readUShort();
            user.Level = in.readByte();
            user.UserID = in.readInteger();
            user.XUID = in.readULongLong();
            user.bFriend = in.readByte();
            user.bSameClub = in.readByte();
            Users.push_back( user );
        }

        return in.getStatus() == 0;
    }

    void DensityMapRequest::write( edStore &out ) const {
        // FUN_0086f240
        out.updateCRC( edNetRPC::RGetDensityMapByLevelEx2Plus() );
        out.writeUShort( ClientType );
        out.writeByte( Level );
        out.writeInteger( int32_t( FilterSubcat ) );
    }

    bool DensityMapRequest::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::RGetDensityMapByLevelEx2Plus() ) {
            return false;
        }
        ClientType = in.readUShort();
        Level = in.readByte();
        FilterSubcat = in.readUInteger();
        return in.getStatus() == 0;
    }

    void DensityMapReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::AGetDensityMapByLevelEx2Plus() );
        out.writeBuffer( Map, kDensityMapSize );
        out.writeInteger( Unknown );
        out.writeInteger( int32_t( NumPlayers ) );
    }

    bool DensityMapReply::parse( edStore &in ) {
        // FUN_00859d30
        if ( in.getStreamCRC() != edNetRPC::AGetDensityMapByLevelEx2Plus() ) {
            return false;
        }
        in.readBufferNoAlloc( Map, kDensityMapSize );
        Unknown = in.readInteger();
        NumPlayers = in.readUInteger();
        return in.getStatus() == 0;
    }
} // namespace edNetGPSTracker
