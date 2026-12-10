#include "shared.h"
#include "pc_mod_import.h"

#include "core/logger.h"

#include "../mod_packer/mod_pack_writer.h"
#include "../xbox_importer/xbox_database.h"

#include <cctype>
#include <cstdarg>
#include <map>
#include <unordered_map>

static constexpr const char *kModsFolder = "opentdu_data/mods";
static constexpr const char *kModsStateFileName = "mods.ini";
static constexpr const char *kContentDescFileName = "contentdesc.xml";
static constexpr const char *kReportFileName = "import_report.txt";
static constexpr uint32_t kPackVersion = 1u;
static constexpr int32_t kMaxResourceRootDepth = 4;

// ModInstaller::kMaxContentDescSize
static constexpr size_t kMaxContentDescSize = 0x1000000u;
// kMaxStationsPerRadioSlot: one pack mounts a single radio slot
static constexpr size_t kMaxStationsPerPack = 4u;

// GSCarDisplay kRetailBankCapacity in the -bigbnk order (body, interior,
// rims, traffic); a bank loads when capacity > size + kBankLoadOverhead
static constexpr uint32_t kRetailBankCapacity[] = { 0x300000u, 0x633333u,
                                                    0x851ebu, 0x87ae1u };
static constexpr const char *kBankTypeNames[] = { "body", "interior", "rims",
                                                  "traffic" };
static constexpr uint64_t kBankLoadOverhead = 0x1a1u;
// GSCarDisplay kBigBNKCapacity (plain -bigbnk), same order
static constexpr uint64_t kBigBNKCapacity[] = {
    ( 12u << 20 ) + ( 1u << 18 ), 25u << 20, ( 4u << 20 ) + ( 1u << 18 ),
    ( 2u << 20 ) + ( 1u << 18 ) };

// Files the mod ships next to its data that the game never reads
static constexpr const char *kJunkExtensions[] = {
    ".dll", ".exe", ".bak", ".old", ".tmp", ".url", ".lnk", ".log", ".txt",
};
static constexpr const char *kJunkFileNames[] = {
    "thumbs.db",
    "desktop.ini",
};

enum class eFileKind {
    Packed,
    Identical,
    Database,
    RadioStation,
    Skipped,
};

struct ModFile {
    std::string RelativePath; // as spelled by the mod
    std::filesystem::path Path;
    std::filesystem::path BasePath; // empty when the file is new
    eFileKind Kind = eFileKind::Packed;
    std::string SkipReason;
};

struct RadioStationImport {
    std::filesystem::path StationFile;
    std::string Name;    // as the playlist names itself, = its track folder
    std::string NewName; // unique name, = envname and the pack's folder
    std::u16string Text;
    std::vector<std::string> Tracks;
};

static std::string ToLower( std::string text ) {
    std::transform( text.begin(), text.end(), text.begin(),
                    []( unsigned char c ) { return (char)tolower( c ); } );
    return text;
}

static void AppendLine( std::string &report, const char *pFormat, ... ) {
    char buffer[1024];
    va_list args;
    va_start( args, pFormat );
    vsnprintf( buffer, sizeof( buffer ), pFormat, args );
    va_end( args );
    report += buffer;
}

static std::string FormatSize( const uint64_t size ) {
    char buffer[32];
    snprintf( buffer, sizeof( buffer ), "%.1f MB", double( size ) / 1048576.0 );
    return buffer;
}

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
        return false;
    }
    stream.write( (const char *)pData, (std::streamsize)size );
    return bool( stream );
}

static bool AreFilesIdentical( const std::filesystem::path &lhs,
                               const std::filesystem::path &rhs ) {
    std::error_code errorCode;
    if ( std::filesystem::file_size( lhs, errorCode ) !=
         std::filesystem::file_size( rhs, errorCode ) ) {
        return false;
    }

    std::ifstream lhsStream( lhs, std::ios::binary );
    std::ifstream rhsStream( rhs, std::ios::binary );
    if ( !lhsStream.is_open() || !rhsStream.is_open() ) {
        return false;
    }

    std::vector<char> lhsBuffer( 1u << 20 );
    std::vector<char> rhsBuffer( 1u << 20 );
    while ( lhsStream && rhsStream ) {
        lhsStream.read( lhsBuffer.data(), (std::streamsize)lhsBuffer.size() );
        rhsStream.read( rhsBuffer.data(), (std::streamsize)rhsBuffer.size() );
        if ( lhsStream.gcount() != rhsStream.gcount() ||
             memcmp( lhsBuffer.data(), rhsBuffer.data(),
                     (size_t)lhsStream.gcount() ) != 0 ) {
            return false;
        }
    }
    return true;
}

