#include "shared.h"

#include "core/assert.h"
#include "core/logger.h"

#include "filesystem/file_map.h"
#include "filesystem/host_path.h"

#include "big_endian.h"
#include "xbox_camera.h"
#include "stfs_package.h"
#include "xbox_import.h"
#include "xbox_bank.h"
#include "xbox_database.h"
#include "xbox_render_file.h"
#include "xbox_tea.h"
#include "xbox_texture.h"
#include "xbox_vmf.h"
#include "xbox_xmb.h"

#include "filesystem/bank_writer.h"

#include "zlib.h"

#include <cctype>
#include <map>
#include <unordered_map>

static constexpr uint32_t kMapEntrySize = 0x18u;
static constexpr uint32_t kMapHeaderSize = 5u;
static constexpr const char *kMapFileName = "CarPack.map";
static constexpr const char *kBigFileName = "CarPack.big";
static constexpr const char *kContentDescFileName = "contentdesc.xml";
static constexpr const char *kResourceRoot = "EURO/BNK";
static constexpr const char *kDatabaseFolder = "DataBase/";
static constexpr const char *kCameraDBPath = "DataBase/Cameras.bin";
static constexpr const char *kIKOffsetDBPath = "DataBase/IKOffsetDB.bin";
static constexpr const char *kStagingFolder = "staging";
static constexpr const char *kRawFolder = "xbox_raw";
static constexpr const char *kReportFileName = "report.txt";
static constexpr const char *kFrontEndFolder = "FrontEnd/";

struct ImportedFile {
    uint32_t CRC = 0u;
    uint32_t Version = 0u;
    std::string Path;
    bool bHasPCTwin = false;
    std::vector<uint8_t> Content;
    XboxBankInfo Bank;
    bool bBankConverted = false;
    bool bInstallable = true;
    std::string Status;
};

static bool ReadFile( const std::filesystem::path &path,
                      std::vector<uint8_t> &outContent ) {
    std::ifstream stream( path, std::ios::binary );
    if ( !stream.is_open() ) {
        return false;
    }
    outContent.assign( std::istreambuf_iterator<char>( stream ),
                       std::istreambuf_iterator<char>() );
    return true;
}

static bool WriteFile( const std::filesystem::path &path,
                       const void *pData,
                       const size_t size ) {
    std::error_code errorCode;
    std::filesystem::create_directories( path.parent_path(), errorCode );

    std::ofstream stream( path, std::ios::binary | std::ios::trunc );
    if ( !stream.is_open() ) {
        OTDU_LOG_ALWAYS( "Cannot write '%s'\n", path.string().c_str() );
        return false;
    }
    stream.write( (const char *)pData, (std::streamsize)size );
    return true;
}

static bool InflateZC( const uint8_t *pData,
                       const uint32_t size,
                       std::vector<uint8_t> &outContent,
                       std::string &outError ) {
    // edFileDirectAccess::loadzCompressFileInMem: ".ZC\0", big endian total
    // size, then {u16 big endian length, zlib stream} chunks.
    if ( size < 8u || memcmp( pData, ".ZC", 4 ) != 0 ) {
        outError = "missing .ZC header";
        return false;
    }

    const uint32_t totalSize = ReadBE32( pData + 4 );
    outContent.clear();
    outContent.reserve( totalSize );

    uint32_t cursor = 8u;
    std::vector<uint8_t> chunk( 0x20000u );
    while ( outContent.size() < totalSize ) {
        if ( cursor + 2u > size ) {
            outError = "truncated .ZC chunk header";
            return false;
        }

        const uint32_t chunkSize = ReadBE16( pData + cursor );
        cursor += 2u;
        if ( cursor + chunkSize > size ) {
            outError = "truncated .ZC chunk";
            return false;
        }

        z_stream stream = {};
        if ( inflateInit( &stream ) != Z_OK ) {
            outError = "inflateInit failed";
            return false;
        }

        stream.next_in = const_cast<Bytef *>( pData + cursor );
        stream.avail_in = chunkSize;

        int32_t result = Z_OK;
        while ( result == Z_OK ) {
            stream.next_out = chunk.data();
            stream.avail_out = uInt( chunk.size() );
            result = inflate( &stream, Z_NO_FLUSH );
            outContent.insert( outContent.end(), chunk.data(),
                               chunk.data() +
                                   ( chunk.size() - stream.avail_out ) );
        }
        inflateEnd( &stream );

        if ( result != Z_STREAM_END ) {
            outError = "corrupt zlib chunk";
            return false;
        }
        cursor += chunkSize;
    }

    if ( outContent.size() != totalSize ) {
        outError = "inflated size does not match the .ZC header";
        return false;
    }
    return true;
}

