#include "shared.h"
#include "xbox_bank.h"

#include "big_endian.h"

#include "zlib.h"

#include <cctype>

// Bank layout (see BankInstance::load): an 8 byte {size, CRC} prefix guards
// the 0x40 byte header, and every section starts with the same prefix. The
// header's section offsets point at that prefix, relative to the bank start.
static constexpr uint32_t kOffsetMagic = 0x08u;
static constexpr uint32_t kOffsetFlags = 0x0cu;
static constexpr uint32_t kOffsetType = 0x14u;
static constexpr uint32_t kOffsetSize = 0x18u;
static constexpr uint32_t kOffsetDataAlignment = 0x24u;
static constexpr uint32_t kOffsetNumEntries = 0x28u;

// Xbox banks align payloads on 0x1000: enough padding to push a car bank past
// BankVehicle's fixed 0x300000 budget once repacked as is
static constexpr uint32_t kPCDataAlignment = 0x10u;
static constexpr uint32_t kOffsetSectionTable = 0x30u;
static constexpr uint32_t kOffsetSectionTypes = 0x34u;
static constexpr uint32_t kOffsetSectionDirectory = 0x38u;
static constexpr uint32_t kOffsetSectionIndexes = 0x3cu;
static constexpr uint32_t kOffsetSectionReversedIndexes = 0x40u;
static constexpr uint32_t kOffsetSectionData = 0x44u;
static constexpr uint32_t kHeaderEnd = 0x48u;
static constexpr uint32_t kSectionPrefixSize = 8u;
static constexpr uint32_t kSectionTableStride = 16u;

uint32_t CalculateBankCRC( const uint8_t *pData, const size_t size ) {
    // CaclulateBankCRC: zlib's polynomial and seed, without the final XOR.
    return ~uint32_t( crc32( 0ul, pData, uInt( size ) ) );
}

struct SectionSpan {
    uint32_t Offset = 0u;
    uint32_t Size = 0u;
};

static bool LocateSection( const std::vector<uint8_t> &content,
                           const uint32_t offset,
                           const bool bBigEndian,
                           SectionSpan &outSpan,
                           std::string &outError ) {
    outSpan = SectionSpan();
    if ( offset == 0u ) {
        return true;
    }

    if ( uint64_t( offset ) + kSectionPrefixSize > content.size() ) {
        outError = "section prefix out of bounds";
        return false;
    }

    const uint8_t *pPrefix = content.data() + offset;
    const uint32_t size =
        bBigEndian ? ReadBE32( pPrefix ) : ReadLE32( pPrefix );
    if ( uint64_t( offset ) + kSectionPrefixSize + size > content.size() ) {
        outError = "section content out of bounds";
        return false;
    }

    outSpan.Offset = offset;
    outSpan.Size = size;
    return true;
}

static bool CheckSectionCRC( const std::vector<uint8_t> &content,
                             const SectionSpan &span,
                             const bool bBigEndian ) {
    if ( span.Offset == 0u ) {
        return true;
    }

    const uint8_t *pPrefix = content.data() + span.Offset;
    const uint32_t stored =
        bBigEndian ? ReadBE32( pPrefix + 4 ) : ReadLE32( pPrefix + 4 );
    return stored ==
           CalculateBankCRC( pPrefix + kSectionPrefixSize, span.Size );
}

static void
SwapWords( uint8_t *pData, const uint32_t size, const uint32_t width ) {
    for ( uint32_t i = 0; i + width <= size; i += width ) {
        if ( width == 2u ) {
            SwapInPlace16( pData + i );
        } else if ( width == 4u ) {
            SwapInPlace32( pData + i );
        }
    }
}

static void WriteSectionPrefix( std::vector<uint8_t> &content,
                                const SectionSpan &span ) {
    if ( span.Offset == 0u ) {
        return;
    }

    uint8_t *pPrefix = content.data() + span.Offset;
    WriteLE32( pPrefix, span.Size );
    WriteLE32( pPrefix + 4,
               CalculateBankCRC( pPrefix + kSectionPrefixSize, span.Size ) );
}

static uint32_t GetIndexWidth( const uint32_t numEntries ) {
    // BankInstance::resolveIndex
    if ( numEntries < 0x100u ) {
        return 1u;
    }
    return numEntries < 0x10000u ? 2u : 4u;
}