static std::filesystem::path FindChildI( const std::filesystem::path &folder,
                                         const std::string &name ) {
    std::error_code errorCode;
    const std::string lowerName = ToLower( name );
    for ( const auto &entry :
          std::filesystem::directory_iterator( folder, errorCode ) ) {
        if ( ToLower( entry.path().filename().u8string() ) == lowerName ) {
            return entry.path();
        }
    }
    return {};
}

static std::filesystem::path
FindGameResourceRoot( const std::filesystem::path &gamePath ) {
    std::error_code errorCode;
    for ( const std::filesystem::path &candidate :
          { gamePath / "EURO" / "BNK", gamePath / "BNK", gamePath } ) {
        if ( std::filesystem::is_regular_file( candidate / "Bnk1.map",
                                               errorCode ) ) {
            return candidate;
        }
    }
    return {};
}

bool FindPCModRoot( const std::filesystem::path &input,
                    std::filesystem::path &outRoot,
                    std::string &outError ) {
    const auto isResourceRoot = []( const std::filesystem::path &path ) {
        return ToLower( path.filename().u8string() ) == "bnk" &&
               ToLower( path.parent_path().filename().u8string() ) == "euro";
    };

    if ( isResourceRoot( input ) ) {
        outRoot = input;
        return true;
    }

    std::vector<std::filesystem::path> level = { input };
    for ( int32_t depth = 0; depth < kMaxResourceRootDepth && !level.empty();
          depth++ ) {
        std::vector<std::filesystem::path> found;
        std::vector<std::filesystem::path> nextLevel;
        for ( const std::filesystem::path &folder : level ) {
            std::error_code errorCode;
            for ( const auto &entry :
                  std::filesystem::directory_iterator( folder, errorCode ) ) {
                if ( !entry.is_directory( errorCode ) ) {
                    continue;
                }
                if ( isResourceRoot( entry.path() ) ) {
                    found.push_back( entry.path() );
                } else {
                    nextLevel.push_back( entry.path() );
                }
            }
        }

        if ( found.size() == 1u ) {
            outRoot = found.front();
            return true;
        }
        if ( found.size() > 1u ) {
            outError = "Several Euro/Bnk folders under '" + input.u8string() +
                       "': pick the one to import";
            return false;
        }
        level = std::move( nextLevel );
    }

    outError = "No Euro/Bnk folder under '" + input.u8string() + "'";
    return false;
}

using PathIndex = std::unordered_map<std::string, std::filesystem::path>;

static void
IndexTree( const std::filesystem::path &root,
           PathIndex &outIndex,
           std::vector<std::pair<std::string, std::filesystem::path>> *pList ) {
    std::error_code errorCode;
    std::filesystem::recursive_directory_iterator it( root, errorCode );
    const std::filesystem::recursive_directory_iterator end;
    for ( ; !errorCode && it != end; it.increment( errorCode ) ) {
        if ( !it->is_regular_file( errorCode ) ) {
            continue;
        }
        const std::string relativePath =
            std::filesystem::relative( it->path(), root ).generic_u8string();
        outIndex.emplace( ToLower( relativePath ), it->path() );
        if ( pList != nullptr ) {
            pList->push_back( { relativePath, it->path() } );
        }
    }
}

static std::string GetJunkReason( const std::string &lowerPath ) {
    const std::filesystem::path path = std::filesystem::u8path( lowerPath );
    const std::string fileName = path.filename().u8string();
    const std::string extension = path.extension().u8string();

    if ( fileName.empty() || fileName[0] == '.' ) {
        return "hidden file";
    }
    for ( const char *pName : kJunkFileNames ) {
        if ( fileName == pName ) {
            return "not game data";
        }
    }
    for ( const char *pExtension : kJunkExtensions ) {
        if ( extension == pExtension ) {
            return "not game data";
        }
    }
    if ( !path.has_parent_path() &&
         ( extension == ".map" || extension == ".big" ) ) {
        return "retail bigfile index (OpenTDU reads the loose tree)";
    }
    return {};
}

static bool IsDatabaseBank( const std::string &lowerPath ) {
    if ( lowerPath.compare( 0, 9, "database/" ) != 0 ) {
        return false;
    }
    const std::string name = lowerPath.substr( 9 );
    return name == "db.bnk" ||
           ( name.size() == 9u && name.compare( 0, 3, "db_" ) == 0 &&
             name.compare( 5, 4, ".bnk" ) == 0 );
}