std::filesystem::path
FindResourceRoot( const std::filesystem::path &gamePath ) {
    std::error_code errorCode;
    for ( const std::filesystem::path &candidate :
          { gamePath / kResourceRoot, gamePath / "BNK", gamePath } ) {
        const std::filesystem::path mapPath =
            ResolveHostPathCasing( candidate / "Bnk1.map" );
        if ( std::filesystem::is_regular_file( mapPath, errorCode ) ) {
            return mapPath.parent_path();
        }
    }
    return {};
}

struct NameIndex {
    std::unordered_map<uint32_t, std::string> PathByCRC;
    std::set<std::string> Folders;
};

static void IndexPCResources( const std::filesystem::path &resourceRoot,
                              FileMap &hasher,
                              NameIndex &outIndex ) {
    std::error_code errorCode;
    std::filesystem::recursive_directory_iterator it( resourceRoot, errorCode );
    const std::filesystem::recursive_directory_iterator end;
    for ( ; !errorCode && it != end; it.increment( errorCode ) ) {
        if ( !it->is_regular_file( errorCode ) ) {
            continue;
        }

        const std::string relativePath =
            std::filesystem::relative( it->path(), resourceRoot )
                .generic_string();
        outIndex.PathByCRC.emplace( hasher.hashFilename( relativePath.c_str() ),
                                    relativePath );
        outIndex.PathByCRC.emplace(
            hasher.hashFilename( ( relativePath + ".zc" ).c_str() ),
            relativePath );

        const size_t slash = relativePath.rfind( '/' );
        outIndex.Folders.insert( slash == std::string::npos
                                     ? std::string()
                                     : relativePath.substr( 0u, slash + 1u ) );
    }
}

// Files new to PC are not in the install, so their names are rebuilt from
// the words in each Xbox bank's directory (its build path holds the asset
// name, e.g. ".../Vehicules/Cars/Nissan/350Z_Rst") tried in every PC folder.
static void ResolveNewFileNames( std::vector<ImportedFile> &files,
                                 const NameIndex &index,
                                 FileMap &hasher ) {
    static constexpr const char *kSuffixes[] = { ".bnk", "_I.bnk",
                                                 "_audio.bnk" };

    std::unordered_map<uint32_t, ImportedFile *> unresolved;
    std::set<std::string> stems;
    for ( ImportedFile &file : files ) {
        if ( file.Path.empty() ) {
            unresolved.emplace( file.CRC, &file );
        }
        for ( const std::string &word : file.Bank.DirectoryWords ) {
            if ( word.find( '.' ) == std::string::npos ) {
                stems.insert( word );
            }
        }
    }

    for ( const std::string &folder : index.Folders ) {
        if ( unresolved.empty() ) {
            break;
        }

        for ( const std::string &stem : stems ) {
            for ( const char *pSuffix : kSuffixes ) {
                const std::string candidate = folder + stem + pSuffix;
                for ( const std::string &name :
                      { candidate, candidate + ".zc" } ) {
                    const auto found =
                        unresolved.find( hasher.hashFilename( name.c_str() ) );
                    if ( found == unresolved.end() ) {
                        continue;
                    }

                    found->second->Path = candidate;
                    unresolved.erase( found );
                }
            }
        }
    }
}

static const StfsFile *FindPackageFile( const StfsPackage &package,
                                        const char *pName ) {
    for ( const StfsFile &file : package.getFiles() ) {
        if ( StringCmpI( file.Path.c_str(), pName ) == 0 ) {
            return &file;
        }
    }
    return nullptr;
}

struct ManifestAction {
    std::string Type;
    std::map<std::string, std::string> Attributes;
    std::vector<std::pair<std::string, std::string>> Values; // DESC
};

// The Xbox manifests are not well-formed XML ("<!Audi A4 DTM />" comments,
// 'type' where the PC reads 'name'): scan the ACTION tags by hand.
static std::map<std::string, std::string>
ParseTagAttributes( const std::string &tag ) {
    std::map<std::string, std::string> attributes;
    size_t cursor = 0u;
    while ( ( cursor = tag.find( '=', cursor ) ) != std::string::npos ) {
        size_t nameEnd = cursor;
        while ( nameEnd > 0u && isspace( uint8_t( tag[nameEnd - 1u] ) ) ) {
            nameEnd--;
        }
        size_t nameStart = nameEnd;
        while ( nameStart > 0u && ( isalnum( uint8_t( tag[nameStart - 1u] ) ) ||
                                    tag[nameStart - 1u] == '_' ) ) {
            nameStart--;
        }

        const size_t open = tag.find( '"', cursor );
        const size_t close = ( open == std::string::npos )
                                 ? std::string::npos
                                 : tag.find( '"', open + 1u );
        if ( close == std::string::npos ) {
            break;
        }

        std::string name = tag.substr( nameStart, nameEnd - nameStart );
        std::transform( name.begin(), name.end(), name.begin(), ::tolower );
        attributes[name] = tag.substr( open + 1u, close - open - 1u );
        cursor = close + 1u;
    }
    return attributes;
}

