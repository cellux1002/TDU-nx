#include "shared.h"
#include "xbox_texture.h"

#include "big_endian.h"

#include <map>

// RenderFile (source/render/render_file.h): a 0x10 byte header followed by
// {fourcc, u16, u16, size, data size} sections.
static constexpr uint32_t kRenderHeaderSize = 0x10u;
static constexpr uint32_t kSectionHeaderSize = 0x10u;
static constexpr uint32_t k2DBMagic = 0x4244322e;    // .2DB
static constexpr uint32_t kBitmapMagic = 0x50414d42; // BMAP
static constexpr uint32_t kRealMagic = 0x4c414552;   // REAL

// Texture (source/render/2db.h)
static constexpr uint32_t kTextureSize = 0x30u;
static constexpr uint32_t kTextureOffsetHashcode = 0x00u;
static constexpr uint32_t kTextureOffsetWidth = 0x08u;
static constexpr uint32_t kTextureOffsetHeight = 0x0au;
static constexpr uint32_t kTextureOffsetDepth = 0x0cu;
static constexpr uint32_t kTextureOffsetNumMipmap = 0x0eu;
static constexpr uint32_t kTextureOffsetNumPackedMipmap = 0x0fu;
static constexpr uint32_t kTextureOffsetFlags = 0x10u;
static constexpr uint32_t kTextureOffsetFormat = 0x1cu;
static constexpr uint32_t kTextureOffsetType = 0x21u;
static constexpr uint32_t kTextureOffsetStreamOffset = 0x22u;
static constexpr uint32_t kTextureOffsetBankIndex = 0x24u;

// eViewFormat (source/render/render_api.h). Xbox banks store the linear
// formats; every PC car/front-end texture uses the sRGB variant.
static constexpr uint32_t kFormatR8G8B8A8 = 1u;
static constexpr uint32_t kFormatDXT1 = 23u;
static constexpr uint32_t kFormatDXT5 = 27u;
static constexpr uint32_t kFormatSRGBOffset = 28u;

static constexpr uint32_t kXenosTileSize = 32u;
static constexpr uint32_t kXenosPageSize = 0x1000u;
static constexpr uint32_t kPCSectionAlignment = 0x10u;

struct XboxFormatInfo {
    uint32_t BlockDim;
    uint32_t BytesPerBlock;
    uint32_t BitsPerPixel;
};

static bool GetFormatInfo( const uint32_t format, XboxFormatInfo &outInfo ) {
    switch ( format ) {
    case kFormatR8G8B8A8:
        outInfo = { 1u, 4u, 32u };
        return true;
    case kFormatDXT1:
        outInfo = { 4u, 8u, 4u };
        return true;
    case kFormatDXT5:
        outInfo = { 4u, 16u, 8u };
        return true;
    default:
        return false;
    }
}

static uint32_t Log2Ceil( const uint32_t value ) {
    uint32_t log2 = 0u;
    while ( ( 1u << log2 ) < value ) {
        log2++;
    }
    return log2;
}

static uint32_t AlignUp( const uint32_t value, const uint32_t alignment ) {
    return ( value + alignment - 1u ) & ~( alignment - 1u );
}

static uint32_t DivideRoundUp( const uint32_t value, const uint32_t divisor ) {
    return ( value + divisor - 1u ) / divisor;
}

