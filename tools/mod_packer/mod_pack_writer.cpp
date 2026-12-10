#include "shared.h"
#include "mod_pack_writer.h"

#include "core/binary_helpers.h"
#include "core/logger.h"

#include "filesystem/file_map.h"

static constexpr uint32_t kBigFileAlignment = 2048u;
static constexpr char kMapMagic[5] = { 'M', 'A', 'P', '4', '\0' };

// FileDirectAccess seeks with a signed 32-bit offset: a bigfile must stay
// below 2 GiB
static constexpr uint64_t kMaxBigFileSize = 0x7f000000ull;

static constexpr const char *kPackFileStem = "CarPack";
static constexpr const char *kSidecarFileName = "files.txt";

struct PackEntry {
    std::string RelativePath;
    std::filesystem::path SourcePath;
    uint32_t CRC = 0u;
    uint32_t Offset = 0u;
    uint32_t SourceSize = 0u;
    uint32_t Size = 0u;
    uint32_t SizeWithPadding = 0u;
};

// GSFile::loadBank (banks, .ige, sounds, .2db boot files) allocates
// Size + 0x1a1 bytes but reads Size rounded up to the sector: past a loose
// file's end the read stops, inside a .big it overflows the buffer. Entries
// are declared with their zero padding, except text read through loadFile
// (sector margin, NUL-terminated at Size).
static bool IsSectorPaddedFile( const std::string &relativePath ) {
    static constexpr const char *kTextExtensions[] = { ".ini", ".xml", ".txt",
                                                       ".cfg", ".csv" };
    const std::string extension =
        std::filesystem::u8path( relativePath ).extension().string();
    for ( const char *pTextExtension : kTextExtensions ) {
        if ( StringCmpI( extension.c_str(), pTextExtension ) == 0 ) {
            return false;
        }
    }
    return true;
}

struct PackPart {
    std::vector<PackEntry> Entries;
    uint64_t BigFileSize = 0ull;
};

static std::string GetPartFileName( const uint32_t partIndex,
                                    const char *pExtension ) {
    std::string name = kPackFileStem;
    if ( partIndex != 0u ) {
        name += std::to_string( partIndex );
    }
    return name + pExtension;
}

static uint32_t RoundUpToAlignment( const uint32_t size ) {
    return ( size + kBigFileAlignment - 1u ) & ~( kBigFileAlignment - 1u );
}

static void WriteBigEndian32( std::vector<uint8_t> &output,
                              const uint32_t value ) {
    output.push_back( (uint8_t)( value >> 24 ) );
    output.push_back( (uint8_t)( value >> 16 ) );
    output.push_back( (uint8_t)( value >> 8 ) );
    output.push_back( (uint8_t)value );
}

static bool IsPackerOutput( const std::string &relativePath ) {
    if ( relativePath == kSidecarFileName ||
         relativePath == "contentdesc.xml" ) {
        return true;
    }

    const std::filesystem::path path( relativePath );
    const std::string stem = path.stem().string();
    const std::string extension = path.extension().string();
    if ( path.has_parent_path() ||
         ( extension != ".map" && extension != ".big" ) ||
         stem.compare( 0, strlen( kPackFileStem ), kPackFileStem ) != 0 ) {
        return false;
    }

    const std::string suffix = stem.substr( strlen( kPackFileStem ) );
    return std::all_of( suffix.begin(), suffix.end(), ::isdigit );
}

static bool CollectFolder( const std::filesystem::path &inputPath,
                           std::vector<ModPackFile> &outFiles ) {
    std::error_code errorCode;
    std::filesystem::recursive_directory_iterator it( inputPath, errorCode );
    if ( errorCode ) {
        OTDU_LOG_ALWAYS( "Cannot read '%s': %s\n", inputPath.string().c_str(),
                         errorCode.message().c_str() );
        return false;
    }

    const std::filesystem::recursive_directory_iterator end;
    for ( ; it != end; it.increment( errorCode ) ) {
        if ( errorCode ) {
            OTDU_LOG_ALWAYS( "Cannot walk '%s': %s\n",
                             inputPath.string().c_str(),
                             errorCode.message().c_str() );
            return false;
        }

        if ( !it->is_regular_file( errorCode ) || errorCode ) {
            continue;
        }

        // Skip hidden files
        if ( it->path().filename().string().rfind( '.', 0 ) == 0 ) {
            continue;
        }

        const std::string relativePath =
            std::filesystem::relative( it->path(), inputPath ).generic_string();
        if ( IsPackerOutput( relativePath ) ) {
            OTDU_LOG_ALWAYS( "  skipping '%s' (packer output)\n",
                             relativePath.c_str() );
            continue;
        }

        outFiles.push_back( { relativePath, it->path() } );
    }

    return true;
}