static std::vector<ManifestAction>
ParseManifest( const std::string &manifest ) {
    std::vector<ManifestAction> actions;
    size_t cursor = 0u;
    while ( ( cursor = manifest.find( "<ACTION", cursor ) ) !=
            std::string::npos ) {
        const size_t tagEnd = manifest.find( '>', cursor );
        if ( tagEnd == std::string::npos ) {
            break;
        }

        ManifestAction action;
        action.Attributes =
            ParseTagAttributes( manifest.substr( cursor, tagEnd - cursor ) );
        action.Type = action.Attributes.count( "type" ) != 0u
                          ? action.Attributes["type"]
                          : action.Attributes["name"];

        const bool bSelfClosing = manifest[tagEnd - 1u] == '/';
        cursor = tagEnd + 1u;
        if ( bSelfClosing ) {
            actions.push_back( action );
            continue;
        }

        const size_t closeTag = manifest.find( "</ACTION>", cursor );
        const std::string body = manifest.substr(
            cursor, closeTag == std::string::npos ? std::string::npos
                                                  : closeTag - cursor );
        size_t child = 0u;
        while ( ( child = body.find( '<', child ) ) != std::string::npos ) {
            const size_t childEnd = body.find( '>', child );
            if ( childEnd == std::string::npos ) {
                break;
            }
            const std::string tag =
                body.substr( child + 1u, childEnd - child - 1u );
            const size_t nameEnd = tag.find_first_of( " \t\r\n/" );
            const std::string language = tag.substr( 0u, nameEnd );
            auto attributes = ParseTagAttributes( tag );
            if ( language.size() == 2u && attributes.count( "value" ) != 0u ) {
                action.Values.push_back( { language, attributes["value"] } );
            }
            child = childEnd + 1u;
        }

        actions.push_back( action );
        cursor =
            ( closeTag == std::string::npos ) ? manifest.size() : closeTag + 9u;
    }
    return actions;
}

static std::vector<uint32_t>
GetAddedVehicleIDs( const std::vector<ManifestAction> &actions ) {
    std::vector<uint32_t> carIDs;
    for ( const ManifestAction &action : actions ) {
        if ( StringCmpI( action.Type.c_str(), "ADDVEHICLE" ) != 0 ) {
            continue;
        }
        const auto id = action.Attributes.find( "database_id" );
        const uint32_t carID =
            ( id == action.Attributes.end() )
                ? 0u
                : uint32_t( strtoul( id->second.c_str(), nullptr, 10 ) );
        if ( std::find( carIDs.begin(), carIDs.end(), carID ) ==
             carIDs.end() ) {
            carIDs.push_back( carID );
        }
    }
    return carIDs;
}

static std::string EscapeXML( const std::string &text ) {
    std::string escaped;
    for ( const char character : text ) {
        switch ( character ) {
        case '&':
            escaped += "&amp;";
            break;
        case '<':
            escaped += "&lt;";
            break;
        case '>':
            escaped += "&gt;";
            break;
        case '"':
            escaped += "&quot;";
            break;
        default:
            escaped += character;
            break;
        }
    }
    return escaped;
}

static std::string WriteContentDesc( const std::vector<ManifestAction> &actions,
                                     const DatabaseActions &database,
                                     const uint32_t revision ) {
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += "<CONTENTDESC origin=\"xbox360\" revision=\"" +
           std::to_string( revision ) + "\">\n";

    for ( const ManifestAction &action : actions ) {
        xml += "<ACTION name=\"" + EscapeXML( action.Type ) + "\"";
        for ( const auto &attribute : action.Attributes ) {
            if ( attribute.first != "type" && attribute.first != "name" ) {
                xml += " " + attribute.first + "=\"" +
                       EscapeXML( attribute.second ) + "\"";
            }
        }
        if ( action.Values.empty() ) {
            xml += " />\n";
            continue;
        }

        xml += ">\n";
        for ( const auto &value : action.Values ) {
            std::string text = value.second;
            std::replace( text.begin(), text.end(), '\n', ' ' );
            text.erase( std::remove( text.begin(), text.end(), '\r' ),
                        text.end() );
            xml += "\t<" + value.first + ">" + EscapeXML( text ) + "</" +
                   value.first + ">\n";
        }
        xml += "</ACTION>\n";
    }

    for ( const DatabaseString &string : database.Strings ) {
        xml += "<ACTION name=\"ADDDBSTRING\" table=\"" + string.Table +
               "\" id=\"" + string.Hashcode + "\">";
        for ( const auto &translation : string.Translations ) {
            xml += "<" + translation.first + ">" +
                   EscapeXML( translation.second ) + "</" + translation.first +
                   ">";
        }
        xml += "</ACTION>\n";
    }

    for ( const DatabaseRow &row : database.ReplacedRows ) {
        xml += "<ACTION name=\"REPLACEDBROW\" table=\"" + row.Table + "\">" +
               EscapeXML( row.Row ) + "</ACTION>\n";
    }

    xml += "</CONTENTDESC>\n";
    return xml;
}