// XGAddress2DTiledOffset: block coordinates -> block index in a Xenos 2D
// tiled surface whose pitch is 'pitchBlocks' (a multiple of 32).
static uint32_t GetTiledBlockIndex( const uint32_t x,
                                    const uint32_t y,
                                    const uint32_t pitchBlocks,
                                    const uint32_t bytesPerBlock ) {
    const uint32_t logBpp = ( bytesPerBlock >> 2 ) + ( ( bytesPerBlock >> 1 ) >>
                                                       ( bytesPerBlock >> 2 ) );
    const uint32_t macro = ( ( x >> 5 ) + ( y >> 5 ) * ( pitchBlocks >> 5 ) )
                           << ( logBpp + 7 );
    const uint32_t micro = ( ( x & 7 ) + ( ( y & 6 ) << 2 ) ) << logBpp;
    const uint32_t offset = macro + ( ( micro & ~15u ) << 1 ) + ( micro & 15 ) +
                            ( ( y & 8 ) << ( 3 + logBpp ) ) +
                            ( ( y & 1 ) << 4 );

    return ( ( ( offset & ~511u ) << 3 ) + ( ( offset & 448 ) << 2 ) +
             ( offset & 63 ) + ( ( y & 16 ) << 7 ) +
             ( ( ( ( ( y & 8 ) >> 2 ) + ( x >> 3 ) ) & 3 ) << 6 ) ) >>
           logBpp;
}

// Mips whose shortest side is 16 texels or less share one tile (the packed
// mip tail); returns false for a mip stored on its own.
static bool GetPackedMipOffset( const uint32_t width,
                                const uint32_t height,
                                const uint32_t mip,
                                uint32_t &outX,
                                uint32_t &outY,
                                uint32_t &outPackedBase ) {
    const uint32_t log2Width = Log2Ceil( width );
    const uint32_t log2Height = Log2Ceil( height );
    const uint32_t log2Size = std::min( log2Width, log2Height );
    if ( log2Size > 4u + mip ) {
        return false;
    }

    outPackedBase = ( log2Size > 4u ) ? log2Size - 4u : 0u;
    const uint32_t packedMip = mip - outPackedBase;
    const bool bWide = log2Width > log2Height;
    if ( packedMip < 3u ) {
        outX = bWide ? 0u : ( 16u >> packedMip );
        outY = bWide ? ( 16u >> packedMip ) : 0u;
    } else {
        const uint32_t log2Major = bWide ? log2Width : log2Height;
        const uint32_t offset =
            ( 1u << ( log2Major - outPackedBase ) ) >> ( packedMip - 2u );
        outX = bWide ? offset : 0u;
        outY = bWide ? 0u : offset;
    }
    return true;
}

static bool UntileLevel( const uint8_t *pTexels,
                         const uint32_t texelsSize,
                         const uint32_t baseOffset,
                         const uint32_t widthBlocks,
                         const uint32_t heightBlocks,
                         const uint32_t pitchBlocks,
                         const uint32_t originX,
                         const uint32_t originY,
                         const XboxFormatInfo &info,
                         std::vector<uint8_t> &outLevel ) {
    for ( uint32_t y = 0; y < heightBlocks; y++ ) {
        for ( uint32_t x = 0; x < widthBlocks; x++ ) {
            const uint64_t source =
                baseOffset + uint64_t( GetTiledBlockIndex(
                                 x + originX, y + originY, pitchBlocks,
                                 info.BytesPerBlock ) ) *
                                 info.BytesPerBlock;
            if ( source + info.BytesPerBlock > texelsSize ) {
                return false;
            }

            const uint8_t *pBlock = pTexels + source;
            if ( info.BlockDim == 1u ) {
                // 8in32: ARGB dwords
                outLevel.push_back( pBlock[3] );
                outLevel.push_back( pBlock[2] );
                outLevel.push_back( pBlock[1] );
                outLevel.push_back( pBlock[0] );
            } else {
                // 8in16: DXT blocks are made of 16 bit words
                for ( uint32_t i = 0; i < info.BytesPerBlock; i += 2u ) {
                    outLevel.push_back( pBlock[i + 1u] );
                    outLevel.push_back( pBlock[i] );
                }
            }
        }
    }
    return true;
}

