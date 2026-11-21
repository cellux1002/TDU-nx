#include "shared.h"
#include "ed_net_replay_stream.h"

#include "core/ed_store.h"
#include "core/hash/crc32.h"
#include "online/net/ed_net_rpc.h"

namespace edNetReplayStream {
    static std::string ReadString( edStore &in, const uint32_t maxLength ) {
        std::vector<char> buffer( maxLength + 1u, '\0' );
        in.readStringNoAlloc( buffer.data(), maxLength );
        return std::string( buffer.data() );
    }

    void WriteNetClient( edStore &out, const edNetAddress &address ) {
        // FUN_00624b40
        edStore client;
        client.updateCRC( edNetRPC::EdNetClientV3() );
        client.writeInteger( int32_t( address.IP ) );
        client.writeUShort( address.Port );
        client.writeUShort( 0u );
        out.writeObject( client );
    }

    bool ParseNetClient( edStore &in, edNetAddress &outAddress ) {
        // FUN_00624bb0
        uint8_t buffer[0x100] = {};
        edStore client;
        client.bindExternalBuffer( buffer, sizeof( buffer ) );
        client.clear();
        if ( !in.popObjectNoAlloc( client ) ||
             client.compareStreamCRC( edNetRPC::EdNetClientV3() ) != 0 ) {
            return false;
        }
        outAddress.IP = client.readULong();
        outAddress.Port = client.readUShort();
        client.readShort();
        if ( client.isWithinBounds() ) {
            uint8_t extra[kMaxNetClientExtraSize] = {};
            client.readBufferNoAlloc( extra, sizeof( extra ) );
        }
        return client.getStatus() == 0;
    }

    std::string FormatNetClient( const edNetAddress &address ) {
        // FUN_00624a10
        char text[32] = {};
        snprintf( text, sizeof( text ), "%u.%u.%u.%u:%u", address.IP >> 24,
                  ( address.IP >> 16 ) & 0xffu, ( address.IP >> 8 ) & 0xffu,
                  address.IP & 0xffu, uint32_t( address.Port ) );
        return text;
    }

    void Resource::write( edStore &out ) const {
        edStore resource;
        resource.updateCRC( edNetRPC::Resource() );
        resource.writeString( Name.substr( 0, kMaxNameLength - 1 ).c_str() );
        WriteNetClient( resource, Owner );
        resource.writeUShort( Type );
        resource.writeInteger( int32_t( Revision ) );
        resource.writeString(
            DisplayName.substr( 0, kMaxNameLength - 1 ).c_str() );
        out.writeObject( resource );
    }

    bool Resource::parse( edStore &in ) {
        // FUN_00417d60
        uint8_t buffer[0x400] = {};
        edStore resource;
        resource.bindExternalBuffer( buffer, sizeof( buffer ) );
        resource.clear();
        if ( !in.popObjectNoAlloc( resource ) ||
             resource.compareStreamCRC( edNetRPC::Resource() ) != 0 ) {
            return false;
        }
        Name = ReadString( resource, kMaxNameLength );
        if ( !ParseNetClient( resource, Owner ) ) {
            return false;
        }
        Type = resource.readUShort();
        Revision = resource.readUInteger();
        DisplayName = ReadString( resource, kMaxNameLength );
        return resource.getStatus() == 0;
    }

    uint32_t Resource::getStreamID() const {
        // FUN_00417260
        char key[0xc0] = {};
        snprintf( key, sizeof( key ), "%s/%04X/%u/%s", Name.c_str(),
                  uint32_t( Type ), Revision,
                  FormatNetClient( Owner ).c_str() );
        return TestDriveCRC32Unfolded( key );
    }

    void WriteCreate( edStore &out,
                      const uint32_t userID,
                      const char *pUserName,
                      const char *pStreamName,
                      edStore *pPlayerData ) {
        // FUN_00872600
        out.updateCRC( edNetRPC::RCreateReplayStream() );
        out.writeInteger( int32_t( userID ) );
        out.writeString( pUserName );
        out.writeString( pStreamName );
        if ( pPlayerData != nullptr ) {
            out.writeObject( *pPlayerData );
        }
    }

    void WriteOpen( edStore &out,
                    const uint32_t userID,
                    const char *pUserName,
                    const uint32_t streamID,
                    edStore &playerData ) {
        // FUN_008724d0
        out.updateCRC( edNetRPC::ROpenReplayStream() );
        out.writeInteger( int32_t( userID ) );
        out.writeString( pUserName );
        out.writeInteger( int32_t( streamID ) );
        out.writeObject( playerData );
    }

    void WriteReliableAppend( edStore &out,
                              const uint32_t streamID,
                              edStore &message ) {
        // FUN_00872180
        out.updateCRC( edNetRPC::RReliableAppendReplayStream() );
        out.writeInteger( int32_t( streamID ) );
        out.writeObject( message );
    }

    void WriteUnreliableAppend( edStore &out,
                                const uint32_t streamID,
                                edStore &message ) {
        // FUN_00877b00
        out.updateCRC( edNetRPC::EUnreliableAppendReplayStream() );
        out.writeInteger( int32_t( streamID ) );
        out.writeObject( message );
    }

    void WriteClose( edStore &out, const uint32_t streamID ) {
        // FUN_00872290
        out.updateCRC( edNetRPC::RCloseReplayStream() );
        out.writeInteger( int32_t( streamID ) );
    }

    void WriteOpenViewer( edStore &out,
                          const uint32_t userID,
                          const char *pUserName,
                          const uint32_t streamID ) {
        // FUN_008723a0
        out.updateCRC( edNetRPC::ROpenViewerStream() );
        out.writeInteger( int32_t( userID ) );
        out.writeString( pUserName );
        out.writeInteger( int32_t( streamID ) );
    }

    void WriteGetNextResource( edStore &out,
                               const uint32_t currentResourceID,
                               const char *pPrefix,
                               const uint16_t resourceType ) {
        // FUN_875b90
        out.updateCRC( edNetRPC::RGetNextResource() );
        out.writeInteger( int32_t( currentResourceID ) );
        out.writeString( pPrefix );
        out.writeUShort( resourceType );
    }
} // namespace edNetReplayStream