static bool ExtractMapEntries( const std::vector<uint8_t> &mapContent,
                               const std::vector<uint8_t> &bigContent,
                               std::vector<ImportedFile> &outFiles ) {
    if ( mapContent.size() < kMapHeaderSize ||
         memcmp( mapContent.data(), "MAP", 3 ) != 0 ) {
        OTDU_LOG_ALWAYS( "%s is not a MAP3/MAP4 file\n", kMapFileName );
        return false;
    }

    for ( size_t cursor = kMapHeaderSize;
          cursor + kMapEntrySize <= mapContent.size();
          cursor += kMapEntrySize ) {
        FileMapEntry entry;
        entry.deserialize( mapContent.data() + cursor );

        if ( uint64_t( entry.Offset ) + entry.SizeWithPadding >
             bigContent.size() ) {
            OTDU_LOG_ALWAYS( "Entry %08x points past the end of %s\n",
                             entry.CRC, kBigFileName );
            return false;
        }

        ImportedFile file;
        file.CRC = entry.CRC;
        file.Version = entry.Version;

        const uint8_t *pPayload = bigContent.data() + entry.Offset;
        if ( entry.bCompressed ) {
            std::string error;
            if ( !InflateZC( pPayload, entry.SizeWithPadding, file.Content,
                             error ) ) {
                OTDU_LOG_ALWAYS( "Entry %08x: %s\n", entry.CRC, error.c_str() );
                return false;
            }
        } else {
            file.Content.assign( pPayload, pPayload + entry.Size );
        }

        outFiles.push_back( std::move( file ) );
    }

    return true;
}

static void AppendLine( std::string &report, const char *pFormat, ... ) {
    char buffer[1024];
    va_list args;
    va_start( args, pFormat );
    vsnprintf( buffer, sizeof( buffer ), pFormat, args );
    va_end( args );
    report += buffer;
}

static std::string DescribeBankEntries( const XboxBankInfo &bank ) {
    std::map<std::string, uint32_t> counts;
    for ( const XboxBankEntry &entry : bank.Entries ) {
        char key[40];
        snprintf( key, sizeof( key ), "%s%s(%d/%d)",
                  entry.bPayloadConverted ? "pc:" : "", entry.FourCC,
                  entry.Type, entry.Group );
        counts[key]++;
    }

    std::string description;
    for ( const auto &count : counts ) {
        description += " " + count.first + "x" + std::to_string( count.second );
    }
    return description;
}

// {u32 count, count x (rpm, torque)}: big endian plain text on Xbox 360, TEA
// encrypted on PC (BankVehicle::loadResources decrypts it in place).
static bool ConvertXboxTorqueCurve( const uint8_t *pXbox,
                                    const size_t size,
                                    std::vector<uint8_t> &outPC,
                                    std::string &outError ) {
    if ( size < 4u || size % 4u != 0u ||
         4u + uint64_t( ReadBE32( pXbox ) ) * 8u > size ) {
        outError = "unexpected torque curve size";
        return false;
    }

    outPC.assign( pXbox, pXbox + size );
    for ( size_t i = 0; i < size; i += 4u ) {
        SwapInPlace32( outPC.data() + i );
    }
    EncryptBankTEA( outPC.data(), uint32_t( size ) );
    return true;
}

static void ConvertLooseFile( ImportedFile &file ) {
    if ( StringCmpI( file.Path.c_str(), kIKOffsetDBPath ) == 0 ) {
        // Big endian on PC as well: SCIKOffsetDB::parse checks the hashcode
        file.Status = "same layout on PC";
        return;
    }
    if ( StringCmpI( file.Path.c_str(), kCameraDBPath ) != 0 ) {
        return;
    }

    std::vector<uint8_t> converted;
    std::string error;
    if ( !ConvertXboxCameraDB( file.Content.data(), file.Content.size(),
                               converted, error ) ) {
        file.Status = "camera database FAILED: " + error;
        file.bInstallable = false;
        return;
    }
    file.Content = std::move( converted );
    file.Status = "converted";
}

