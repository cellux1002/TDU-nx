#include "shared.h"
#include "bank_writer.h"

#include "bank.h"
#include "core/binary_helpers.h"
#include "core/hash/crc32.h"

static constexpr size_t kHeaderOffset = 8; // past {u32 size, u32 CRC}
static constexpr size_t kSectionHeaderSize = 8;
static constexpr uint32_t kBankMagic = 0x42414e4b; // KNAB
static constexpr uint32_t kBankFileAlignment = 0x800;

// Vanilla padding
static constexpr char kPaddingPhrase[] =
    "STNICC2000 RULEZPADDING DATAS...-ORIC AND ATARI--COOL  MACHINES-";
static constexpr size_t kPaddingBlockSize = 4 * 64 + 1;
static_assert( sizeof( kPaddingPhrase ) == 64 + 1 );

static void PadTo( std::vector<uint8_t> &bank, const size_t size ) {
    const size_t start = bank.size();
    bank.resize( size );
    for ( size_t i = start; i < size; i++ ) {
        const size_t blockOffset = ( i - start ) % kPaddingBlockSize;
        bank[i] = ( blockOffset == kPaddingBlockSize - 1 )
                      ? 0
                      : uint8_t( kPaddingPhrase[blockOffset % 64] );
    }
}

// Same as CaclulateBankCRC (bank.cpp): CRC32 without the final inversion
static uint32_t CalculateBankCRC( const uint8_t *pData, const size_t size ) {
    return ~TestDriveCRC32Unfolded( pData, size );
}

static bool ReadBankHeader( const std::vector<uint8_t> &bank,
                            BankHeader &outHeader ) {
    if ( bank.size() < kHeaderOffset + sizeof( BankHeader ) ) {
        return false;
    }
    std::memcpy( &outHeader, bank.data() + kHeaderOffset,
                 sizeof( BankHeader ) );
    return Read<uint32_t>( outHeader.Magic ) == kBankMagic;
}

static bool ReadEntryTable( const std::vector<uint8_t> &bank,
                            const BankHeader &header,
                            std::vector<BankSection> &outTable ) {
    const size_t tableOffset =
        size_t( header.SectionOffsetTable ) + kSectionHeaderSize;
    const size_t tableSize =
        ( size_t( header.NumEntries ) + 1 ) * sizeof( BankSection );
    if ( header.NumEntries < 0 || tableOffset + tableSize > bank.size() ) {
        return false;
    }

    outTable.resize( header.NumEntries + 1 );
    std::memcpy( outTable.data(), bank.data() + tableOffset, tableSize );
    return true;
}

static constexpr int32_t kWriterSectionAlignment = 4;
static constexpr int32_t kWriterDataAlignment = 0x10;
static constexpr size_t kMaxDirectoryNameLength = 0x17e;

// Directory tree node: a folder (EntryIndex -1) or a file
struct BankDirectoryNode {
    std::string Name;
    int32_t EntryIndex = -1;
    std::vector<BankDirectoryNode> Children;
};

// Folders, then the extension as a folder, then the file name (the layout
// GetResourceIndexInBank matches a query against)
static bool SplitBankPath( const std::string &path,
                           std::vector<std::string> &outComponents,
                           std::string &outError ) {
    outComponents.clear();
    size_t start = 0;
    while ( start <= path.size() ) {
        size_t end = path.find( '\\', start );
        if ( end == std::string::npos ) {
            end = path.size();
        }
        outComponents.push_back( path.substr( start, end - start ) );
        start = end + 1;
    }

    std::string fileName = outComponents.back();
    outComponents.pop_back();
    const size_t dot = fileName.find( '.' );
    if ( dot == 0 || dot == std::string::npos || dot + 1 == fileName.size() ) {
        outError = "'" + path + "' has no file extension";
        return false;
    }
    outComponents.push_back( fileName.substr( dot ) );
    outComponents.push_back( fileName.substr( 0, dot ) );

    for ( size_t i = 0; i < outComponents.size(); i++ ) {
        const std::string &component = outComponents[i];
        const bool bExtension = ( i + 2 == outComponents.size() );
        if ( component.empty() || component.size() > kMaxDirectoryNameLength ||
             ( !bExtension && component.find( '.' ) != std::string::npos ) ) {
            outError = "'" + path + "' is not a valid bank path";
            return false;
        }
    }
    return true;
}

