#include "shared.h"
#include "resource_orb_requests.h"

#include "service/action_service.h"
#include "service/proxy_service.h"
#include "tdu_server.h"

#include "core/ed_store.h"
#include "online/net/ed_net_config.h"
#include "online/net/ed_net_rpc.h"

#include "online/net/ed_net_custom_challenge.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace {
    static constexpr uint8_t kNetConfigFacility = 2;
    static constexpr uint32_t kNetConfigUserID = 0x494707d4;
    static constexpr const char *kNetConfigFileName = "netconfig.xml";

    static constexpr uint32_t kChunkSize = 1200;
    static constexpr uint32_t kMaxRetry = 5;
    static constexpr uint32_t kTimeoutMs = 1000;

    // Largest upload accepted (photos are the biggest retail uploads [?])
    static constexpr uint32_t kMaxUploadSize = 256u * 1024u;

    enum eORBError : uint8_t { OE_None = 0, OE_NotFound = 1 };

    struct OpenFile {
        uint32_t SessionID = 0u;
        std::string Content;
        bool bUpload = false;
        uint8_t Facility = 0u;
        uint32_t UserID = 0u;
        std::string FileName;
        uint32_t TotalSize = 0u;
    };

    std::map<uint32_t, OpenFile> gOpenFiles;
    uint32_t gNextFileID = 1u;

    bool IsSafeFileName( const std::string &name ) {
        if ( name.empty() || name.size() > 0x40 ) {
            return false;
        }
        for ( const char c : name ) {
            if ( !std::isalnum( static_cast<unsigned char>( c ) ) && c != '_' &&
                 c != '-' && c != '.' ) {
                return false;
            }
        }
        return name != "." && name != "..";
    }

    std::filesystem::path GetStoredPath( const Server &server,
                                         const uint8_t facility,
                                         const uint32_t userID,
                                         const std::string &fileName ) {
        return std::filesystem::path( server.getConfig().FileStorePath ) /
               std::to_string( facility ) / std::to_string( userID ) / fileName;
    }

    // Uploads with a known format are checked before they are stored
    bool IsValidUpload( const OpenFile &file ) {
        if ( file.FileName == edNetCustomChallenge::kFileName ) {
            return edNetCustomChallenge::IsValidIGEFile(
                reinterpret_cast<const uint8_t *>( file.Content.data() ),
                file.Content.size() );
        }
        return true;
    }

    bool WriteStoredFile( const Server &server, const OpenFile &file ) {
        const std::filesystem::path path =
            GetStoredPath( server, file.Facility, file.UserID, file.FileName );
        std::error_code error;
        std::filesystem::create_directories( path.parent_path(), error );
        const std::filesystem::path temporary = path.string() + ".part";
        {
            std::ofstream out( temporary, std::ios::binary | std::ios::trunc );
            if ( !out.is_open() ) {
                return false;
            }
            out.write( file.Content.data(),
                       std::streamsize( file.Content.size() ) );
            if ( !out.good() ) {
                return false;
            }
        }
        std::filesystem::rename( temporary, path, error );
        return !error;
    }

    void WriteOpenReply( RPCCall &call,
                         const eORBError error,
                         const uint32_t fileID,
                         const uint32_t totalSize ) {
        call.Reply.updateCRC( edNetRPC::AOpenFile() );
        call.Reply.writeByte( error );
        call.Reply.writeInteger( int32_t( fileID ) );
        call.Reply.writeInteger( int32_t( totalSize ) );
        call.Reply.writeInteger( int32_t( error == OE_None ? kMaxRetry : 0 ) );
        call.Reply.writeInteger( int32_t( error == OE_None ? kTimeoutMs : 0 ) );
    }

    bool OnOpenFile( Server &server, RPCCall &call ) {
        const uint8_t facility = call.Request.readByte();
        const uint32_t userID = call.Request.readUInteger();
        char fileName[0x200] = {};
        call.Request.readStringNoAlloc( fileName, sizeof( fileName ) - 1 );
        const uint8_t bUpload = call.Request.readByte();
        const uint32_t uploadSize = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        if ( bUpload != 0 ) {
            // Only the session's own files
            if ( userID != call.Session.AccountID ||
                 !IsSafeFileName( fileName ) || uploadSize == 0u ||
                 uploadSize > kMaxUploadSize ) {
                OTDU_LOG_WARN( "r_open_file: upload '%s' (facility %u, user "
                               "%u, %u bytes) refused\n",
                               fileName, facility, userID, uploadSize );
                WriteOpenReply( call, OE_NotFound, 0u, 0u );
                return true;
            }
            const uint32_t fileID = gNextFileID++;
            OpenFile &file = gOpenFiles[fileID];
            file.SessionID = call.Session.SessionID;
            file.bUpload = true;
            file.Facility = facility;
            file.UserID = userID;
            file.FileName = fileName;
            file.TotalSize = uploadSize;
            file.Content.reserve( uploadSize );
            OTDU_LOG_INFO( "r_open_file: receiving '%s' (%u bytes) from user "
                           "%u\n",
                           fileName, uploadSize, userID );
            WriteOpenReply( call, OE_None, fileID, uploadSize );
            return true;
        }

        const bool bNetConfig = facility == kNetConfigFacility &&
                                userID == kNetConfigUserID &&
                                strcmp( fileName, kNetConfigFileName ) == 0;
        std::vector<uint8_t> stored;
        if ( !bNetConfig && ( !IsSafeFileName( fileName ) ||
                              !ReadStoredFile( server, facility, userID,
                                               fileName, stored ) ) ) {
            OTDU_LOG_WARN( "r_open_file: '%s' (facility %u, user %08X, "
                           "upload %u) not available\n",
                           fileName, facility, userID, bUpload );
            WriteOpenReply( call, OE_NotFound, 0u, 0u );
            return true;
        }

        const uint32_t fileID = gNextFileID++;
        OpenFile &file = gOpenFiles[fileID];
        file.SessionID = call.Session.SessionID;
        if ( bNetConfig ) {
            file.Content = LoadServerNetConfig( server ).toXml();
            // The client parses it as a C string.
            file.Content.push_back( '\0' );
        } else {
            file.Content.assign( stored.begin(), stored.end() );
        }

        OTDU_LOG_INFO( "r_open_file: serving '%s' (%u bytes) to session "
                       "%08X\n",
                       fileName, uint32_t( file.Content.size() ),
                       call.Session.SessionID );
        WriteOpenReply( call, OE_None, fileID,
                        uint32_t( file.Content.size() ) );

        return true;
    }

    bool OnGetFile( RPCCall &call ) {
        const uint32_t fileID = call.Request.readUInteger();
        const uint32_t offset = call.Request.readUInteger();
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        call.Reply.updateCRC( edNetRPC::AGetFile() );

        auto it = gOpenFiles.find( fileID );
        if ( it == gOpenFiles.end() || it->second.bUpload ||
             it->second.SessionID != call.Session.SessionID ||
             offset > it->second.Content.size() ) {
            call.Reply.writeByte( OE_NotFound );
            call.Reply.writeInteger( int32_t( fileID ) );
            call.Reply.writeInteger( int32_t( offset ) );
            call.Reply.writeUShort( 0 );
            call.Reply.writeBuffer( nullptr, 0 );
            return true;
        }

        const std::string &content = it->second.Content;
        const uint32_t chunkSize =
            Min( uint32_t( content.size() ) - offset, kChunkSize );
        call.Reply.writeByte( OE_None );
        call.Reply.writeInteger( int32_t( fileID ) );
        call.Reply.writeInteger( int32_t( offset ) );
        call.Reply.writeUShort( 0 ); // next wait (ms)
        call.Reply.writeBuffer( content.data() + offset, chunkSize );

        if ( offset + chunkSize >= content.size() ) {
            gOpenFiles.erase( it );
        }
        return true;
    }

    void WritePutReply( RPCCall &call,
                        const eORBError error,
                        const uint32_t fileID,
                        const uint32_t offset ) {
        call.Reply.updateCRC( edNetRPC::APutFile() );
        call.Reply.writeByte( error );
        call.Reply.writeInteger( int32_t( fileID ) );
        call.Reply.writeInteger( int32_t( offset ) );
    }

    bool OnPutFile( Server &server, RPCCall &call ) {
        // Client: edNetResourceORB 0x62d8fe checks errcode 0 and the echoed
        // offset, then advances by its chunk size
        const uint32_t fileID = call.Request.readUInteger();
        const uint32_t offset = call.Request.readUInteger();
        std::vector<uint8_t> chunk( kMaxUploadSize );
        const uint32_t size = call.Request.readBufferNoAlloc(
            chunk.data(), uint32_t( chunk.size() ) );
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }

        auto it = gOpenFiles.find( fileID );
        if ( it == gOpenFiles.end() || !it->second.bUpload ||
             it->second.SessionID != call.Session.SessionID ) {
            WritePutReply( call, OE_NotFound, fileID, offset );
            return true;
        }
        OpenFile &file = it->second;
        // A retried chunk is acknowledged again without being appended
        if ( offset + size == file.Content.size() ) {
            WritePutReply( call, OE_None, fileID, offset );
            return true;
        }
        if ( offset != file.Content.size() || offset + size > file.TotalSize ) {
            WritePutReply( call, OE_NotFound, fileID, offset );
            return true;
        }
        file.Content.append( reinterpret_cast<const char *>( chunk.data() ),
                             size );
        if ( file.Content.size() < file.TotalSize ) {
            WritePutReply( call, OE_None, fileID, offset );
            return true;
        }

        const bool bStored =
            IsValidUpload( file ) && WriteStoredFile( server, file );
        OTDU_LOG_INFO( "r_putfile: '%s' of user %u (%u bytes) %s\n",
                       file.FileName.c_str(), file.UserID, file.TotalSize,
                       bStored ? "stored" : "REJECTED" );
        WritePutReply( call, bStored ? OE_None : OE_NotFound, fileID, offset );
        gOpenFiles.erase( it );
        return true;
    }

    bool OnFileExists( Server &server, RPCCall &call ) {
        const uint8_t facility = call.Request.readByte();
        const uint32_t userID = call.Request.readUInteger();
        char fileName[0x200] = {};
        call.Request.readStringNoAlloc( fileName, sizeof( fileName ) - 1 );
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        std::error_code error;
        const bool bExists =
            IsSafeFileName( fileName ) &&
            std::filesystem::is_regular_file(
                GetStoredPath( server, facility, userID, fileName ), error );
        call.Reply.updateCRC( edNetRPC::AFileExists() );
        call.Reply.writeByte( bExists ? OE_None : OE_NotFound );
        return true;
    }

    bool OnRenameFile( Server &server, RPCCall &call ) {
        const uint8_t facility = call.Request.readByte();
        const uint32_t userID = call.Request.readUInteger();
        char currentName[0x200] = {};
        char newName[0x200] = {};
        call.Request.readStringNoAlloc( currentName,
                                        sizeof( currentName ) - 1 );
        call.Request.readStringNoAlloc( newName, sizeof( newName ) - 1 );
        if ( call.Request.getStatus() != 0 ) {
            return false;
        }
        std::error_code error;
        bool bRenamed = userID == call.Session.AccountID &&
                        IsSafeFileName( currentName ) &&
                        IsSafeFileName( newName );
        if ( bRenamed ) {
            std::filesystem::rename(
                GetStoredPath( server, facility, userID, currentName ),
                GetStoredPath( server, facility, userID, newName ), error );
            bRenamed = !error;
        }
        call.Reply.updateCRC( edNetRPC::ARenameFile() );
        call.Reply.writeByte( bRenamed ? OE_None : OE_NotFound );
        return true;
    }
} // namespace