// BankVehicle loads car banks into fixed buffers (FUN_009ca2f0 sizes), with
// 0x1a1 bytes of slack on top of the file (GSFile::loadFile)
static size_t GetVehicleBankBudget( const std::string &path ) {
    static constexpr size_t kSlack = 0x1a1u;
    const std::string folder = "Vehicules/";
    if ( StringCmpI( path.substr( 0u, folder.size() ).c_str(),
                     folder.c_str() ) != 0 ||
         StringCmpI( path.c_str(), "Vehicules/colors.bnk" ) == 0 ) {
        return 0u;
    }

    const std::string rimFolder = "Vehicules/Rim/";
    if ( StringCmpI( path.substr( 0u, rimFolder.size() ).c_str(),
                     rimFolder.c_str() ) == 0 ) {
        return 0x87ae1u - kSlack;
    }
    const std::string interiorSuffix = "_I.bnk";
    const bool bInterior =
        path.size() > interiorSuffix.size() &&
        StringCmpI( path.substr( path.size() - interiorSuffix.size() ).c_str(),
                    interiorSuffix.c_str() ) == 0;
    return ( bInterior ? 0x633333u : 0x300000u ) - kSlack;
}

enum class eRenderPayload {
    RP_None,
    RP_2DB,
    RP_3DD,
    RP_3DG,
    RP_2DM,
    RP_TorqueCurve,
    RP_XMB,
    RP_VMF,
    RP_SameOnPC
};

// eAssetGroup / eAssetType (source/filesystem/bank.h)
static constexpr int16_t kGroupPhysics = 0xb;
static constexpr int16_t kTypeTorqueBinary = 1;
static constexpr int16_t kGroupFrontEnd = 3;
static constexpr int16_t kTypeHUDText = 4;

static eRenderPayload GetRenderPayload( const std::vector<uint8_t> &bank,
                                        const XboxBankEntry &entry ) {
    if ( entry.Size < 0x10u ) {
        return eRenderPayload::RP_None;
    }

    // MS-ADPCM sounds and HUD descriptions are little endian / text already
    const uint8_t *pPayload = bank.data() + entry.Offset;
    if ( memcmp( pPayload, "RIFF", 4 ) == 0 ||
         ( entry.Group == kGroupFrontEnd && entry.Type == kTypeHUDText ) ) {
        return eRenderPayload::RP_SameOnPC;
    }
    if ( memcmp( pPayload, "XMBF", 4 ) == 0 ) {
        return eRenderPayload::RP_XMB;
    }
    if ( memcmp( pPayload, "VMF", 4 ) == 0 ) {
        return eRenderPayload::RP_VMF;
    }
    if ( entry.Group == kGroupPhysics && entry.Type == kTypeTorqueBinary ) {
        return eRenderPayload::RP_TorqueCurve;
    }

    // Still big endian: the fourcc dword reads backwards.
    const uint8_t *pMagic = pPayload + 0x0c;
    if ( memcmp( pMagic, "BD2.", 4 ) == 0 ) {
        return eRenderPayload::RP_2DB;
    }
    if ( memcmp( pMagic, "DD3.", 4 ) == 0 ) {
        return eRenderPayload::RP_3DD;
    }
    if ( memcmp( pMagic, "GD3.", 4 ) == 0 ) {
        return eRenderPayload::RP_3DG;
    }
    if ( memcmp( pMagic, "MD2.", 4 ) == 0 ) {
        return eRenderPayload::RP_2DM;
    }
    return eRenderPayload::RP_None;
}