static bool CollectEntries( const std::vector<ModPackFile> &files,
                            FileMap &hasher,
                            std::vector<PackEntry> &outEntries ) {
    std::error_code errorCode;
    for ( const ModPackFile &file : files ) {
        const uintmax_t fileSize =
            std::filesystem::file_size( file.SourcePath, errorCode );
        if ( errorCode ) {
            OTDU_LOG_ALWAYS( "Cannot size '%s': %s\n",
                             file.SourcePath.string().c_str(),
                             errorCode.message().c_str() );
            return false;
        }

        if ( fileSize + kBigFileAlignment > kMaxBigFileSize ) {
            OTDU_LOG_ALWAYS( "'%s' is larger than a bigfile can hold\n",
                             file.RelativePath.c_str() );
            return false;
        }

        PackEntry entry;
        entry.RelativePath = file.RelativePath;
        entry.SourcePath = file.SourcePath;
        entry.CRC = hasher.hashFilename( file.RelativePath.c_str() );
        entry.SourceSize = (uint32_t)fileSize;
        entry.SizeWithPadding = RoundUpToAlignment( entry.SourceSize );
        entry.Size = IsSectorPaddedFile( file.RelativePath )
                         ? entry.SizeWithPadding
                         : entry.SourceSize;

        outEntries.push_back( entry );
    }

    return true;
}

static bool SortAndCheckForCollisions( std::vector<PackEntry> &entries ) {
    std::sort( entries.begin(), entries.end(),
               []( const PackEntry &lhs, const PackEntry &rhs ) {
                   return lhs.CRC < rhs.CRC;
               } );

    bool bCollided = false;
    for ( size_t i = 1u; i < entries.size(); i++ ) {
        if ( entries[i].CRC != entries[i - 1u].CRC ) {
            continue;
        }

        bCollided = true;
        OTDU_LOG_ALWAYS( "'%s' and '%s' both hash to %08x -- the game could "
                         "only ever serve one of them\n",
                         entries[i - 1u].RelativePath.c_str(),
                         entries[i].RelativePath.c_str(), entries[i].CRC );
    }

    return !bCollided;
}

// Entries are CRC sorted: cutting the list keeps every part's map sorted
static std::vector<PackPart> SplitIntoParts( std::vector<PackEntry> &entries ) {
    std::vector<PackPart> parts( 1u );
    for ( PackEntry &entry : entries ) {
        PackPart *pPart = &parts.back();
        if ( !pPart->Entries.empty() &&
             pPart->BigFileSize + entry.SizeWithPadding > kMaxBigFileSize ) {
            parts.emplace_back();
            pPart = &parts.back();
        }

        entry.Offset = (uint32_t)pPart->BigFileSize;
        pPart->BigFileSize += entry.SizeWithPadding;
        pPart->Entries.push_back( entry );
    }
    return parts;
}

static bool WriteBigFile( const std::filesystem::path &bigFilePath,
                          const PackPart &part ) {
    std::ofstream bigFile( bigFilePath, std::ios::binary | std::ios::trunc );
    if ( !bigFile.is_open() ) {
        OTDU_LOG_ALWAYS( "Cannot write '%s'\n", bigFilePath.string().c_str() );
        return false;
    }

    std::vector<char> padding( kBigFileAlignment, '\0' );
    std::vector<char> content;

    for ( const PackEntry &entry : part.Entries ) {
        std::ifstream sourceFile( entry.SourcePath, std::ios::binary );
        if ( !sourceFile.is_open() ) {
            OTDU_LOG_ALWAYS( "Cannot read '%s'\n",
                             entry.SourcePath.string().c_str() );
            return false;
        }

        content.resize( entry.SourceSize );
        if ( entry.SourceSize != 0u ) {
            sourceFile.read( content.data(),
                             (std::streamsize)entry.SourceSize );
            if ( sourceFile.gcount() != (std::streamsize)entry.SourceSize ) {
                OTDU_LOG_ALWAYS( "'%s' changed size while being packed\n",
                                 entry.RelativePath.c_str() );
                return false;
            }
            bigFile.write( content.data(), (std::streamsize)entry.SourceSize );
        }

        const uint32_t padSize = entry.SizeWithPadding - entry.SourceSize;
        if ( padSize != 0u ) {
            bigFile.write( padding.data(), (std::streamsize)padSize );
        }

        OTDU_LOG_ALWAYS( "  %-52s crc=%08x off=%-10u size=%u\n",
                         entry.RelativePath.c_str(), entry.CRC, entry.Offset,
                         entry.Size );
    }

    return bool( bigFile );
}

