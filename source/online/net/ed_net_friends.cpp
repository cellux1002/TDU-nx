#include "shared.h"
#include "ed_net_friends.h"

#include "core/ed_store.h"
#include "ed_net_rpc.h"
#include "opentdu_rpc.h"

namespace edNetFriends {
    static constexpr const char *kFriendObjectName = "STDU_Friend 08/12/2005";
    static constexpr uint32_t kMaxNickLength = 64;

    void FriendIDsRequest::write( edStore &out ) const {
        // FUN_00873840
        out.updateCRC( edNetRPC::RFriendsGetIDs() );
        out.writeInteger( int32_t( XUIDs.size() ) );
        for ( const uint64_t xuid : XUIDs ) {
            out.writeULongLong( xuid );
        }
    }

    bool FriendIDsRequest::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::RFriendsGetIDs() ) {
            return false;
        }
        const uint32_t count = in.readUInteger();
        XUIDs.clear();
        for ( uint32_t i = 0; i < count && i < kMaxFriends; i++ ) {
            XUIDs.push_back( in.readULongLong() );
        }
        return in.getStatus() == 0;
    }

    void FriendIDsReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::AFriendsGetIDs() );
        out.writeInteger( int32_t( Entries.size() ) );

        // The list CRC is never checked (FUN_00873670)
        edStore list;
        list.updateCRC( 0u );
        for ( const Entry &entry : Entries ) {
            edStore object;
            object.updateCRC( edNetRPC::MessageID( kFriendObjectName ) );
            object.writeInteger( int32_t( entry.UserID ) );
            object.writeULongLong( entry.XUID );
            list.writeObject( object );
        }
        out.writeObject( list );
    }

    bool FriendIDsReply::parse( edStore &in ) {
        if ( in.getStreamCRC() != edNetRPC::AFriendsGetIDs() ) {
            return false;
        }
        Entries.clear();
        const uint32_t count = in.readUInteger();
        if ( !in.isWithinBounds() ) {
            return count == 0u;
        }

        uint8_t listBuffer[0x578];
        edStore list;
        list.bindExternalBuffer( listBuffer, sizeof( listBuffer ) );
        if ( !in.popObjectNoAlloc( list ) ) {
            return false;
        }
        while ( list.isWithinBounds() && Entries.size() < count ) {
            uint8_t objectBuffer[0x80];
            edStore object;
            object.bindExternalBuffer( objectBuffer, sizeof( objectBuffer ) );
            list.popObjectNoAlloc( object );
            if ( object.compareStreamCRC( kFriendObjectName ) == -1 ) {
                return false;
            }
            Entry entry;
            entry.UserID = object.readULong();
            entry.XUID = object.readULongLong();
            if ( object.getStatus() != 0 ) {
                return false;
            }
            Entries.push_back( entry );
        }
        return Entries.size() == count;
    }

    void ListReply::write( edStore &out ) const {
        out.updateCRC( edNetRPC::MessageID( OpenTDURPC::kFriendsListReply ) );
        out.writeInteger( int32_t( Friends.size() ) );
        for ( const Friend &entry : Friends ) {
            out.writeInteger( int32_t( entry.ProfileID ) );
            out.writeString( entry.Nick.c_str() );
        }
    }

    bool ListReply::parse( edStore &in ) {
        if ( in.getStreamCRC() !=
             edNetRPC::MessageID( OpenTDURPC::kFriendsListReply ) ) {
            return false;
        }
        const uint32_t count = in.readUInteger();
        Friends.clear();
        for ( uint32_t i = 0; i < count && i < kMaxFriends; i++ ) {
            Friend entry;
            entry.ProfileID = in.readUInteger();
            char nick[kMaxNickLength] = {};
            in.readStringNoAlloc( nick, sizeof( nick ) - 1 );
            entry.Nick = nick;
            Friends.push_back( entry );
        }
        return in.getStatus() == 0;
    }
} // namespace edNetFriends