// Converts every payload the importer knows about and rebuilds the bank
// around the new (smaller) entries.
static void ConvertBankPayloads( ImportedFile &file,
                                 const std::filesystem::path &resourceRoot ) {
    TextureConversionContext context;
    context.Policy =
        StringCmpI( file.Path.substr( 0u, strlen( kFrontEndFolder ) ).c_str(),
                    kFrontEndFolder ) == 0
            ? eTextureUploadPolicy::TUP_Eager
            : eTextureUploadPolicy::TUP_Lazy;

    std::vector<uint8_t> pcBank;
    std::vector<XboxBankEntry> pcEntries;
    std::string error;
    if ( file.bHasPCTwin && ReadFile( resourceRoot / file.Path, pcBank ) &&
         ReadPCBankEntries( pcBank, pcEntries, error ) ) {
        for ( const XboxBankEntry &entry : pcEntries ) {
            CollectPCTextureTypes( pcBank.data() + entry.Offset, entry.Size,
                                   context.PCTypes );
        }
    }

    uint32_t numConverted = 0u;
    uint32_t numFailed = 0u;
    std::string firstError;
    for ( size_t i = 0; i < file.Bank.Entries.size(); i++ ) {
        std::vector<XboxBankEntry> entries;
        if ( !ReadPCBankEntries( file.Content, entries, error ) ||
             entries.size() != file.Bank.Entries.size() ) {
            file.Status = "bank rebuild FAILED: " + error;
            file.bInstallable = false;
            return;
        }

        const eRenderPayload payload =
            GetRenderPayload( file.Content, entries[i] );
        const uint8_t *pPayload = file.Content.data() + entries[i].Offset;
        const size_t payloadSize = entries[i].Size;

        bool bConverted = false;
        std::vector<uint8_t> converted;
        switch ( payload ) {
        case eRenderPayload::RP_2DB:
            bConverted = ConvertXbox2DB( pPayload, payloadSize, context,
                                         converted, error );
            break;
        case eRenderPayload::RP_3DD:
            bConverted =
                ConvertXbox3DD( pPayload, payloadSize, converted, error );
            break;
        case eRenderPayload::RP_3DG:
            bConverted =
                ConvertXbox3DG( pPayload, payloadSize, converted, error );
            break;
        case eRenderPayload::RP_2DM:
            bConverted =
                ConvertXbox2DM( pPayload, payloadSize, converted, error );
            break;
        case eRenderPayload::RP_TorqueCurve:
            bConverted = ConvertXboxTorqueCurve( pPayload, payloadSize,
                                                 converted, error );
            break;
        case eRenderPayload::RP_XMB:
            bConverted =
                ConvertXboxXMB( pPayload, payloadSize, converted, error );
            break;
        case eRenderPayload::RP_VMF:
            bConverted =
                ConvertXboxVMF( pPayload, payloadSize, converted, error );
            break;
        case eRenderPayload::RP_SameOnPC:
            file.Bank.Entries[i].bPayloadConverted = true;
            numConverted++;
            continue;
        case eRenderPayload::RP_None:
            continue;
        }

        if ( !bConverted ) {
            error = std::string( entries[i].FourCC ) + ": " + error;
            if ( numFailed++ == 0u ) {
                firstError = error;
            }
            continue;
        }

        std::vector<uint8_t> rebuilt;
        if ( !ReplaceBankEntry( file.Content, int32_t( i ), converted, rebuilt,
                                error ) ) {
            file.Status = "bank rebuild FAILED: " + error;
            file.bInstallable = false;
            return;
        }

        file.Content = std::move( rebuilt );
        file.Bank.Entries[i].bPayloadConverted = true;
        numConverted++;
    }

    // Lays every payload out again on the PC alignment, including the ones
    // that did not need converting
    std::vector<XboxBankEntry> entries;
    std::vector<uint8_t> repacked;
    if ( !file.Bank.Entries.empty() &&
         ( !ReadPCBankEntries( file.Content, entries, error ) ||
           !ReplaceBankEntry(
               file.Content, 0,
               std::vector<uint8_t>( file.Content.begin() + entries[0].Offset,
                                     file.Content.begin() + entries[0].Offset +
                                         entries[0].Size ),
               repacked, error ) ) ) {
        file.Status = "bank rebuild FAILED: " + error;
        file.bInstallable = false;
        return;
    }
    if ( !repacked.empty() ) {
        file.Content = std::move( repacked );
    }

    uint32_t numRemaining = 0u;
    for ( const XboxBankEntry &entry : file.Bank.Entries ) {
        numRemaining += entry.bPayloadConverted ? 0u : 1u;
    }

    file.bInstallable = numRemaining == 0u;

    char status[256];
    snprintf( status, sizeof( status ),
              "%u payload(s) converted, %u still big endian%s%s%s",
              numConverted, numRemaining,
              file.bInstallable ? "" : " (NOT STAGED)",
              numFailed != 0u ? ", first failure: " : "", firstError.c_str() );
    file.Status = status;

    const size_t budget = GetVehicleBankBudget( file.Path );
    if ( budget != 0u && file.Content.size() > budget ) {
        file.bInstallable = false;
        file.Status += " (NOT STAGED: larger than the game's car bank buffer)";
    }
}

static bool IsDatabaseBank( const std::string &path ) {
    return StringCmpI( path.substr( 0u, strlen( kDatabaseFolder ) ).c_str(),
                       kDatabaseFolder ) == 0 &&
           path.size() > 4u &&
           StringCmpI( path.c_str() + path.size() - 4u, ".bnk" ) == 0;
}

// "DataBase/DB_US.bnk" -> "us"
static std::string GetDatabaseLanguage( const std::string &path ) {
    const size_t underscore = path.rfind( '_' );
    const size_t dot = path.rfind( '.' );
    if ( underscore == std::string::npos || dot != underscore + 3u ) {
        return std::string();
    }
    std::string language = path.substr( underscore + 1u, 2u );
    std::transform( language.begin(), language.end(), language.begin(),
                    ::tolower );
    return language;
}