static bool WriteMapFile( const std::filesystem::path &mapFilePath,
                          const uint32_t version,
                          const PackPart &part,
                          std::vector<uint8_t> &outMapContent ) {
    outMapContent.clear();
    outMapContent.insert( outMapContent.end(), kMapMagic,
                          kMapMagic + sizeof( kMapMagic ) );

    for ( const PackEntry &entry : part.Entries ) {
        WriteBigEndian32( outMapContent, entry.CRC );
        WriteBigEndian32( outMapContent, entry.SizeWithPadding );
        WriteBigEndian32( outMapContent, entry.Offset );
        WriteBigEndian32( outMapContent, entry.Size );
        WriteBigEndian32( outMapContent, version );

        outMapContent.push_back( 0u );
        outMapContent.push_back( 0u );
        outMapContent.push_back( 0u );
        outMapContent.push_back( 0u );
    }

    std::ofstream mapFile( mapFilePath, std::ios::binary | std::ios::trunc );
    if ( !mapFile.is_open() ) {
        OTDU_LOG_ALWAYS( "Cannot write '%s'\n", mapFilePath.string().c_str() );
        return false;
    }

    mapFile.write( (const char *)outMapContent.data(),
                   (std::streamsize)outMapContent.size() );

    return bool( mapFile );
}

// One line per map record, parts in order (see ModManager CollectPackPaths)
static bool WriteSidecar( const std::filesystem::path &sidecarPath,
                          const std::vector<PackPart> &parts ) {
    std::ofstream sidecarFile( sidecarPath, std::ios::trunc );
    if ( !sidecarFile.is_open() ) {
        OTDU_LOG_ALWAYS( "Cannot write '%s'\n", sidecarPath.string().c_str() );
        return false;
    }

    for ( const PackPart &part : parts ) {
        for ( const PackEntry &entry : part.Entries ) {
            sidecarFile << entry.RelativePath << "\n";
        }
    }

    return bool( sidecarFile );
}

static bool VerifyPart( const uint32_t version,
                        const std::vector<uint8_t> &mapContent,
                        const PackPart &part ) {
    void *pMapCopy = TestDrive::AllocAligned( mapContent.size() );
    if ( pMapCopy == nullptr ) {
        OTDU_LOG_ALWAYS( "Out of memory verifying the pack\n" );
        return false;
    }

    memcpy( pMapCopy, mapContent.data(), mapContent.size() );

    FileMap filemap;
    filemap.initializeCRCLUT();
    if ( !filemap.initFromMem( pMapCopy, (uint32_t)mapContent.size() ) ) {
        OTDU_LOG_ALWAYS( "The map that was just written does not load\n" );
        return false;
    }

    filemap.setHeaderToSkip( "EURO/BNK/" );

    bool bValid = true;
    for ( const PackEntry &entry : part.Entries ) {
        const std::string fullPath = "EURO/BNK/" + entry.RelativePath;

        FileMapEntry *pFound = filemap.findEntry( fullPath.c_str() );
        if ( pFound == nullptr ) {
            OTDU_LOG_ALWAYS( "'%s' is in the pack but does not resolve\n",
                             entry.RelativePath.c_str() );
            bValid = false;
            continue;
        }

        if ( pFound->CRC != entry.CRC || pFound->Size != entry.Size ||
             pFound->Offset != entry.Offset || pFound->Version != version ) {
            OTDU_LOG_ALWAYS( "'%s' reads back wrong (crc %08x/%08x, size "
                             "%u/%u, offset %u/%u, version %u/%u)\n",
                             entry.RelativePath.c_str(), pFound->CRC, entry.CRC,
                             pFound->Size, entry.Size, pFound->Offset,
                             entry.Offset, pFound->Version, version );
            bValid = false;
            continue;
        }

        const uint64_t readEnd =
            (uint64_t)pFound->Offset + RoundUpToAlignment( pFound->Size );
        if ( readEnd > part.BigFileSize ) {
            OTDU_LOG_ALWAYS( "'%s' would be read past the end of the bigfile "
                             "(%llu > %llu)\n",
                             entry.RelativePath.c_str(),
                             (unsigned long long)readEnd,
                             (unsigned long long)part.BigFileSize );
            bValid = false;
        }
    }

    return bValid;
}

// A previous, larger pack may have left parts this one does not have
static void RemoveStaleParts( const std::filesystem::path &outputPath,
                              uint32_t firstStalePart ) {
    std::error_code errorCode;
    for ( ;; firstStalePart++ ) {
        const bool bRemovedMap = std::filesystem::remove(
            outputPath / GetPartFileName( firstStalePart, ".map" ), errorCode );
        const bool bRemovedBig = std::filesystem::remove(
            outputPath / GetPartFileName( firstStalePart, ".big" ), errorCode );
        if ( !bRemovedMap && !bRemovedBig ) {
            break;
        }
    }
}