edNetConfig LoadServerNetConfig( const Server &server ) {
    edNetConfig config;
    const std::string &path = server.getConfig().NetConfigPath;
    if ( !path.empty() ) {
        std::ifstream file( path, std::ios::binary );
        if ( file.is_open() ) {
            std::stringstream content;
            content << file.rdbuf();
            config.parse( content.str().c_str() );
        } else {
            OTDU_LOG_WARN( "Failed to read '%s', serving the default "
                           "netconfig.xml\n",
                           path.c_str() );
        }
    }
    // The server's -relay setting wins over the file.
    config.setValue( "P2P_RELAY_MODE", double( server.getConfig().RelayMode ) );

    static constexpr struct {
        const char *pName;
        double Value;
    } kRelayLagThresholds[] = {
        {"P2P_LAGGY_DT",       250.0},
        {"P2P_LAGGY_DT_MAX",   600.0},
        {"P2P_LAGGY_DT_GHOST", 400.0},
    };
    if ( server.getConfig().RelayMode != 0 ) {
        for ( const auto &threshold : kRelayLagThresholds ) {
            for ( const edNetConfig::Variable &variable :
                  config.getVariables() ) {
                if ( strcmp( variable.pName, threshold.pName ) == 0 &&
                     variable.Value == variable.DefaultValue ) {
                    config.setValue( threshold.pName, threshold.Value );
                }
            }
        }
    }
    return config;
}