static bool UntileMipChain( const uint8_t *pTexels,
                            const uint32_t texelsSize,
                            const uint32_t width,
                            const uint32_t height,
                            const uint32_t numLevels,
                            const XboxFormatInfo &info,
                            std::vector<uint8_t> &outMips ) {
    const uint32_t baseWidthBlocks = DivideRoundUp( width, info.BlockDim );
    const uint32_t baseHeightBlocks = DivideRoundUp( height, info.BlockDim );
    const uint32_t basePitch = AlignUp( baseWidthBlocks, kXenosTileSize );

    uint32_t mipOffset =
        AlignUp( basePitch * AlignUp( baseHeightBlocks, kXenosTileSize ) *
                     info.BytesPerBlock,
                 kXenosPageSize );
    uint32_t packedTailOffset = UINT32_MAX;

    for ( uint32_t level = 0; level < numLevels; level++ ) {
        const uint32_t levelWidth = std::max( 1u, width >> level );
        const uint32_t levelHeight = std::max( 1u, height >> level );
        const uint32_t widthBlocks = DivideRoundUp( levelWidth, info.BlockDim );
        const uint32_t heightBlocks =
            DivideRoundUp( levelHeight, info.BlockDim );

        bool bValid = true;
        uint32_t packedX = 0u, packedY = 0u, packedBase = 0u;
        if ( level == 0u ) {
            bValid =
                UntileLevel( pTexels, texelsSize, 0u, widthBlocks, heightBlocks,
                             basePitch, 0u, 0u, info, outMips );
        } else if ( GetPackedMipOffset( width, height, level, packedX, packedY,
                                        packedBase ) ) {
            if ( packedTailOffset == UINT32_MAX ) {
                packedTailOffset = mipOffset;
            }

            const uint32_t tailWidth =
                1u << Log2Ceil(
                    std::max( 1u, width >> std::max( 1u, packedBase ) ) );
            const uint32_t tailPitch = AlignUp(
                DivideRoundUp( tailWidth, info.BlockDim ), kXenosTileSize );
            bValid =
                UntileLevel( pTexels, texelsSize, packedTailOffset, widthBlocks,
                             heightBlocks, tailPitch, packedX / info.BlockDim,
                             packedY / info.BlockDim, info, outMips );
        } else {
            // Mip levels are padded to a power of two before tiling.
            const uint32_t pitch = AlignUp(
                DivideRoundUp( 1u << Log2Ceil( levelWidth ), info.BlockDim ),
                kXenosTileSize );
            const uint32_t paddedHeight = AlignUp(
                DivideRoundUp( 1u << Log2Ceil( levelHeight ), info.BlockDim ),
                kXenosTileSize );
            bValid = UntileLevel( pTexels, texelsSize, mipOffset, widthBlocks,
                                  heightBlocks, pitch, 0u, 0u, info, outMips );
            mipOffset += AlignUp( pitch * paddedHeight * info.BytesPerBlock,
                                  kXenosPageSize );
        }

        if ( !bValid ) {
            return false;
        }
    }
    return true;
}

static uint8_t GetPCTextureType( const uint64_t hashcode,
                                 const uint32_t format,
                                 const XboxFormatInfo &info,
                                 const TextureConversionContext &context ) {
    const auto twin = context.PCTypes.find( hashcode );
    if ( twin != context.PCTypes.end() ) {
        return twin->second;
    }

    if ( context.Policy == eTextureUploadPolicy::TUP_Eager ) {
        return ( format == kFormatDXT1 ) ? 2u : 3u;
    }
    return uint8_t( info.BitsPerPixel );
}

static void SwapRenderSectionHeader( const uint8_t *pXbox, uint8_t *pPC ) {
    memcpy( pPC, pXbox, kSectionHeaderSize );
    SwapInPlace32( pPC );
    SwapInPlace16( pPC + 4 );
    SwapInPlace16( pPC + 6 );
    SwapInPlace32( pPC + 8 );
    SwapInPlace32( pPC + 12 );
}

static void WriteSectionSizes( std::vector<uint8_t> &out,
                               const size_t offset,
                               const uint32_t size ) {
    WriteLE32( out.data() + offset + 8, size );
    WriteLE32( out.data() + offset + 12, size );
}