static std::string GetDatabaseLanguage( const std::string &lowerPath ) {
    const size_t underscore = lowerPath.rfind( '_' );
    return ( underscore == std::string::npos )
               ? std::string()
               : lowerPath.substr( underscore + 1u, 2u );
}

static std::u16string UTF8ToUTF16( const std::string &text ) {
    std::u16string out;
    for ( size_t i = 0; i < text.size(); ) {
        const uint8_t c = (uint8_t)text[i];
        uint32_t codepoint = c;
        size_t length = 1u;
        if ( c >= 0xf0u && i + 3u < text.size() ) {
            codepoint =
                ( ( c & 0x07u ) << 18 ) | ( ( text[i + 1] & 0x3fu ) << 12 ) |
                ( ( text[i + 2] & 0x3fu ) << 6 ) | ( text[i + 3] & 0x3fu );
            length = 4u;
        } else if ( c >= 0xe0u && i + 2u < text.size() ) {
            codepoint = ( ( c & 0x0fu ) << 12 ) |
                        ( ( text[i + 1] & 0x3fu ) << 6 ) |
                        ( text[i + 2] & 0x3fu );
            length = 3u;
        } else if ( c >= 0xc0u && i + 1u < text.size() ) {
            codepoint = ( ( c & 0x1fu ) << 6 ) | ( text[i + 1] & 0x3fu );
            length = 2u;
        }
        i += length;

        if ( codepoint >= 0x10000u ) {
            codepoint -= 0x10000u;
            out += char16_t( 0xd800u + ( codepoint >> 10 ) );
            out += char16_t( 0xdc00u + ( codepoint & 0x3ffu ) );
        } else {
            out += char16_t( codepoint );
        }
    }
    return out;
}