bool WriteModPack( const std::vector<ModPackFile> &files,
                   const std::filesystem::path &outputPath,
                   const uint32_t version,
                   std::string &outError ) {
    std::error_code errorCode;
    std::filesystem::create_directories( outputPath, errorCode );
    if ( !std::filesystem::is_directory( outputPath, errorCode ) ) {
        outError = "Cannot write into '" + outputPath.string() + "'";
        return false;
    }

    FileMap hasher;
    hasher.initializeCRCLUT();

    std::vector<PackEntry> entries;
    if ( !CollectEntries( files, hasher, entries ) ) {
        outError = "Cannot list the files to pack";
        return false;
    }

    if ( entries.empty() ) {
        outError = "There are no files to pack";
        return false;
    }

    if ( !SortAndCheckForCollisions( entries ) ) {
        outError = "Two files share a name hash";
        return false;
    }

    const std::vector<PackPart> parts = SplitIntoParts( entries );

    size_t mapSize = 0u;
    for ( uint32_t i = 0u; i < (uint32_t)parts.size(); i++ ) {
        const PackPart &part = parts[i];
        const std::string bigFileName = GetPartFileName( i, ".big" );
        const std::string mapFileName = GetPartFileName( i, ".map" );

        if ( !WriteBigFile( outputPath / bigFileName, part ) ) {
            outError = "Cannot write " + bigFileName;
            return false;
        }

        std::vector<uint8_t> mapContent;
        if ( !WriteMapFile( outputPath / mapFileName, version, part,
                            mapContent ) ) {
            outError = "Cannot write " + mapFileName;
            return false;
        }

        if ( !VerifyPart( version, mapContent, part ) ) {
            outError = mapFileName + " did not verify";
            return false;
        }

        mapSize += mapContent.size();
        OTDU_LOG_ALWAYS(
            "Part %u: %s is %llu bytes, %zu file(s)\n", i, bigFileName.c_str(),
            (unsigned long long)part.BigFileSize, part.Entries.size() );
    }

    RemoveStaleParts( outputPath, (uint32_t)parts.size() );

    if ( !WriteSidecar( outputPath / kSidecarFileName, parts ) ) {
        outError = std::string( "Cannot write " ) + kSidecarFileName;
        return false;
    }

    OTDU_LOG_ALWAYS( "Packed and verified %zu file(s) in %zu part(s), %zu "
                     "bytes of map.\n",
                     entries.size(), parts.size(), mapSize );
    return true;
}

bool WriteModPack( const std::filesystem::path &inputPath,
                   const std::filesystem::path &outputPath,
                   const uint32_t version,
                   std::string &outError ) {
    std::error_code errorCode;
    if ( !std::filesystem::is_directory( inputPath, errorCode ) ) {
        outError = "'" + inputPath.string() + "' is not a folder";
        return false;
    }

    OTDU_LOG_ALWAYS( "Packing '%s' -> '%s' (version %u)\n",
                     inputPath.string().c_str(), outputPath.string().c_str(),
                     version );

    std::vector<ModPackFile> files;
    if ( !CollectFolder( inputPath, files ) ) {
        outError = "Cannot list the files to pack";
        return false;
    }

    if ( files.empty() ) {
        outError = "'" + inputPath.string() + "' holds no files to pack";
        return false;
    }

    return WriteModPack( files, outputPath, version, outError );
}

static std::string Trim( const std::string &text ) {
    const size_t first = text.find_first_not_of( " \t\r" );
    const size_t last = text.find_last_not_of( " \t\r" );
    return first == std::string::npos ? std::string()
                                      : text.substr( first, last - first + 1 );
}

bool EnableModPack( const std::filesystem::path &statePath,
                    const std::string &packId ) {
    std::vector<std::string> lines;
    {
        std::ifstream stream( statePath );
        std::string line;
        while ( std::getline( stream, line ) ) {
            lines.push_back( line );
        }
    }
    if ( lines.empty() ) {
        lines.push_back(
            "; OpenTDU mod manager state. One section per folder in Mods/." );
        lines.push_back(
            "; A pack that is not listed here is off until you turn it on." );
    }

    const std::string header = "[" + packId + "]";
    const std::string enabled = "Enabled = 1";
    auto section = std::find_if(
        lines.begin(), lines.end(),
        [&]( const std::string &line ) { return Trim( line ) == header; } );
    if ( section == lines.end() ) {
        lines.push_back( "" );
        lines.push_back( header );
        lines.push_back( enabled );
    } else {
        auto it = section + 1;
        for ( ; it != lines.end() && Trim( *it ).rfind( "[", 0 ) != 0; ++it ) {
            if ( Trim( *it ).rfind( "Enabled", 0 ) == 0 ) {
                *it = enabled;
                break;
            }
        }
        if ( it == lines.end() || Trim( *it ).rfind( "[", 0 ) == 0 ) {
            lines.insert( section + 1, enabled );
        }
    }

    std::ofstream stream( statePath, std::ios::trunc );
    for ( const std::string &line : lines ) {
        stream << line << "\n";
    }
    return bool( stream );
}