static bool ConvertBitmapSection( const uint8_t *pSection,
                                  const uint32_t sectionSize,
                                  const TextureConversionContext &context,
                                  std::vector<uint8_t> &out,
                                  std::string &outError ) {
    if ( sectionSize < kSectionHeaderSize + kTextureSize ) {
        outError = "BMAP section too small";
        return false;
    }

    const uint8_t *pTexture = pSection + kSectionHeaderSize;
    const uint64_t hashcode =
        ( uint64_t( ReadBE32( pTexture + kTextureOffsetHashcode ) ) << 32 ) |
        ReadBE32( pTexture + kTextureOffsetHashcode + 4 );
    const uint32_t width = ReadBE16( pTexture + kTextureOffsetWidth );
    const uint32_t height = ReadBE16( pTexture + kTextureOffsetHeight );
    const uint32_t depth = ReadBE16( pTexture + kTextureOffsetDepth );
    const uint32_t numLevels = pTexture[kTextureOffsetNumPackedMipmap];
    const uint32_t format = ReadBE32( pTexture + kTextureOffsetFormat );
    const uint32_t streamOffset =
        ReadBE16( pTexture + kTextureOffsetStreamOffset );

    XboxFormatInfo info;
    if ( !GetFormatInfo( format, info ) ) {
        outError = "unsupported texture format " + std::to_string( format );
        return false;
    }

    if ( depth != 1u || width == 0u || height == 0u || numLevels == 0u ) {
        outError = "unsupported texture shape (volume, cube or empty)";
        return false;
    }

    const uint32_t texelsStart =
        kSectionHeaderSize + kTextureSize + streamOffset;
    if ( texelsStart > sectionSize ) {
        outError = "texel data out of bounds";
        return false;
    }

    std::vector<uint8_t> mips;
    if ( !UntileMipChain( pSection + texelsStart, sectionSize - texelsStart,
                          width, height, numLevels, info, mips ) ) {
        outError = "mip chain reads past the texel data";
        return false;
    }

    const size_t sectionOffset = out.size();
    out.resize( sectionOffset + kSectionHeaderSize + kTextureSize, 0u );
    SwapRenderSectionHeader( pSection, out.data() + sectionOffset );

    uint8_t *pPCTexture = out.data() + sectionOffset + kSectionHeaderSize;
    for ( uint32_t i = 0; i < 8u; i++ ) {
        pPCTexture[kTextureOffsetHashcode + i] =
            uint8_t( hashcode >> ( i * 8u ) );
    }
    pPCTexture[kTextureOffsetWidth] = uint8_t( width );
    pPCTexture[kTextureOffsetWidth + 1] = uint8_t( width >> 8 );
    pPCTexture[kTextureOffsetHeight] = uint8_t( height );
    pPCTexture[kTextureOffsetHeight + 1] = uint8_t( height >> 8 );
    pPCTexture[kTextureOffsetDepth] = uint8_t( depth );
    pPCTexture[kTextureOffsetNumMipmap] = uint8_t( numLevels );
    pPCTexture[kTextureOffsetNumPackedMipmap] = uint8_t( numLevels );
    WriteLE32( pPCTexture + kTextureOffsetFlags,
               ReadBE32( pTexture + kTextureOffsetFlags ) );
    WriteLE32( pPCTexture + kTextureOffsetFormat, format + kFormatSRGBOffset );
    pPCTexture[kTextureOffsetType] =
        GetPCTextureType( hashcode, format, info, context );
    // Written little endian by the Xbox toolchain as well.
    memcpy( pPCTexture + kTextureOffsetBankIndex,
            pTexture + kTextureOffsetBankIndex, 4 );

    out.insert( out.end(), mips.begin(), mips.end() );
    out.resize( sectionOffset + AlignUp( uint32_t( out.size() - sectionOffset ),
                                         kPCSectionAlignment ),
                0u );
    WriteSectionSizes( out, sectionOffset,
                       uint32_t( out.size() - sectionOffset ) );
    return true;
}