static bool InsertDirectoryEntry( BankDirectoryNode &root,
                                  const std::string &path,
                                  const int32_t entryIndex,
                                  std::string &outError ) {
    std::vector<std::string> components;
    if ( !SplitBankPath( path, components, outError ) ) {
        return false;
    }

    BankDirectoryNode *pNode = &root;
    for ( size_t i = 0; i < components.size(); i++ ) {
        const bool bFile = ( i + 1 == components.size() );
        auto it =
            std::find_if( pNode->Children.begin(), pNode->Children.end(),
                          [&]( const BankDirectoryNode &child ) {
                              return StringCmpI( child.Name.c_str(),
                                                 components[i].c_str() ) == 0;
                          } );
        if ( it != pNode->Children.end() && ( bFile || it->EntryIndex >= 0 ) ) {
            outError = "'" + path + "' collides with another entry";
            return false;
        }
        if ( it == pNode->Children.end() ) {
            BankDirectoryNode child;
            child.Name = components[i];
            child.EntryIndex = bFile ? entryIndex : -1;
            pNode->Children.push_back( std::move( child ) );
            it = pNode->Children.end() - 1;
        }
        pNode = &*it;
    }
    return true;
}

// Folder: {-length, varint child count, name, children}; file: {length,
// name}. Lengths past one byte use an escape byte (0x80 for folders, 0x7f for
// files) followed by the remainder
static void EncodeDirectoryNode( const BankDirectoryNode &node,
                                 std::vector<uint8_t> &out,
                                 std::vector<int32_t> &outFileOrder ) {
    const size_t length = node.Name.size();
    if ( node.EntryIndex < 0 ) {
        if ( length < 0x80 ) {
            out.push_back( uint8_t( -int32_t( length ) ) );
        } else {
            out.push_back( 0x80 );
            out.push_back( uint8_t( length - 0x80 ) );
        }
        size_t count = node.Children.size();
        do {
            const uint8_t bits = uint8_t( count & 0x7f );
            count >>= 7;
            out.push_back( count != 0 ? uint8_t( bits | 0x80 ) : bits );
        } while ( count != 0 );
        out.insert( out.end(), node.Name.begin(), node.Name.end() );
        for ( const BankDirectoryNode &child : node.Children ) {
            EncodeDirectoryNode( child, out, outFileOrder );
        }
    } else {
        if ( length < 0x7f ) {
            out.push_back( uint8_t( length ) );
        } else {
            out.push_back( 0x7f );
            out.push_back( uint8_t( length - 0x7f ) );
        }
        out.insert( out.end(), node.Name.begin(), node.Name.end() );
        outFileOrder.push_back( node.EntryIndex );
    }
}

// Section = {u32 size, u32 CRC, payload}; returns the section's offset
static int32_t AppendSection( std::vector<uint8_t> &bank,
                              const std::vector<uint8_t> &payload ) {
    PadTo( bank, Align( bank.size(), size_t( kWriterSectionAlignment ) ) );
    const int32_t offset = int32_t( bank.size() );
    Append<uint32_t>( bank, uint32_t( payload.size() ) );
    Append<uint32_t>( bank,
                      CalculateBankCRC( payload.data(), payload.size() ) );
    bank.insert( bank.end(), payload.begin(), payload.end() );
    return offset;
}