bool ReadStoredFile( const Server &server,
                     const uint8_t facility,
                     const uint32_t userID,
                     const std::string &fileName,
                     std::vector<uint8_t> &outData ) {
    std::ifstream file( GetStoredPath( server, facility, userID, fileName ),
                        std::ios::binary );
    if ( !file.is_open() ) {
        return false;
    }
    outData.assign( std::istreambuf_iterator<char>( file ),
                    std::istreambuf_iterator<char>() );
    return true;
}

bool DeleteStoredFile( const Server &server,
                       const uint8_t facility,
                       const uint32_t userID,
                       const std::string &fileName ) {
    std::error_code error;
    return std::filesystem::remove(
        GetStoredPath( server, facility, userID, fileName ), error );
}

void RegisterResourceORBRequests( Server &server, ActionService &actions ) {
    actions.registerRPC(
        edNetRPC::ROpenFile(), "ednetresourceorb::r_open_file",
        [&server]( RPCCall &call ) { return OnOpenFile( server, call ); } );
    actions.registerRPC( edNetRPC::RGetFile(), "ednetresourceorb::r_getfile",
                         OnGetFile );
    actions.registerRPC(
        edNetRPC::RPutFile(), "ednetresourceorb::r_putfile",
        [&server]( RPCCall &call ) { return OnPutFile( server, call ); } );
    actions.registerRPC(
        edNetRPC::RFileExists(), "ednetresourceorb::r_fileexists",
        [&server]( RPCCall &call ) { return OnFileExists( server, call ); } );
    actions.registerRPC(
        edNetRPC::RRenameFile(), "ednetresourceorb::r_renamefile",
        [&server]( RPCCall &call ) { return OnRenameFile( server, call ); } );
}