static bool ConvertRealSection( const uint8_t *pSection,
                                const uint32_t sectionSize,
                                const uint32_t firstMovedOffset,
                                std::vector<uint8_t> &out,
                                std::string &outError ) {
    const size_t sectionOffset = out.size();
    out.resize( sectionOffset + sectionSize );
    SwapRenderSectionHeader( pSection, out.data() + sectionOffset );

    for ( uint32_t i = kSectionHeaderSize; i + 4u <= sectionSize; i += 4u ) {
        const uint32_t pointerOffset = ReadBE32( pSection + i );
        // Fields past the texture header moved with the texels.
        if ( pointerOffset >= firstMovedOffset ) {
            outError = "relocation points into the texel data";
            return false;
        }
        WriteLE32( out.data() + sectionOffset + i, pointerOffset );
    }
    return true;
}

bool ConvertXbox2DB( const uint8_t *pXbox,
                     const size_t size,
                     const TextureConversionContext &context,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    outPC.clear();
    if ( size < kRenderHeaderSize || ReadBE32( pXbox + 12 ) != k2DBMagic ) {
        outError = "not a .2DB";
        return false;
    }

    const uint32_t fileSize = ReadBE32( pXbox + 8 );
    if ( fileSize > size ) {
        outError = "render file larger than its bank entry";
        return false;
    }

    outPC.assign( pXbox, pXbox + kRenderHeaderSize );
    SwapInPlace16( outPC.data() );
    SwapInPlace16( outPC.data() + 2 );
    SwapInPlace32( outPC.data() + 4 );
    SwapInPlace32( outPC.data() + 12 );

    const uint32_t firstMovedOffset =
        kRenderHeaderSize + kSectionHeaderSize + kTextureSize;
    uint32_t cursor = kRenderHeaderSize;
    uint32_t numBitmaps = 0u;
    while ( cursor + kSectionHeaderSize <= fileSize ) {
        const uint8_t *pSection = pXbox + cursor;
        const uint32_t type = ReadBE32( pSection );
        const uint32_t sectionSize = ReadBE32( pSection + 8 );
        if ( sectionSize < kSectionHeaderSize ||
             cursor + sectionSize > fileSize ) {
            outError = "corrupt section table";
            return false;
        }

        bool bConverted = false;
        if ( type == kBitmapMagic ) {
            bConverted = ConvertBitmapSection( pSection, sectionSize, context,
                                               outPC, outError );
            numBitmaps++;
        } else if ( type == kRealMagic ) {
            bConverted = ConvertRealSection(
                pSection, sectionSize, firstMovedOffset, outPC, outError );
        } else {
            outError = "unexpected section in a .2DB";
        }

        if ( !bConverted ) {
            return false;
        }
        cursor += sectionSize;
    }

    if ( numBitmaps != 1u ) {
        outError = "expected exactly one BMAP section";
        return false;
    }

    WriteLE32( outPC.data() + 8, uint32_t( outPC.size() ) );
    return true;
}

void CollectPCTextureTypes( const uint8_t *pPC,
                            const size_t size,
                            std::map<uint64_t, uint8_t> &outTypes ) {
    if ( size < kRenderHeaderSize || ReadLE32( pPC + 12 ) != k2DBMagic ) {
        return;
    }

    const uint32_t fileSize =
        std::min<uint32_t>( ReadLE32( pPC + 8 ), uint32_t( size ) );
    uint32_t cursor = kRenderHeaderSize;
    while ( cursor + kSectionHeaderSize + kTextureSize <= fileSize ) {
        const uint8_t *pSection = pPC + cursor;
        const uint32_t sectionSize = ReadLE32( pSection + 8 );
        if ( sectionSize < kSectionHeaderSize ) {
            return;
        }

        if ( ReadLE32( pSection ) == kBitmapMagic ) {
            const uint8_t *pTexture = pSection + kSectionHeaderSize;
            const uint64_t hashcode =
                uint64_t( ReadLE32( pTexture ) ) |
                ( uint64_t( ReadLE32( pTexture + 4 ) ) << 32 );
            outTypes[hashcode] = pTexture[kTextureOffsetType];
        }
        cursor += sectionSize;
    }
}