bool WriteBank( const std::vector<BankWriterEntry> &entries,
                std::vector<uint8_t> &outBank,
                std::string &outError ) {
    const size_t numEntries = entries.size();
    if ( numEntries == 0 ) {
        outError = "a bank needs at least one entry";
        return false;
    }

    BankDirectoryNode root;
    for ( size_t i = 0; i < numEntries; i++ ) {
        if ( !InsertDirectoryEntry( root, entries[i].Path, int32_t( i ),
                                    outError ) ) {
            return false;
        }
    }
    std::vector<uint8_t> directory;
    std::vector<int32_t> fileOrder;
    for ( const BankDirectoryNode &node : root.Children ) {
        EncodeDirectoryNode( node, directory, fileOrder );
    }
    directory.push_back( 0 );

    // Directory file order -> entry index, as narrow as the entry count allows
    std::vector<uint8_t> indexes;
    for ( const int32_t entryIndex : fileOrder ) {
        if ( numEntries < 0x100 ) {
            Append<uint8_t>( indexes, uint8_t( entryIndex ) );
        } else if ( numEntries < 0x10000 ) {
            Append<uint16_t>( indexes, uint16_t( entryIndex ) );
        } else {
            Append<uint32_t>( indexes, uint32_t( entryIndex ) );
        }
    }

    // Type maps to the entry SubType, TypeUnknown to its Type (see
    // BankInstance::getEntry)
    std::vector<uint8_t> types;
    for ( const BankWriterEntry &entry : entries ) {
        Append<int16_t>( types, int16_t( entry.SubType ) );
        Append<int16_t>( types, int16_t( entry.Type ) );
    }

    std::vector<BankSection> table( numEntries + 1, BankSection{} );
    std::vector<uint8_t> tablePayload( table.size() * sizeof( BankSection ) );

    BankHeader header{};
    Write<uint32_t>( header.Magic, 0, kBankMagic );
    header.SectionAlignment = kWriterSectionAlignment;
    header.DataAlignment = kWriterDataAlignment;
    header.NumEntries = int32_t( numEntries );

    outBank.assign( kHeaderOffset + sizeof( BankHeader ), 0 );
    header.SectionOffsetTable = AppendSection( outBank, tablePayload );
    header.SectionOffsetTypes = AppendSection( outBank, types );
    header.SectionOffsetDirectory = AppendSection( outBank, directory );
    header.SectionOffsetIndexes = AppendSection( outBank, indexes );

    PadTo( outBank, Align( outBank.size(), size_t( kWriterDataAlignment ) ) );
    header.SectionOffsetData = uint32_t( outBank.size() );
    for ( size_t i = 0; i < numEntries; i++ ) {
        const std::vector<uint8_t> &content = entries[i].Content;
        PadTo( outBank,
               Align( outBank.size(), size_t( kWriterDataAlignment ) ) );
        table[i].Offset = int32_t( outBank.size() );
        table[i].Size = int32_t( content.size() );
        table[i].CRC =
            int32_t( CalculateBankCRC( content.data(), content.size() ) );
        outBank.insert( outBank.end(), content.begin(), content.end() );
    }
    table[numEntries].Offset = int32_t( outBank.size() );

    const size_t dataEnd =
        Align( outBank.size(), size_t( kWriterDataAlignment ) );
    header.SizeWithoutPadding = int32_t( dataEnd - header.SectionOffsetData );
    PadTo( outBank, Align( dataEnd, size_t( kBankFileAlignment ) ) );
    header.Size = int32_t( outBank.size() );

    const size_t tableOffset =
        size_t( header.SectionOffsetTable ) + kSectionHeaderSize;
    std::memcpy( outBank.data() + tableOffset, table.data(),
                 tablePayload.size() );
    Write<uint32_t>(
        outBank.data(), uint32_t( header.SectionOffsetTable + 4 ),
        CalculateBankCRC( outBank.data() + tableOffset, tablePayload.size() ) );

    std::memcpy( outBank.data() + kHeaderOffset, &header,
                 sizeof( BankHeader ) );
    Write<uint32_t>( outBank.data(), 0, uint32_t( sizeof( BankHeader ) ) );
    Write<uint32_t>( outBank.data(), 4,
                     CalculateBankCRC( outBank.data() + kHeaderOffset,
                                       sizeof( BankHeader ) ) );
    return true;
}

int32_t FindBankEntryByMagic( const std::vector<uint8_t> &bank,
                              const uint32_t magic ) {
    BankHeader header;
    std::vector<BankSection> table;
    if ( !ReadBankHeader( bank, header ) ||
         !ReadEntryTable( bank, header, table ) ) {
        return -1;
    }

    for ( int32_t i = 0; i < header.NumEntries; i++ ) {
        const BankSection &entry = table[i];
        if ( entry.Offset >= 0 && entry.Size >= 4 &&
             size_t( entry.Offset ) + entry.Size <= bank.size() &&
             Read<uint32_t>( bank.data(), entry.Offset ) == magic ) {
            return i;
        }
    }
    return -1;
}

