#include "shared.h"
#include "stfs_package.h"

#include "big_endian.h"

static constexpr uint32_t kStfsBlockSize = 0x1000u;
static constexpr uint32_t kDataBlocksPerHashTable = 0xaau;
static constexpr uint32_t kDataBlocksPerLevel1Table = 0x70e4u;
static constexpr uint32_t kFileEntrySize = 0x40u;
static constexpr uint32_t kFileEntriesPerBlock =
    kStfsBlockSize / kFileEntrySize;

static constexpr uint32_t kOffsetHeaderSize = 0x340u;
static constexpr uint32_t kOffsetContentType = 0x344u;
static constexpr uint32_t kOffsetTitleID = 0x360u;
static constexpr uint32_t kOffsetBlockSeparation = 0x37bu;
static constexpr uint32_t kOffsetFileTableBlockCount = 0x37cu;
static constexpr uint32_t kOffsetFileTableBlock = 0x37eu;
static constexpr uint32_t kOffsetDisplayName = 0x411u;
static constexpr uint32_t kDisplayNameMaxChars = 0x80u;

static uint32_t ReadLE24( const uint8_t *pData ) {
    return uint32_t( pData[0] ) | ( uint32_t( pData[1] ) << 8 ) |
           ( uint32_t( pData[2] ) << 16 );
}

static constexpr uint32_t kMinPackageSize = 0xb000u;

static bool HasStfsMagic( const uint8_t *pHeader ) {
    return memcmp( pHeader, "LIVE", 4 ) == 0 ||
           memcmp( pHeader, "PIRS", 4 ) == 0 ||
           memcmp( pHeader, "CON ", 4 ) == 0;
}

static std::string ReadDisplayName( const uint8_t *pHeader ) {
    std::string displayName;
    for ( uint32_t i = 0; i < kDisplayNameMaxChars; i++ ) {
        const uint16_t character =
            ReadBE16( pHeader + kOffsetDisplayName + i * 2u );
        if ( character == 0u ) {
            break;
        }
        displayName += ( character < 0x80u ) ? char( character ) : '?';
    }
    return displayName;
}

bool StfsPackage::Probe( const std::filesystem::path &path,
                         StfsPackageInfo &outInfo ) {
    static constexpr size_t kProbeSize =
        kOffsetDisplayName + kDisplayNameMaxChars * 2u;

    std::error_code errorCode;
    const uintmax_t size = std::filesystem::file_size( path, errorCode );
    if ( errorCode || size < kMinPackageSize ) {
        return false;
    }

    std::ifstream stream( path, std::ios::binary );
    uint8_t header[kProbeSize];
    if ( !stream.read( (char *)header, kProbeSize ) ||
         !HasStfsMagic( header ) ) {
        return false;
    }

    outInfo.DisplayName = ReadDisplayName( header );
    outInfo.TitleID = ReadBE32( header + kOffsetTitleID );
    outInfo.ContentType = ReadBE32( header + kOffsetContentType );
    outInfo.Size = size;
    return true;
}