static void CollectDirectoryWords( const std::vector<uint8_t> &content,
                                   const SectionSpan &span,
                                   std::vector<std::string> &outWords ) {
    if ( span.Offset == 0u ) {
        return;
    }

    const uint8_t *pBegin = content.data() + span.Offset + kSectionPrefixSize;
    std::string word;
    for ( uint32_t i = 0; i <= span.Size; i++ ) {
        const char character = ( i < span.Size ) ? char( pBegin[i] ) : '\0';
        if ( isalnum( (unsigned char)character ) || character == '_' ||
             character == '-' || character == '.' ) {
            word += character;
            continue;
        }

        if ( word.size() >= 2u ) {
            outWords.push_back( word );
        }
        word.clear();
    }
}

bool SwapBankContainer( std::vector<uint8_t> &content,
                        XboxBankInfo &outInfo,
                        std::string &outError ) {
    outInfo = XboxBankInfo();
    if ( !IsBigEndianBank( content ) ) {
        outError = "not a big endian bank";
        return false;
    }

    const uint32_t headerSize = ReadBE32( content.data() );
    if ( headerSize + kSectionPrefixSize != kHeaderEnd ) {
        outError = "unexpected header size";
        return false;
    }

    if ( ReadBE32( content.data() + 4 ) !=
         CalculateBankCRC( content.data() + kSectionPrefixSize, headerSize ) ) {
        outError = "header checksum mismatch (corrupt input?)";
        return false;
    }

    const uint8_t *pHeader = content.data();
    const uint32_t numEntries = ReadBE32( pHeader + kOffsetNumEntries );
    const uint32_t dataOffset = ReadBE32( pHeader + kOffsetSectionData );

    SectionSpan table, types, directory, indexes, reversedIndexes;
    if ( !LocateSection( content, ReadBE32( pHeader + kOffsetSectionTable ),
                         true, table, outError ) ||
         !LocateSection( content, ReadBE32( pHeader + kOffsetSectionTypes ),
                         true, types, outError ) ||
         !LocateSection( content, ReadBE32( pHeader + kOffsetSectionDirectory ),
                         true, directory, outError ) ||
         !LocateSection( content, ReadBE32( pHeader + kOffsetSectionIndexes ),
                         true, indexes, outError ) ||
         !LocateSection( content,
                         ReadBE32( pHeader + kOffsetSectionReversedIndexes ),
                         true, reversedIndexes, outError ) ) {
        return false;
    }

    for ( const SectionSpan *pSpan :
          { &table, &types, &directory, &indexes, &reversedIndexes } ) {
        if ( !CheckSectionCRC( content, *pSpan, true ) ) {
            outError = "section checksum mismatch (corrupt input?)";
            return false;
        }
    }

    if ( table.Offset == 0u ||
         table.Size < uint64_t( numEntries ) * kSectionTableStride ) {
        outError = "section table missing or too small";
        return false;
    }

    if ( types.Offset != 0u && types.Size < numEntries * 4u ) {
        outError = "type table too small";
        return false;
    }

    uint8_t *pData = content.data();

    SwapInPlace32( pData + kOffsetFlags );
    SwapInPlace32( pData + kOffsetFlags + 4 );
    SwapInPlace16( pData + kOffsetType );
    SwapInPlace16( pData + kOffsetType + 2 );
    SwapWords( pData + kOffsetSize, kHeaderEnd - kOffsetSize, 4u );
    memcpy( pData + kOffsetMagic, "KNAB", 4 );
    WriteLE32( pData + kOffsetDataAlignment, kPCDataAlignment );

    SwapWords( pData + table.Offset + kSectionPrefixSize, table.Size, 4u );
    if ( types.Offset != 0u ) {
        SwapWords( pData + types.Offset + kSectionPrefixSize, types.Size, 2u );
    }

    const uint32_t indexWidth = GetIndexWidth( numEntries );
    for ( const SectionSpan *pSpan : { &indexes, &reversedIndexes } ) {
        if ( pSpan->Offset != 0u ) {
            SwapWords( pData + pSpan->Offset + kSectionPrefixSize, pSpan->Size,
                       indexWidth );
        }
    }

    for ( const SectionSpan *pSpan :
          { &table, &types, &directory, &indexes, &reversedIndexes } ) {
        WriteSectionPrefix( content, *pSpan );
    }
    WriteLE32( pData, headerSize );
    WriteLE32( pData + 4,
               CalculateBankCRC( pData + kSectionPrefixSize, headerSize ) );

    outInfo.NumEntries = numEntries;
    const int16_t headerType = int16_t( ReadLE16( pData + kOffsetType ) );
    const int16_t headerGroup = int16_t( ReadLE16( pData + kOffsetType + 2 ) );
    for ( uint32_t i = 0; i < numEntries; i++ ) {
        const uint8_t *pSection =
            pData + table.Offset + kSectionPrefixSize + i * kSectionTableStride;

        XboxBankEntry entry;
        entry.Offset = ReadLE32( pSection );
        entry.Size = ReadLE32( pSection + 4 );
        if ( entry.Offset < dataOffset ||
             uint64_t( entry.Offset ) + entry.Size > content.size() ) {
            outError = "entry payload out of bounds";
            return false;
        }

        if ( types.Offset != 0u ) {
            const uint8_t *pType =
                pData + types.Offset + kSectionPrefixSize + i * 4u;
            entry.Type = int16_t( ReadLE16( pType ) );
            entry.Group = int16_t( ReadLE16( pType + 2 ) );
        } else {
            entry.Type = headerType;
            entry.Group = headerGroup;
        }

        // Eden resource chunks start with {u16, u16, u32, u32 size, fourcc};
        // the Xbox toolchain stored the fourcc as a big endian dword.
        if ( entry.Size >= 0x10u && pData[entry.Offset + 0x0f] == '.' ) {
            const uint8_t *pFourCC = pData + entry.Offset + 0x0c;
            for ( uint32_t c = 0; c < 4u; c++ ) {
                const char character = char( pFourCC[3u - c] );
                entry.FourCC[c] =
                    isprint( (unsigned char)character ) ? character : '?';
            }
        } else {
            memcpy( entry.FourCC, "raw", 4 );
        }

        outInfo.Entries.push_back( entry );
    }

    CollectDirectoryWords( content, directory, outInfo.DirectoryWords );
    return ValidatePCBankContainer( content, outError );
}