static bool BuildDatabase( const std::vector<ImportedFile> &files,
                           const std::filesystem::path &resourceRoot,
                           const std::vector<uint32_t> &dlcCarIDs,
                           const std::filesystem::path &outputPath,
                           const ReservedStringIDs &reservedIDs,
                           DatabaseActions &outActions,
                           std::string &report ) {
    std::string error;
    std::vector<DatabaseTable> xboxTables, pcTables;
    std::vector<LocalizedStringTables> xboxStrings, pcStrings;
    for ( const ImportedFile &file : files ) {
        if ( !file.bBankConverted || !IsDatabaseBank( file.Path ) ) {
            continue;
        }

        std::vector<uint8_t> pcBank;
        if ( !ReadFile( resourceRoot / file.Path, pcBank ) ) {
            AppendLine( report, "\n(cannot read the PC %s)\n",
                        file.Path.c_str() );
            return false;
        }

        const std::string language = GetDatabaseLanguage( file.Path );
        bool bRead = true;
        if ( language.empty() ) {
            bRead = ReadXboxDatabase( file.Content, xboxTables, error ) &&
                    ReadPCDatabase( pcBank, pcTables, error );
        } else {
            xboxStrings.push_back( { language, {} } );
            pcStrings.push_back( { language, {} } );
            bRead = ReadStringTables( file.Content, xboxStrings.back().Tables,
                                      error ) &&
                    ReadStringTables( pcBank, pcStrings.back().Tables, error );
        }
        if ( !bRead ) {
            AppendLine( report, "\n(cannot read %s: %s)\n", file.Path.c_str(),
                        error.c_str() );
            return false;
        }
    }

    if ( xboxTables.empty() ) {
        AppendLine( report, "\n(no database in this package)\n" );
        return true;
    }

    for ( const DatabaseTable &table : xboxTables ) {
        WriteFile( outputPath / "database" / ( table.Name + ".db" ),
                   table.Text.data(), table.Text.size() );
    }

    report += "\n";
    WriteDatabaseReport( xboxTables, pcTables, dlcCarIDs, report );
    report += "\n";
    if ( !BuildDatabaseActions( xboxTables, pcTables, xboxStrings, pcStrings,
                                reservedIDs, outActions, report, error ) ) {
        AppendLine( report, "(database actions FAILED: %s)\n", error.c_str() );
        return false;
    }
    AppendLine( report, "=> %zu REPLACEDBROW, %zu ADDDBSTRING\n",
                outActions.ReplacedRows.size(), outActions.Strings.size() );
    return true;
}

static void ReportProgress( const XboxImportSettings &settings,
                            const float progress ) {
    if ( settings.OnProgress ) {
        settings.OnProgress( progress );
    }
}