bool StfsPackage::open( const std::filesystem::path &path ) {
    std::ifstream stream( path, std::ios::binary );
    if ( !stream.is_open() ) {
        OTDU_LOG_ALWAYS( "Cannot open '%s'\n", path.string().c_str() );
        return false;
    }

    content.assign( std::istreambuf_iterator<char>( stream ),
                    std::istreambuf_iterator<char>() );
    if ( content.size() < kMinPackageSize ) {
        OTDU_LOG_ALWAYS( "'%s' is too small to be an STFS package\n",
                         path.string().c_str() );
        return false;
    }

    if ( !HasStfsMagic( content.data() ) ) {
        OTDU_LOG_ALWAYS( "'%s' is not an STFS package (no LIVE/PIRS/CON "
                         "magic)\n",
                         path.string().c_str() );
        return false;
    }

    const uint8_t *pHeader = content.data();
    const uint32_t headerSize = ReadBE32( pHeader + kOffsetHeaderSize );
    contentType = ReadBE32( pHeader + kOffsetContentType );
    titleID = ReadBE32( pHeader + kOffsetTitleID );

    // Read-only packages (block separation bit set) carry one hash table per
    // level; writable ones carry two, which doubles every table step.
    firstHashTableOffset =
        ( headerSize + kStfsBlockSize - 1u ) & ~( kStfsBlockSize - 1u );
    blockShift = ( pHeader[kOffsetBlockSeparation] & 1u ) ? 0u : 1u;

    displayName = ReadDisplayName( pHeader );

    const uint32_t fileTableBlockCount =
        uint32_t( pHeader[kOffsetFileTableBlockCount] ) |
        ( uint32_t( pHeader[kOffsetFileTableBlockCount + 1] ) << 8 );
    const uint32_t fileTableBlock = ReadLE24( pHeader + kOffsetFileTableBlock );

    struct RawEntry {
        StfsFile File;
        int32_t Parent = -1;
        bool bUsed = false;
    };
    std::vector<RawEntry> rawEntries( fileTableBlockCount *
                                      kFileEntriesPerBlock );

    for ( uint32_t block = 0; block < fileTableBlockCount; block++ ) {
        const uint64_t blockOffset = blockToOffset( fileTableBlock + block );
        if ( blockOffset + kStfsBlockSize > content.size() ) {
            OTDU_LOG_ALWAYS( "STFS file table block %u is out of bounds\n",
                             fileTableBlock + block );
            return false;
        }

        for ( uint32_t i = 0; i < kFileEntriesPerBlock; i++ ) {
            const uint8_t *pEntry =
                content.data() + blockOffset + i * kFileEntrySize;
            if ( pEntry[0] == 0u ) {
                continue;
            }

            RawEntry &raw = rawEntries[block * kFileEntriesPerBlock + i];
            const uint8_t flags = pEntry[0x28];
            const uint32_t nameLength =
                std::min<uint32_t>( flags & 0x3fu, 0x28u );

            raw.bUsed = true;
            raw.File.Path.assign( (const char *)pEntry, nameLength );
            raw.File.bConsecutive = ( flags & 0x40u ) != 0u;
            raw.File.bDirectory = ( flags & 0x80u ) != 0u;
            raw.File.NumBlocks = ReadLE24( pEntry + 0x29 );
            raw.File.StartBlock = ReadLE24( pEntry + 0x2f );
            raw.Parent = int16_t( ReadBE16( pEntry + 0x32 ) );
            raw.File.Size = ReadBE32( pEntry + 0x34 );
        }
    }

    for ( size_t i = 0; i < rawEntries.size(); i++ ) {
        if ( !rawEntries[i].bUsed ) {
            continue;
        }

        StfsFile file = rawEntries[i].File;
        int32_t parent = rawEntries[i].Parent;
        for ( uint32_t depth = 0; parent != -1; depth++ ) {
            if ( parent < 0 || size_t( parent ) >= rawEntries.size() ||
                 !rawEntries[parent].bUsed || depth > 64u ) {
                OTDU_LOG_ALWAYS( "STFS entry '%s' has a broken parent chain\n",
                                 file.Path.c_str() );
                return false;
            }
            file.Path = rawEntries[parent].File.Path + "/" + file.Path;
            parent = rawEntries[parent].Parent;
        }

        files.push_back( file );
    }

    return true;
}

uint64_t StfsPackage::blockToOffset( const uint32_t block ) const {
    // Every 0xAA data blocks are preceded by a level 0 hash table, every
    // 0x70E4 by a level 1 table, and past that by the level 2 table.
    uint64_t physicalBlock =
        block + ( uint64_t( ( block + kDataBlocksPerHashTable ) /
                            kDataBlocksPerHashTable )
                  << blockShift );
    if ( block >= kDataBlocksPerHashTable ) {
        physicalBlock += uint64_t( ( block + kDataBlocksPerLevel1Table ) /
                                   kDataBlocksPerLevel1Table )
                         << blockShift;
        if ( block >= kDataBlocksPerLevel1Table ) {
            physicalBlock += 1ull << blockShift;
        }
    }

    return firstHashTableOffset + physicalBlock * kStfsBlockSize;
}

bool StfsPackage::readFile( const StfsFile &file,
                            std::vector<uint8_t> &outContent,
                            std::string &outError ) const {
    outContent.clear();
    if ( file.bDirectory ) {
        outError = "is a directory";
        return false;
    }

    // Marketplace packages are built in one pass, so their files are always
    // consecutive. Fragmented files would need the hash table block chain.
    if ( !file.bConsecutive ) {
        outError = "is fragmented (non-consecutive blocks are not supported)";
        return false;
    }

    outContent.reserve( file.Size );
    uint32_t remaining = file.Size;
    for ( uint32_t i = 0; i < file.NumBlocks && remaining != 0u; i++ ) {
        const uint64_t offset = blockToOffset( file.StartBlock + i );
        const uint32_t chunk = std::min( remaining, kStfsBlockSize );
        if ( offset + chunk > content.size() ) {
            outError = "points past the end of the package";
            return false;
        }

        outContent.insert( outContent.end(), content.begin() + offset,
                           content.begin() + offset + chunk );
        remaining -= chunk;
    }

    if ( remaining != 0u ) {
        outError = "is larger than its block allocation";
        return false;
    }

    return true;
}