bool ValidatePCBankContainer( const std::vector<uint8_t> &content,
                              std::string &outError ) {
    if ( content.size() < kHeaderEnd ||
         memcmp( content.data() + kOffsetMagic, "KNAB", 4 ) != 0 ) {
        outError = "missing KNAB magic";
        return false;
    }

    const uint32_t headerSize = ReadLE32( content.data() );
    if ( ReadLE32( content.data() + 4 ) !=
         CalculateBankCRC( content.data() + kSectionPrefixSize, headerSize ) ) {
        outError = "header checksum does not verify";
        return false;
    }

    const uint8_t *pHeader = content.data();
    for ( const uint32_t field :
          { kOffsetSectionTable, kOffsetSectionTypes, kOffsetSectionDirectory,
            kOffsetSectionIndexes, kOffsetSectionReversedIndexes } ) {
        SectionSpan span;
        if ( !LocateSection( content, ReadLE32( pHeader + field ), false, span,
                             outError ) ) {
            return false;
        }

        if ( !CheckSectionCRC( content, span, false ) ) {
            outError = "section checksum does not verify";
            return false;
        }
    }

    return true;
}

bool ReadPCBankEntries( const std::vector<uint8_t> &content,
                        std::vector<XboxBankEntry> &outEntries,
                        std::string &outError ) {
    outEntries.clear();
    if ( !ValidatePCBankContainer( content, outError ) ) {
        return false;
    }

    const uint8_t *pHeader = content.data();
    const uint32_t numEntries = ReadLE32( pHeader + kOffsetNumEntries );

    SectionSpan table, types;
    if ( !LocateSection( content, ReadLE32( pHeader + kOffsetSectionTable ),
                         false, table, outError ) ||
         !LocateSection( content, ReadLE32( pHeader + kOffsetSectionTypes ),
                         false, types, outError ) ) {
        return false;
    }

    if ( table.Size < uint64_t( numEntries ) * kSectionTableStride ) {
        outError = "section table too small";
        return false;
    }

    for ( uint32_t i = 0; i < numEntries; i++ ) {
        const uint8_t *pSection = pHeader + table.Offset + kSectionPrefixSize +
                                  i * kSectionTableStride;

        XboxBankEntry entry;
        entry.Offset = ReadLE32( pSection );
        entry.Size = ReadLE32( pSection + 4 );
        if ( uint64_t( entry.Offset ) + entry.Size > content.size() ) {
            outError = "entry payload out of bounds";
            return false;
        }

        if ( types.Offset != 0u && types.Size >= ( i + 1u ) * 4u ) {
            const uint8_t *pType =
                pHeader + types.Offset + kSectionPrefixSize + i * 4u;
            entry.Type = int16_t( ReadLE16( pType ) );
            entry.Group = int16_t( ReadLE16( pType + 2 ) );
        }

        outEntries.push_back( entry );
    }

    return true;
}