bool ImportXboxPackage( const XboxImportSettings &settings,
                        XboxImportResult &outResult ) {
    outResult = XboxImportResult();

    const std::filesystem::path resourceRoot =
        FindResourceRoot( settings.Game );
    if ( resourceRoot.empty() ) {
        outResult.Error = "Cannot find EURO/BNK/Bnk1.map under '" +
                          settings.Game.string() + "'";
        return false;
    }

    StfsPackage package;
    if ( !package.open( settings.Package ) ) {
        outResult.Error = "Not a readable Xbox 360 package";
        return false;
    }
    outResult.DisplayName = package.getDisplayName();
    outResult.TitleID = package.getTitleID();

    OTDU_LOG_ALWAYS( "Package '%s' (title %08x, content type %08x, %zu "
                     "file(s))\n",
                     package.getDisplayName().c_str(), package.getTitleID(),
                     package.getContentType(), package.getFiles().size() );

    const StfsFile *pMapFile = FindPackageFile( package, kMapFileName );
    const StfsFile *pBigFile = FindPackageFile( package, kBigFileName );
    const StfsFile *pManifest =
        FindPackageFile( package, kContentDescFileName );
    if ( pMapFile == nullptr || pBigFile == nullptr ) {
        outResult.Error = std::string( "The package holds no " ) +
                          kMapFileName + "/" + kBigFileName +
                          " pair; not a Test Drive Unlimited car pack";
        return false;
    }

    std::string error;
    std::vector<uint8_t> mapContent, bigContent, manifestContent;
    if ( !package.readFile( *pMapFile, mapContent, error ) ||
         !package.readFile( *pBigFile, bigContent, error ) ||
         ( pManifest != nullptr &&
           !package.readFile( *pManifest, manifestContent, error ) ) ) {
        outResult.Error = "Cannot read the package: " + error;
        return false;
    }
    ReportProgress( settings, 0.05f );

    std::vector<ImportedFile> files;
    if ( !ExtractMapEntries( mapContent, bigContent, files ) ) {
        outResult.Error = "Cannot unpack the car pack";
        return false;
    }
    bigContent = std::vector<uint8_t>();
    ReportProgress( settings, 0.15f );

    FileMap hasher;
    hasher.initializeCRCLUT();

    NameIndex index;
    IndexPCResources( resourceRoot, hasher, index );
    ReportProgress( settings, 0.2f );

    const std::filesystem::path &outputPath = settings.Output;
    for ( ImportedFile &file : files ) {
        const auto twin = index.PathByCRC.find( file.CRC );
        if ( twin != index.PathByCRC.end() ) {
            file.Path = twin->second;
            file.bHasPCTwin = true;
        }

        if ( settings.bKeepRaw ) {
            char rawName[16];
            snprintf( rawName, sizeof( rawName ), "%08x.bin", file.CRC );
            WriteFile( outputPath / kRawFolder / rawName, file.Content.data(),
                       file.Content.size() );
        }

        if ( !IsBigEndianBank( file.Content ) ) {
            file.Status = "not a bank: needs a dedicated converter";
            continue;
        }

        if ( !SwapBankContainer( file.Content, file.Bank, error ) ) {
            file.Status = "bank container FAILED: " + error;
            file.bInstallable = false;
            continue;
        }

        file.bBankConverted = true;
        file.Status = "container converted, payloads still big endian";
    }

    ResolveNewFileNames( files, index, hasher );
    ReportProgress( settings, 0.25f );

    for ( size_t i = 0; i < files.size(); i++ ) {
        ImportedFile &file = files[i];
        if ( file.Path.empty() ) {
            continue;
        }
        if ( file.bBankConverted && !IsDatabaseBank( file.Path ) ) {
            ConvertBankPayloads( file, resourceRoot );
        } else if ( !IsBigEndianBank( file.Content ) ) {
            ConvertLooseFile( file );
        }
        ReportProgress( settings, 0.25f + 0.65f * float( i + 1 ) /
                                              float( files.size() ) );
    }

    std::string &report = outResult.Report;
    AppendLine( report, "Package: %s (title %08x)\n\n",
                package.getDisplayName().c_str(), package.getTitleID() );
    AppendLine( report, "== Files (%zu) ==\n", files.size() );

    std::sort( files.begin(), files.end(),
               []( const ImportedFile &lhs, const ImportedFile &rhs ) {
                   return lhs.Path < rhs.Path;
               } );
    outResult.NumFiles = files.size();
    for ( const ImportedFile &file : files ) {
        char name[16];
        snprintf( name, sizeof( name ), "%08x", file.CRC );
        const std::string path =
            file.Path.empty() ? std::string( "?? " ) + name : file.Path;
        outResult.NumUnnamed += file.Path.empty() ? 1u : 0u;
        outResult.NumFailed +=
            ( !file.bBankConverted && IsBigEndianBank( file.Content ) ) ? 1u
                                                                        : 0u;

        AppendLine( report, "%-52s %-9s v%-8x %9zu  %s%s\n", path.c_str(),
                    file.bHasPCTwin ? "pc-twin" : "new", file.Version,
                    file.Content.size(), file.Status.c_str(),
                    DescribeBankEntries( file.Bank ).c_str() );

        // Replaced by REPLACEDBROW/ADDDBSTRING actions
        if ( file.Path.empty() || IsDatabaseBank( file.Path ) ) {
            continue;
        }
        if ( !file.bInstallable ) {
            outResult.NumSkipped++;
            continue;
        }
        if ( WriteFile( outputPath / kStagingFolder / file.Path,
                        file.Content.data(), file.Content.size() ) ) {
            outResult.NumStaged++;
        } else {
            outResult.NumSkipped++;
        }
    }

    const std::vector<ManifestAction> manifest = ParseManifest(
        std::string( manifestContent.begin(), manifestContent.end() ) );
    const std::vector<uint32_t> addedVehicles = GetAddedVehicleIDs( manifest );
    outResult.NumVehicles = uint32_t( addedVehicles.size() );

    DatabaseActions databaseActions;
    outResult.bDatabaseBuilt = BuildDatabase(
        files, resourceRoot, addedVehicles, outputPath,
        CollectInstalledStringIDs( settings.Game / "opentdu_data" / "mods",
                                   settings.PackId ),
        databaseActions, report );

    for ( const ImportedFile &file : files ) {
        outResult.Revision = std::max( outResult.Revision, file.Version );
    }
    const std::string contentDesc =
        WriteContentDesc( manifest, databaseActions, outResult.Revision );
    if ( !WriteFile( outputPath / kContentDescFileName, contentDesc.data(),
                     contentDesc.size() ) ) {
        outResult.Error = "Cannot write into '" + outputPath.string() + "'";
        return false;
    }
    AppendLine( report, "%s: %zu bytes (revision %u)\n", kContentDescFileName,
                contentDesc.size(), outResult.Revision );

    WriteFile( outputPath / kReportFileName, report.data(), report.size() );
    ReportProgress( settings, 1.0f );

    if ( outResult.NumStaged == 0u ) {
        outResult.Error = "Nothing in the package could be converted";
        return false;
    }
    return true;
}