bool ReplaceBankEntry( const std::vector<uint8_t> &bank,
                       const int32_t entryIndex,
                       const std::vector<uint8_t> &content,
                       std::vector<uint8_t> &outBank,
                       std::string &outError ) {
    BankHeader header;
    std::vector<BankSection> table;
    if ( !ReadBankHeader( bank, header ) ||
         !ReadEntryTable( bank, header, table ) ) {
        outError = "not a bank";
        return false;
    }
    if ( entryIndex < 0 || entryIndex >= header.NumEntries ) {
        outError = "entry index out of range";
        return false;
    }

    const size_t dataOffset = header.SectionOffsetData;
    if ( dataOffset > bank.size() || header.DataAlignment <= 0 ) {
        outError = "bad data section";
        return false;
    }

    size_t previousEnd = dataOffset;
    for ( int32_t i = 0; i < header.NumEntries; i++ ) {
        const BankSection &entry = table[i];
        if ( entry.Offset < 0 || size_t( entry.Offset ) < previousEnd ||
             size_t( entry.Offset ) + entry.Size > bank.size() ) {
            outError = "entries are not stored in table order";
            return false;
        }
        previousEnd = size_t( entry.Offset ) + entry.Size;
    }

    // The sentinel entry sits either at the end of the last entry or at the
    // next aligned offset depending on the bank; keep the source's choice
    const bool bAlignedSentinel =
        size_t( table[header.NumEntries].Offset ) != previousEnd;

    // Some banks reserve zeroed room past their content (IGE screens, voices)
    const size_t sourcePaddedEnd =
        Align( Align( previousEnd, size_t( header.DataAlignment ) ),
               size_t( kBankFileAlignment ) );
    const size_t reservedSize =
        size_t( Max( header.Size, 0 ) ) > sourcePaddedEnd
            ? size_t( header.Size ) - sourcePaddedEnd
            : 0;

    outBank.assign( bank.begin(), bank.begin() + dataOffset );
    for ( int32_t i = 0; i < header.NumEntries; i++ ) {
        BankSection &entry = table[i];
        const uint8_t *pContent =
            ( i == entryIndex ) ? content.data() : bank.data() + entry.Offset;
        const size_t size =
            ( i == entryIndex ) ? content.size() : size_t( entry.Size );

        PadTo( outBank,
               Align( outBank.size(), size_t( header.DataAlignment ) ) );
        entry.Offset = int32_t( outBank.size() );
        entry.Size = int32_t( size );
        outBank.insert( outBank.end(), pContent, pContent + size );
    }

    const size_t dataEnd =
        Align( outBank.size(), size_t( header.DataAlignment ) );
    table[header.NumEntries].Offset =
        int32_t( bAlignedSentinel ? dataEnd : outBank.size() );
    header.SizeWithoutPadding = int32_t( dataEnd - dataOffset );
    if ( bAlignedSentinel ) {
        PadTo( outBank, dataEnd );
    }
    PadTo( outBank, Align( dataEnd, size_t( kBankFileAlignment ) ) );

    header.Size = int32_t( outBank.size() + reservedSize );
    outBank.resize( header.Size );

    const size_t tableOffset = header.SectionOffsetTable;
    std::memcpy( outBank.data() + tableOffset + kSectionHeaderSize,
                 table.data(), table.size() * sizeof( BankSection ) );
    const uint32_t tableSectionSize =
        Read<uint32_t>( outBank.data(), uint32_t( tableOffset ) );
    Write<uint32_t>(
        outBank.data(), uint32_t( tableOffset + 4 ),
        CalculateBankCRC( outBank.data() + tableOffset + kSectionHeaderSize,
                          tableSectionSize ) );

    std::memcpy( outBank.data() + kHeaderOffset, &header,
                 sizeof( BankHeader ) );
    const uint32_t headerSize = Read<uint32_t>( outBank.data() );
    Write<uint32_t>(
        outBank.data(), 4,
        CalculateBankCRC( outBank.data() + kHeaderOffset, headerSize ) );
    return true;
}