static std::string UTF16ToUTF8( const std::u16string &text ) {
    std::string out;
    for ( size_t i = 0; i < text.size(); i++ ) {
        uint32_t codepoint = text[i];
        if ( codepoint >= 0xd800u && codepoint < 0xdc00u &&
             i + 1u < text.size() ) {
            codepoint = 0x10000u + ( ( codepoint - 0xd800u ) << 10 ) +
                        ( text[i + 1] - 0xdc00u );
            i++;
        }

        if ( codepoint < 0x80u ) {
            out += char( codepoint );
        } else if ( codepoint < 0x800u ) {
            out += char( 0xc0u | ( codepoint >> 6 ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        } else if ( codepoint < 0x10000u ) {
            out += char( 0xe0u | ( codepoint >> 12 ) );
            out += char( 0x80u | ( ( codepoint >> 6 ) & 0x3fu ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        } else {
            out += char( 0xf0u | ( codepoint >> 18 ) );
            out += char( 0x80u | ( ( codepoint >> 12 ) & 0x3fu ) );
            out += char( 0x80u | ( ( codepoint >> 6 ) & 0x3fu ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        }
    }
    return out;
}

static std::string FirstQuotedToken( const std::u16string &line ) {
    const size_t open = line.find( u'"' );
    if ( open == std::u16string::npos ) {
        return {};
    }
    const size_t close = line.find( u'"', open + 1u );
    if ( close == std::u16string::npos ) {
        return {};
    }
    return UTF16ToUTF8( line.substr( open + 1u, close - open - 1u ) );
}

// Same grammar as RadioStation::loadPlaylist: a UTF-16LE text whose first
// line names the station, then a track count, then one line per track
// starting with the quoted file name
static bool ReadStation( const std::filesystem::path &stationFile,
                         RadioStationImport &outStation ) {
    std::vector<uint8_t> content;
    if ( !ReadFile( stationFile, content ) || content.size() < 4u ||
         content[0] != 0xffu || content[1] != 0xfeu ) {
        return false;
    }

    outStation.StationFile = stationFile;
    outStation.Text.resize( ( content.size() - 2u ) / 2u );
    memcpy( &outStation.Text[0], content.data() + 2u,
            outStation.Text.size() * sizeof( char16_t ) );

    std::vector<std::u16string> lines;
    size_t start = 0u;
    while ( start < outStation.Text.size() ) {
        size_t end = outStation.Text.find( u'\n', start );
        if ( end == std::u16string::npos ) {
            end = outStation.Text.size();
        }
        lines.push_back( outStation.Text.substr( start, end - start ) );
        start = end + 1u;
    }
    if ( lines.size() < 2u ) {
        return false;
    }

    outStation.Name = FirstQuotedToken( lines[0] );
    const int32_t numTracks = atoi( UTF16ToUTF8( lines[1] ).c_str() );
    for ( int32_t i = 0; i < numTracks && size_t( i + 2 ) < lines.size();
          i++ ) {
        const std::string track = FirstQuotedToken( lines[i + 2] );
        if ( !track.empty() ) {
            outStation.Tracks.push_back( track );
        }
    }
    return !outStation.Name.empty();
}

// Renames the station on its first line, the only one naming it
static std::vector<uint8_t> RenameStation( const RadioStationImport &station ) {
    const size_t lineEnd = station.Text.find( u'\n' );
    std::u16string firstLine = station.Text.substr( 0u, lineEnd );
    const std::u16string oldToken = u"\"" + UTF8ToUTF16( station.Name ) + u"\"";
    const std::u16string newToken =
        u"\"" + UTF8ToUTF16( station.NewName ) + u"\"";
    for ( size_t position = firstLine.find( oldToken );
          position != std::u16string::npos;
          position = firstLine.find( oldToken, position + newToken.size() ) ) {
        firstLine.replace( position, oldToken.size(), newToken );
    }

    const std::u16string text =
        firstLine + ( lineEnd == std::u16string::npos
                          ? std::u16string()
                          : station.Text.substr( lineEnd ) );

    std::vector<uint8_t> content = { 0xffu, 0xfeu };
    content.resize( 2u + text.size() * sizeof( char16_t ) );
    memcpy( content.data() + 2u, text.data(),
            text.size() * sizeof( char16_t ) );
    return content;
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

static std::string MakePackId( const std::string &name ) {
    std::string id;
    bool bPendingSeparator = false;
    for ( const char character : name ) {
        if ( isalnum( (unsigned char)character ) ) {
            if ( bPendingSeparator && !id.empty() ) {
                id += '_';
            }
            id += character;
            bPendingSeparator = false;
        } else {
            bPendingSeparator = true;
        }
    }
    return id;
}

struct DatabaseImport {
    DatabaseActions Actions;
    bool bChanged = false;
};

static bool BuildDatabase( const std::vector<ModFile> &files,
                           const std::filesystem::path &baseRoot,
                           const ReservedStringIDs &reservedIDs,
                           const std::filesystem::path &dumpPath,
                           DatabaseImport &outDatabase,
                           std::string &report,
                           std::string &outError ) {
    std::map<std::string, std::filesystem::path> modBanks;
    for ( const ModFile &file : files ) {
        if ( file.Kind == eFileKind::Database ) {
            modBanks.emplace( ToLower( file.RelativePath ), file.Path );
            outDatabase.bChanged = true;
        }
    }
    if ( !outDatabase.bChanged ) {
        AppendLine( report, "\n(the database is unchanged)\n" );
        return true;
    }

    PathIndex baseDatabase;
    IndexTree( baseRoot / "DataBase", baseDatabase, nullptr );

    std::vector<DatabaseTable> modTables, baseTables;
    std::vector<LocalizedStringTables> modStrings, baseStrings;
    for ( const auto &base : baseDatabase ) {
        const std::string lowerPath = "database/" + base.first;
        if ( !IsDatabaseBank( lowerPath ) ) {
            continue;
        }

        const auto modded = modBanks.find( lowerPath );
        const std::filesystem::path modPath =
            ( modded != modBanks.end() ) ? modded->second : base.second;

        std::vector<uint8_t> baseBank, modBank;
        if ( !ReadFile( base.second, baseBank ) ||
             !ReadFile( modPath, modBank ) ) {
            outError = "Cannot read " + lowerPath;
            return false;
        }

        std::string error;
        bool bRead = true;
        if ( lowerPath == "database/db.bnk" ) {
            bRead = ReadPCDatabase( modBank, modTables, error ) &&
                    ReadPCDatabase( baseBank, baseTables, error );
        } else {
            const std::string language = GetDatabaseLanguage( lowerPath );
            modStrings.push_back( { language, {} } );
            baseStrings.push_back( { language, {} } );
            bRead =
                ReadStringTables( modBank, modStrings.back().Tables, error ) &&
                ReadStringTables( baseBank, baseStrings.back().Tables, error );
        }
        if ( !bRead ) {
            outError = "Cannot read " + lowerPath + ": " + error;
            return false;
        }
    }

    if ( modTables.empty() ) {
        outError = "The game has no DataBase/DB.bnk";
        return false;
    }

    if ( !dumpPath.empty() ) {
        for ( const DatabaseTable &table : modTables ) {
            WriteFile( dumpPath / ( table.Name + ".db" ), table.Text.data(),
                       table.Text.size() );
        }
    }

    report += "\n";
    if ( !BuildDatabaseActions( modTables, baseTables, modStrings, baseStrings,
                                reservedIDs, outDatabase.Actions, report,
                                outError ) ) {
        return false;
    }
    AppendLine( report, "=> %zu REPLACEDBROW, %zu ADDDBSTRING\n",
                outDatabase.Actions.ReplacedRows.size(),
                outDatabase.Actions.Strings.size() );
    AppendLine( report,
                "(rows the mod deleted stay: a pack can replace or add rows, "
                "never remove them; see pc-only above)\n" );
    return true;
}

static void BuildRadio( std::vector<ModFile> &files,
                        const std::filesystem::path &modRadioRoot,
                        const std::string &packName,
                        std::vector<RadioStationImport> &outStations,
                        std::string &report ) {
    for ( ModFile &file : files ) {
        if ( file.Kind != eFileKind::Packed ||
             ToLower( file.Path.extension().u8string() ) != ".station" ) {
            continue;
        }

        RadioStationImport station;
        if ( modRadioRoot.empty() || !ReadStation( file.Path, station ) ) {
            continue;
        }

        const std::filesystem::path trackFolder =
            FindChildI( modRadioRoot, station.Name );
        if ( trackFolder.empty() ) {
            continue;
        }

        file.Kind = eFileKind::RadioStation;
        if ( outStations.size() == kMaxStationsPerPack ) {
            file.Kind = eFileKind::Skipped;
            file.SkipReason = "a pack adds at most 4 radio stations";
            continue;
        }

        station.NewName = station.Name + " (" + packName + ")";
        outStations.push_back( station );
    }

    if ( outStations.empty() ) {
        return;
    }

    AppendLine( report, "\n== Radio ==\n" );
    for ( const RadioStationImport &station : outStations ) {
        AppendLine( report, "'%s' -> added as '%s', %zu track(s)\n",
                    station.Name.c_str(), station.NewName.c_str(),
                    station.Tracks.size() );
    }
    AppendLine( report, "(the retail stations keep their own playlists)\n" );
}

static bool WriteRadio( const std::vector<RadioStationImport> &stations,
                        const std::filesystem::path &modRadioRoot,
                        const std::filesystem::path &baseRadioRoot,
                        const std::filesystem::path &packPath,
                        std::string &report,
                        std::string &outError ) {
    for ( const RadioStationImport &station : stations ) {
        const std::vector<uint8_t> content = RenameStation( station );
        if ( !WriteFile( packPath / std::filesystem::u8path( station.NewName +
                                                             ".station" ),
                         content.data(), content.size() ) ) {
            outError = "Cannot write the '" + station.NewName + "' station";
            return false;
        }

        const std::filesystem::path targetFolder =
            packPath / std::filesystem::u8path( station.NewName );
        std::error_code errorCode;
        std::filesystem::create_directories( targetFolder, errorCode );

        const std::filesystem::path modFolder =
            FindChildI( modRadioRoot, station.Name );
        const std::filesystem::path baseFolder =
            baseRadioRoot.empty() ? std::filesystem::path()
                                  : FindChildI( baseRadioRoot, station.Name );
        for ( const std::string &track : station.Tracks ) {
            std::filesystem::path source = FindChildI( modFolder, track );
            if ( source.empty() && !baseFolder.empty() ) {
                source = FindChildI( baseFolder, track );
            }
            if ( source.empty() ) {
                AppendLine( report, "  missing track '%s/%s'\n",
                            station.Name.c_str(), track.c_str() );
                continue;
            }

            std::filesystem::copy_file(
                source, targetFolder / std::filesystem::u8path( track ),
                std::filesystem::copy_options::overwrite_existing, errorCode );
            if ( errorCode ) {
                outError = "Cannot copy '" + source.u8string() + "'";
                return false;
            }
        }
    }
    return true;
}

// Index in kRetailBankCapacity of the car display pool a bank loads into
static int32_t GetBankPoolType( const std::string &relativePath ) {
    const std::string lowerPath = ToLower( relativePath );
    static constexpr const char *kVehicles = "vehicules/";
    if ( lowerPath.compare( 0, strlen( kVehicles ), kVehicles ) != 0 ||
         std::filesystem::u8path( lowerPath ).extension() != ".bnk" ) {
        return -1;
    }

    const std::string subPath = lowerPath.substr( strlen( kVehicles ) );
    if ( subPath.compare( 0, 4, "rim/" ) == 0 ) {
        return 2;
    }
    if ( subPath.compare( 0, 8, "traffic/" ) == 0 ) {
        return 3;
    }
    if ( subPath.find( '/' ) != std::string::npos ) {
        return -1;
    }
    const size_t length = subPath.size();
    return ( length > 6 && subPath.compare( length - 6, 6, "_i.bnk" ) == 0 )
               ? 1
               : 0;
}

// The bigbnk= attribute: "1" (the -bigbnk defaults) when they are enough,
// else whole MiB per pool; empty when every car bank fits the retail buffers
static std::string MeasureBankRequirement( const std::vector<ModFile> &files,
                                           std::string &report ) {
    uint64_t largest[4] = {};
    std::string largestName[4];
    std::error_code errorCode;
    for ( const ModFile &file : files ) {
        const int32_t type = GetBankPoolType( file.RelativePath );
        if ( file.Kind != eFileKind::Packed || type < 0 ) {
            continue;
        }
        const uint64_t size =
            std::filesystem::file_size( file.Path, errorCode );
        if ( size > largest[type] ) {
            largest[type] = size;
            largestName[type] = file.RelativePath;
        }
    }

    bool bNeeded = false;
    bool bFitsDefaults = true;
    std::string requirement;
    AppendLine( report, "\n== Car bank buffers ==\n" );
    for ( int32_t type = 0; type < 4; type++ ) {
        uint64_t sizeMiB = 0u;
        if ( largest[type] + kBankLoadOverhead >= kRetailBankCapacity[type] ) {
            sizeMiB = ( largest[type] + kBankLoadOverhead ) / ( 1u << 20 ) + 1u;
            bNeeded = true;
            bFitsDefaults &=
                largest[type] + kBankLoadOverhead < kBigBNKCapacity[type];
        }
        requirement += ( type == 0 ? "" : "," ) + std::to_string( sizeMiB );
        AppendLine( report, "%-9s largest %s%s%s\n", kBankTypeNames[type],
                    FormatSize( largest[type] ).c_str(),
                    sizeMiB != 0u ? " -> needs " : "",
                    sizeMiB != 0u ? ( std::to_string( sizeMiB ) + " MiB (" +
                                      largestName[type] + ")" )
                                        .c_str()
                                  : "" );
    }
    if ( bNeeded && bFitsDefaults ) {
        requirement = "1";
    }
    AppendLine( report,
                bNeeded ? "=> bigbnk=\"%s\": the game enables BigBNK while "
                          "this pack is on (no -bigbnk needed)\n"
                        : "=> the retail buffers are enough%s\n",
                bNeeded ? requirement.c_str() : "" );
    return bNeeded ? requirement : std::string();
}

static std::string
WriteContentDesc( const std::string &packName,
                  const std::string &bankRequirement,
                  const std::vector<RadioStationImport> &stations,
                  const DatabaseActions &database ) {
    std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    xml += bankRequirement.empty()
               ? std::string( "<CONTENTDESC>\n" )
               : "<CONTENTDESC bigbnk=\"" + bankRequirement + "\">\n";
    xml += "<ACTION name=\"DESC\"><us>" + EscapeXML( packName ) +
           " (imported PC mod)</us></ACTION>\n";

    for ( const RadioStationImport &station : stations ) {
        xml += "<ACTION name=\"ADDRADIOSTATION\" envname=\"" +
               EscapeXML( station.NewName ) + "\" />\n";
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

static void ClassifyFiles( const std::filesystem::path &modRoot,
                           const std::filesystem::path &baseRoot,
                           std::vector<ModFile> &outFiles ) {
    PathIndex baseIndex;
    IndexTree( baseRoot, baseIndex, nullptr );

    PathIndex modIndex;
    std::vector<std::pair<std::string, std::filesystem::path>> modList;
    IndexTree( modRoot, modIndex, &modList );
    std::sort( modList.begin(), modList.end() );

    size_t numCompared = 0u;
    for ( const auto &entry : modList ) {
        ModFile file;
        file.RelativePath = entry.first;
        file.Path = entry.second;

        const std::string lowerPath = ToLower( entry.first );
        const auto base = baseIndex.find( lowerPath );
        if ( base != baseIndex.end() ) {
            file.BasePath = base->second;
        }

        file.SkipReason = GetJunkReason( lowerPath );
        if ( !file.SkipReason.empty() ) {
            file.Kind = eFileKind::Skipped;
        } else if ( !file.BasePath.empty() &&
                    AreFilesIdentical( file.Path, file.BasePath ) ) {
            file.Kind = eFileKind::Identical;
        } else if ( IsDatabaseBank( lowerPath ) && !file.BasePath.empty() ) {
            file.Kind = eFileKind::Database;
        } else {
            file.Kind = eFileKind::Packed;
        }

        if ( ++numCompared % 500u == 0u ) {
            OTDU_LOG_ALWAYS( "  compared %zu/%zu file(s)\n", numCompared,
                             modList.size() );
        }
        outFiles.push_back( file );
    }
}

static void ReportFiles( const std::vector<ModFile> &files,
                         std::string &report ) {
    std::map<std::string, std::pair<uint32_t, uint64_t>> newByFolder;
    std::map<std::string, std::pair<uint32_t, uint64_t>> changedByFolder;
    uint32_t numIdentical = 0u;
    std::error_code errorCode;

    for ( const ModFile &file : files ) {
        if ( file.Kind == eFileKind::Identical ) {
            numIdentical++;
        }
        if ( file.Kind != eFileKind::Packed ) {
            continue;
        }

        const std::filesystem::path relative =
            std::filesystem::u8path( file.RelativePath );
        std::string folder = relative.parent_path().generic_u8string();
        if ( folder.empty() ) {
            folder = ".";
        }

        auto &bucket = file.BasePath.empty() ? newByFolder[folder]
                                             : changedByFolder[folder];
        bucket.first++;
        bucket.second += std::filesystem::file_size( file.Path, errorCode );
    }

    AppendLine( report, "== Files ==\n" );
    AppendLine( report, "identical to the game (left out): %u\n",
                numIdentical );
    for ( const auto *pBuckets : { &newByFolder, &changedByFolder } ) {
        AppendLine( report, "\n%s:\n",
                    pBuckets == &newByFolder ? "new files"
                                             : "files replacing the game's" );
        for ( const auto &bucket : *pBuckets ) {
            AppendLine( report, "  %-40s %5u file(s) %12s\n",
                        bucket.first.c_str(), bucket.second.first,
                        FormatSize( bucket.second.second ).c_str() );
        }
    }

    AppendLine( report, "\nleft out:\n" );
    for ( const ModFile &file : files ) {
        if ( file.Kind == eFileKind::Skipped ) {
            AppendLine( report, "  %s (%s)\n", file.RelativePath.c_str(),
                        file.SkipReason.c_str() );
        }
    }
}

static bool Fail( PCModImportResult &result, const std::string &error ) {
    result.Error = error;
    return false;
}

bool ImportPCMod( const PCModImportSettings &settings,
                  PCModImportResult &outResult ) {
    outResult = PCModImportResult();

    const std::filesystem::path baseRoot =
        FindGameResourceRoot( settings.Game );
    if ( baseRoot.empty() ) {
        return Fail( outResult, "Cannot find EURO/BNK/Bnk1.map under '" +
                                    settings.Game.u8string() + "'" );
    }

    std::filesystem::path modRoot;
    if ( !FindPCModRoot( settings.Input, modRoot, outResult.Error ) ) {
        return false;
    }

    const std::filesystem::path modRadioRoot =
        FindChildI( modRoot.parent_path(), "Radio" );
    const std::filesystem::path baseRadioRoot =
        FindChildI( baseRoot.parent_path(), "Radio" );

    std::filesystem::path namePath = settings.Input;
    if ( !namePath.has_filename() ) {
        namePath = namePath.parent_path();
    }
    const std::string packName = settings.PackId.empty()
                                     ? namePath.filename().u8string()
                                     : settings.PackId;
    outResult.PackId = MakePackId( packName );
    if ( outResult.PackId.empty() ) {
        return Fail( outResult, "Pick a pack name (-name)" );
    }

    std::string report;
    AppendLine( report, "OpenTDU PC mod import\n" );
    AppendLine( report, "mod:  %s\n", modRoot.u8string().c_str() );
    AppendLine( report, "game: %s\n", baseRoot.u8string().c_str() );
    AppendLine( report, "pack: %s\n\n", outResult.PackId.c_str() );
    std::string contentReport;

    OTDU_LOG_ALWAYS( "Comparing '%s' with '%s'...\n",
                     modRoot.u8string().c_str(), baseRoot.u8string().c_str() );
    std::vector<ModFile> files;
    ClassifyFiles( modRoot, baseRoot, files );

    DatabaseImport database;
    const ReservedStringIDs reservedIDs = CollectInstalledStringIDs(
        settings.Game / kModsFolder, outResult.PackId );
    const std::filesystem::path dumpPath =
        settings.bDryRun ? std::filesystem::current_path() / "database"
                         : std::filesystem::path();
    if ( !BuildDatabase( files, baseRoot, reservedIDs, dumpPath, database,
                         contentReport, outResult.Error ) ) {
        return false;
    }

    std::vector<RadioStationImport> stations;
    BuildRadio( files, modRadioRoot, packName, stations, contentReport );

    std::vector<ModPackFile> packFiles;
    uint64_t packedSize = 0u;
    std::error_code errorCode;
    for ( const ModFile &file : files ) {
        if ( file.Kind == eFileKind::Packed ) {
            packFiles.push_back( { file.RelativePath, file.Path } );
            packedSize += std::filesystem::file_size( file.Path, errorCode );
        }
    }

    ReportFiles( files, report );
    report += contentReport;

    const std::string bankRequirement = MeasureBankRequirement( files, report );
    const std::string contentDesc = WriteContentDesc(
        packName, bankRequirement, stations, database.Actions );
    AppendLine( report, "\n%zu file(s) to pack (%s), contentdesc.xml is %s\n",
                packFiles.size(), FormatSize( packedSize ).c_str(),
                FormatSize( contentDesc.size() ).c_str() );

    const bool bInstall = settings.Output.empty();
    const std::filesystem::path modsFolder = settings.Game / kModsFolder;
    const std::filesystem::path finalPath =
        bInstall ? modsFolder / outResult.PackId : settings.Output;
    const std::filesystem::path workPath =
        bInstall ? modsFolder / ( outResult.PackId + ".partial" )
                 : settings.Output;
    outResult.PackPath = finalPath;

    if ( contentDesc.size() > kMaxContentDescSize ) {
        AppendLine( report, "contentdesc.xml is over the %zu byte limit\n",
                    kMaxContentDescSize );
    }

    if ( settings.bDryRun ) {
        outResult.ReportPath =
            std::filesystem::current_path() / kReportFileName;
        WriteFile( outResult.ReportPath, report.data(), report.size() );
        return true;
    }

    if ( contentDesc.size() > kMaxContentDescSize ) {
        return Fail( outResult,
                     "The database changes do not fit a contentdesc.xml" );
    }
    if ( packFiles.empty() && stations.empty() &&
         database.Actions.ReplacedRows.empty() ) {
        return Fail( outResult, "The mod changes nothing in this game" );
    }

    std::filesystem::create_directories( workPath, errorCode );
    const std::filesystem::space_info space =
        std::filesystem::space( workPath, errorCode );
    if ( !errorCode && space.available < packedSize + ( 512ull << 20 ) ) {
        return Fail( outResult, "Not enough disk space: the pack needs " +
                                    FormatSize( packedSize ) + ", " +
                                    FormatSize( space.available ) +
                                    " available" );
    }

    if ( bInstall ) {
        std::filesystem::remove_all( workPath, errorCode );
    }

    std::string error;
    if ( !packFiles.empty() &&
         !WriteModPack( packFiles, workPath, kPackVersion, error ) ) {
        return Fail( outResult, error );
    }
    if ( !WriteRadio( stations, modRadioRoot, baseRadioRoot, workPath, report,
                      error ) ) {
        return Fail( outResult, error );
    }
    if ( !WriteFile( workPath / kContentDescFileName, contentDesc.data(),
                     contentDesc.size() ) ) {
        return Fail( outResult, "Cannot write contentdesc.xml" );
    }

    outResult.ReportPath = finalPath / kReportFileName;
    WriteFile( workPath / kReportFileName, report.data(), report.size() );

    if ( !bInstall ) {
        return true;
    }

    std::filesystem::remove_all( finalPath, errorCode );
    std::filesystem::rename( workPath, finalPath, errorCode );
    if ( errorCode ) {
        return Fail( outResult, "Cannot replace '" + finalPath.u8string() +
                                    "' (is the game running?)" );
    }

    outResult.bInstalled = true;
    if ( !EnableModPack( modsFolder / kModsStateFileName, outResult.PackId ) ) {
        return Fail( outResult, "Installed, but could not enable it in "
                                "mods.ini: turn it on from the Mods menu" );
    }
    return true;
}
