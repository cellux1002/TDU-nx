#include "shared.h"
#include "xbox_vmf.h"

#include "big_endian.h"
#include "flash/vmf/vmf_document.h"

static constexpr uint16_t kXboxVersionMinor = 5u;
static constexpr uint32_t kPCExporterVersion = 0x000e0202u;
static constexpr uint32_t kTagHeaderSize = 8u;
static constexpr uint32_t kSpriteHeaderSize = 0x14u;
static constexpr int32_t kMaxDepth = 64;

enum eXboxTag : uint32_t {
    XT_End = 0x00,
    XT_ShowFrame = 0x01,
    XT_DefineShape = 0x02,
    XT_SetBackgroundColor = 0x09,
    XT_DefineFont = 0x0a,
    XT_DoAction = 0x0c,
    XT_DefineBitsLossless = 0x14,
    XT_PlaceObject2 = 0x1a,
    XT_RemoveObject2 = 0x1c,
    XT_DefineEditText = 0x25,
    XT_DefineSprite = 0x27,
    XT_FrameLabel = 0x2b,
};

static void SwapRange32( std::vector<uint8_t> &data,
                         const size_t begin,
                         const size_t end ) {
    for ( size_t offset = begin; offset + 4u <= end; offset += 4u ) {
        SwapInPlace32( data.data() + offset );
    }
}

static float ReadBEFloat( const uint8_t *pData ) {
    const uint32_t bits = ReadBE32( pData );
    float value;
    memcpy( &value, &bits, sizeof( value ) );
    return value;
}

static bool ConvertPlaceObject2( const std::vector<uint8_t> &xbox,
                                 std::vector<uint8_t> &out,
                                 std::string &outError ) {
    static constexpr size_t kNameOffset = 0x34u;
    if ( xbox.size() < kNameOffset + 1u ) {
        outError = "truncated PlaceObject2";
        return false;
    }
    const uint8_t *pData = xbox.data();
    const uint8_t *pNameEnd = static_cast<const uint8_t *>(
        memchr( pData + kNameOffset, 0, xbox.size() - kNameOffset ) );
    if ( pNameEnd == nullptr ) {
        outError = "unterminated PlaceObject2 name";
        return false;
    }

    VMFPlacement placement;
    placement.Depth = ReadBE16( pData );
    placement.CharacterIndex = ReadBE16( pData + 2 );
    for ( int32_t i = 0; i < 2; i++ ) {
        placement.Scale[i] = ReadBEFloat( pData + 0x04 + i * 4 );
        placement.RotateSkew[i] = ReadBEFloat( pData + 0x0c + i * 4 );
        placement.Translate[i] = ReadBEFloat( pData + 0x14 + i * 4 );
    }
    for ( int32_t i = 0; i < 8; i++ ) {
        placement.ColorTransform[i] = ReadBE16( pData + 0x1c + i * 2 );
    }
    placement.Flags = ReadBE16( pData + 0x2c );
    placement.Ratio = ReadBE16( pData + 0x2e );
    placement.ClipDepth = ReadBE16( pData + 0x30 );
    placement.Name.assign( (const char *)pData + kNameOffset,
                           (const char *)pNameEnd );

    if ( ( placement.Flags & VMFPlacement::PF_HasMatrix ) != 0 ) {
        if ( placement.Scale[0] != 1.0f || placement.Scale[1] != 1.0f ) {
            placement.Flags |= VMFPlacement::PF_HasScale;
        }
        if ( placement.RotateSkew[0] != 0.0f ||
             placement.RotateSkew[1] != 0.0f ) {
            placement.Flags |= VMFPlacement::PF_HasRotateSkew;
        }
        if ( placement.Translate[0] != 0.0f ||
             placement.Translate[1] != 0.0f ) {
            placement.Flags |= VMFPlacement::PF_HasTranslate;
        }
    }

    out = placement.encode();
    return true;
}

// 2.8 inserts two bytes before and after the 60-byte variable name
static bool ConvertEditText( const std::vector<uint8_t> &xbox,
                             std::vector<uint8_t> &out,
                             std::string &outError ) {
    static constexpr size_t kFlagsOffset = 0x26u;
    static constexpr size_t kVariableOffset = 0x28u;
    static constexpr size_t kVariableEnd = 0x64u;
    // Set on most PC text fields; a clear bit registers the field as a
    // keyboard input target (FUN_0044a3b0), which no gauge needs and 2.5 does
    // not encode
    static constexpr uint8_t kNotInputTarget = 0x10u;
    if ( xbox.size() < kVariableEnd ) {
        outError = "truncated DefineEditText";
        return false;
    }

    std::vector<uint8_t> head( xbox.begin(), xbox.begin() + kVariableOffset );
    SwapRange32( head, 0u, 0x14u );
    SwapInPlace16( head.data() + 0x14 );
    SwapInPlace16( head.data() + 0x16 );
    for ( size_t offset = 0x1cu; offset < kFlagsOffset; offset += 2u ) {
        SwapInPlace16( head.data() + offset );
    }
    head[kFlagsOffset] |= kNotInputTarget;

    out = std::move( head );
    out.insert( out.end(), 2u, 0u );
    out.insert( out.end(), xbox.begin() + kVariableOffset,
                xbox.begin() + kVariableEnd );
    out.insert( out.end(), 2u, 0u );
    out.insert( out.end(), xbox.begin() + kVariableEnd, xbox.end() );
    return true;
}

// {u16 id, u16 numGlyphs, u32 bitmap, u16, u16, u32, char name[0x40]}, then
// dwords (code map, glyph table, glyph records)
static bool ConvertFont( const std::vector<uint8_t> &xbox,
                         std::vector<uint8_t> &out,
                         std::string &outError ) {
    static constexpr size_t kNameEnd = 0x50u;
    if ( xbox.size() < kNameEnd || ( xbox.size() & 3u ) != 0u ) {
        outError = "unexpected DefineFont size";
        return false;
    }
    out = xbox;
    for ( const size_t offset : { 0x0u, 0x2u, 0x8u, 0xau } ) {
        SwapInPlace16( out.data() + offset );
    }
    SwapInPlace32( out.data() + 0x4 );
    SwapInPlace32( out.data() + 0xc );
    SwapRange32( out, kNameEnd, out.size() );
    return true;
}

// FlashTagDefineShapeFuncTable::Draw (FUN_0044d960). Offsets in the stream
// are relative to the TagSize field, 4 bytes before the payload.
class ShapeSwapper {
public:
    ShapeSwapper( const std::vector<uint8_t> &xbox )
        : xbox( xbox ), out( xbox ) {}

    bool convert( std::vector<uint8_t> &outPC, std::string &outError );

private:
    bool readOffset( const size_t at, size_t &outOffset );
    bool swap32( size_t at );
    bool swap16( size_t at );
    bool swapStyles( size_t begin, size_t end );

private:
    const std::vector<uint8_t> &xbox;
    std::vector<uint8_t> out;
    std::string error;
};

bool ShapeSwapper::swap32( const size_t at ) {
    if ( at + 4u > out.size() ) {
        error = "shape data out of bounds";
        return false;
    }
    SwapInPlace32( out.data() + at );
    return true;
}

bool ShapeSwapper::swap16( const size_t at ) {
    if ( at + 2u > out.size() ) {
        error = "shape data out of bounds";
        return false;
    }
    SwapInPlace16( out.data() + at );
    return true;
}

bool ShapeSwapper::readOffset( const size_t at, size_t &outOffset ) {
    if ( at + 4u > xbox.size() ) {
        error = "shape offset out of bounds";
        return false;
    }
    const uint32_t offset = ReadBE32( xbox.data() + at );
    if ( offset < 4u || offset - 4u > xbox.size() ) {
        error = "bad shape offset";
        return false;
    }
    outOffset = offset - 4u;
    return true;
}

// A table of style offsets, then the styles: {u32 type, RGBA} for solid
// fills, {u32 type, u32 bitmap, float matrix[6]} for bitmap fills
bool ShapeSwapper::swapStyles( const size_t begin, const size_t end ) {
    if ( begin == end ) {
        return true;
    }

    size_t tableEnd = 0u;
    if ( !readOffset( begin, tableEnd ) || tableEnd < begin ||
         tableEnd > end ) {
        error = "bad shape style table";
        return false;
    }
    for ( size_t entry = begin; entry < tableEnd; entry += 4u ) {
        size_t style = 0u;
        if ( !readOffset( entry, style ) || !swap32( entry ) ||
             style < tableEnd || style + 4u > end ) {
            error = "bad shape style";
            return false;
        }

        const uint32_t type = ReadBE32( xbox.data() + style );
        if ( !swap32( style ) ) {
            return false;
        }
        if ( type == 0u ) {
            continue;
        }
        if ( type < 0x40u || type > 0x43u ) {
            error = "unsupported shape fill style";
            return false;
        }
        for ( size_t i = 1; i < 8u; i++ ) {
            if ( !swap32( style + i * 4u ) ) {
                return false;
            }
        }
    }
    return true;
}

bool ShapeSwapper::convert( std::vector<uint8_t> &outPC,
                            std::string &outError ) {
    // {u32 index, float bounds[4], u32 first command}, the style table, then
    // the commands
    static constexpr size_t kStylesOffset = 0x18u;
    static constexpr uint32_t kMaxCommands = 0x10000u;
    size_t cursor = 0u;
    bool bValid = xbox.size() >= kStylesOffset && readOffset( 0x14u, cursor ) &&
                  cursor >= kStylesOffset;
    for ( size_t offset = 0u; bValid && offset < kStylesOffset; offset += 4u ) {
        bValid = swap32( offset );
    }
    bValid = bValid && swapStyles( kStylesOffset, cursor );

    for ( uint32_t i = 0; bValid; i++ ) {
        if ( i == kMaxCommands || cursor + 4u > xbox.size() ) {
            error = "unterminated shape";
            bValid = false;
            break;
        }

        const uint32_t command = ReadBE32( xbox.data() + cursor );
        swap32( cursor );
        if ( command == 0u ) {
            outPC = std::move( out );
            return true;
        }

        if ( command == 3u ) {
            size_t next = 0u;
            bValid = readOffset( cursor + 4u, next ) && next > cursor + 8u &&
                     swap32( cursor + 4u ) && swapStyles( cursor + 8u, next );
            cursor = next;
            continue;
        }

        // {u32 command, u16 count, u16 style}, then s16 coordinates
        if ( cursor + 8u > xbox.size() ) {
            error = "truncated shape command";
            bValid = false;
            break;
        }
        const size_t count = ReadBE16( xbox.data() + cursor + 4u );
        swap16( cursor + 4u );
        swap16( cursor + 6u );

        size_t body = cursor + 8u;
        size_t numCoordinates = 0u;
        switch ( command ) {
        case 8u: // triangles
            numCoordinates = count * 6u;
            break;
        case 9u: // RGBA, then points
            body += 4u;
            numCoordinates = count * 2u;
            break;
        case 0x108u: // line strip
            numCoordinates = count * 2u;
            break;
        default:
            error = "unsupported shape command";
            bValid = false;
            break;
        }
        for ( size_t k = 0; bValid && k < numCoordinates; k++ ) {
            bValid = swap16( body + k * 2u );
        }
        cursor = body + numCoordinates * 2u;
    }

    outError = error;
    return false;
}

// 2-byte opcodes; opcodes >= 0x80 carry a u16 length and data padded to an
// even size
static bool ConvertActions( const std::vector<uint8_t> &xbox,
                            std::vector<uint8_t> &out,
                            std::string &outError ) {
    out = xbox;
    size_t cursor = 0u;
    while ( cursor + 2u <= xbox.size() ) {
        const uint16_t opcode = ReadBE16( xbox.data() + cursor );
        SwapInPlace16( out.data() + cursor );
        cursor += 2u;
        if ( opcode == 0u ) {
            return true;
        }
        if ( opcode < 0x80u ) {
            continue;
        }

        if ( cursor + 2u > xbox.size() ) {
            break;
        }
        const size_t length = ReadBE16( xbox.data() + cursor );
        SwapInPlace16( out.data() + cursor );
        cursor += 2u;
        const size_t end = cursor + length;
        if ( end > xbox.size() ) {
            break;
        }

        switch ( opcode ) {
        case 0x81: // GotoFrame
        case 0x99: // Jump
        case 0x9d: // If
            if ( length < 2u ) {
                outError = "truncated action";
                return false;
            }
            SwapInPlace16( out.data() + cursor );
            break;
        case 0x83: // GetURL
        case 0x8b: // SetTarget
        case 0x8c: // GotoLabel
        case 0x8d: // WaitForFrame2
        case 0x9a: // GetURL2
        case 0x9f: // GotoFrame2
            break;
        case 0x96: // Push
            for ( size_t i = cursor; i < end; ) {
                const uint8_t type = xbox[i++];
                size_t width = 0u;
                switch ( type ) {
                case 0: { // string
                    const void *pTerminator =
                        memchr( xbox.data() + i, 0, end - i );
                    if ( pTerminator == nullptr ) {
                        outError = "unterminated pushed string";
                        return false;
                    }
                    i = size_t( (const uint8_t *)pTerminator - xbox.data() ) +
                        1u;
                    continue;
                }
                case 2: // null
                case 3: // undefined
                    width = 0u;
                    break;
                case 4: // register
                case 5: // boolean
                case 8: // constant
                    width = 1u;
                    break;
                case 9: // constant
                    width = 2u;
                    break;
                case 1: // float
                case 7: // integer
                    width = 4u;
                    break;
                default:
                    outError = "unsupported pushed value type";
                    return false;
                }
                if ( i + width > end ) {
                    outError = "truncated pushed value";
                    return false;
                }
                std::reverse( out.data() + i, out.data() + i + width );
                i += width;
            }
            break;
        default:
            outError = "unsupported action";
            return false;
        }
        cursor = end + ( length & 1u );
    }

    outError = "unterminated action stream";
    return false;
}

static bool ConvertTag( const uint32_t tagId,
                        const std::vector<uint8_t> &xbox,
                        std::vector<uint8_t> &out,
                        std::string &outError ) {
    switch ( tagId ) {
    case XT_ShowFrame:
    case XT_SetBackgroundColor:
    case XT_FrameLabel:
        out = xbox;
        return true;
    case XT_DefineBitsLossless:
        out = xbox;
        if ( ( out.size() & 3u ) != 0u ) {
            outError = "unexpected DefineBitsLossless size";
            return false;
        }
        SwapRange32( out, 0u, out.size() );
        return true;
    case XT_RemoveObject2:
        out = xbox;
        if ( out.size() < 2u ) {
            outError = "truncated RemoveObject2";
            return false;
        }
        SwapInPlace16( out.data() );
        return true;
    case XT_DefineShape: {
        ShapeSwapper swapper( xbox );
        return swapper.convert( out, outError );
    }
    case XT_DefineFont:
        return ConvertFont( xbox, out, outError );
    case XT_DoAction:
        return ConvertActions( xbox, out, outError );
    case XT_PlaceObject2:
        return ConvertPlaceObject2( xbox, out, outError );
    case XT_DefineEditText:
        return ConvertEditText( xbox, out, outError );
    default:
        outError = "unsupported tag";
        return false;
    }
}

static bool ConvertSprite( const uint8_t *pData,
                           const size_t size,
                           const size_t offset,
                           const int32_t depth,
                           VMFTag &outSprite,
                           size_t &outEnd,
                           std::string &outError ) {
    if ( depth > kMaxDepth || offset + kSpriteHeaderSize > size ) {
        outError = "bad sprite";
        return false;
    }

    // {TagId, TagSize, u32 index, u16 frames, u16 depths, u32 span}, then the
    // frame table (recomputed by VMFDocument::serialize)
    const uint8_t *pSprite = pData + offset;
    const uint32_t tagSize = ReadBE32( pSprite + 4 );
    if ( tagSize < kSpriteHeaderSize || offset + tagSize > size ) {
        outError = "bad sprite header";
        return false;
    }
    outSprite.TagId = XT_DefineSprite;
    outSprite.CharacterIndex = ReadBE32( pSprite + 0x08 );
    outSprite.NumDepths = ReadBE16( pSprite + 0x0e );

    size_t cursor = offset + tagSize;
    while ( true ) {
        if ( cursor + kTagHeaderSize > size ) {
            outError = "sprite runs past the end of the movie";
            return false;
        }

        const uint32_t tagId = ReadBE32( pData + cursor );
        const uint32_t childSize = ReadBE32( pData + cursor + 4 );
        if ( tagId == XT_End ) {
            outEnd = cursor + kTagHeaderSize;
            return true;
        }

        if ( tagId == XT_DefineSprite ) {
            VMFTag child;
            if ( !ConvertSprite( pData, size, cursor, depth + 1, child, cursor,
                                 outError ) ) {
                return false;
            }
            outSprite.Children.push_back( std::move( child ) );
            continue;
        }

        if ( childSize < kTagHeaderSize || cursor + childSize > size ) {
            outError = "bad tag size";
            return false;
        }

        VMFTag child;
        child.TagId = tagId;
        const std::vector<uint8_t> payload( pData + cursor + kTagHeaderSize,
                                            pData + cursor + childSize );
        if ( !ConvertTag( tagId, payload, child.Payload, outError ) ) {
            char context[64];
            snprintf( context, sizeof( context ), " (tag 0x%x at 0x%zx)", tagId,
                      cursor );
            outError += context;
            return false;
        }
        outSprite.Children.push_back( std::move( child ) );
        cursor += childSize;
    }
}

bool ConvertXboxVMF( const uint8_t *pXbox,
                     const size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    if ( size < kVMFHeaderSize + kSpriteHeaderSize ||
         memcmp( pXbox, "VMF", 4 ) != 0 ) {
        outError = "not a VMF movie";
        return false;
    }

    VMFDocument document;
    document.HeaderPadding = pXbox[0x04];
    document.VersionMajor = pXbox[0x05];
    const uint16_t versionMinor = ReadBE16( pXbox + 0x06 );
    if ( document.VersionMajor != 2u || versionMinor != kXboxVersionMinor ) {
        outError = "unsupported VMF version";
        return false;
    }
    document.VersionMinor = 8u;
    document.ExporterVersion = kPCExporterVersion;
    memcpy( document.AuthorName.data(), pXbox + 0x0c,
            document.AuthorName.size() );
    for ( int32_t i = 0; i < 4; i++ ) {
        document.FrameSize[i] = ReadBEFloat( pXbox + 0x2c + i * 4 );
    }
    document.FrameRate = ReadBE16( pXbox + 0x3c );
    document.NumCharacters = ReadBE16( pXbox + 0x3e );
    document.NumDisplayList = ReadBE16( pXbox + 0x40 );
    document.NumSprites = ReadBE16( pXbox + 0x42 );

    size_t cursor = 0u;
    if ( !ConvertSprite( pXbox, size, kVMFHeaderSize, 0, document.Root, cursor,
                         outError ) ) {
        return false;
    }

    // Empty texture atlas in every movie seen so far; the bank pads past it
    if ( cursor + 8u > size || ReadBE32( pXbox + cursor ) != kVMFXIXTMagic ||
         ReadBE32( pXbox + cursor + 4 ) != 0u ) {
        outError = "unexpected XIXT block";
        return false;
    }

    if ( document.computeNumCharacters() > document.NumCharacters ) {
        outError = "dictionary smaller than the characters it holds";
        return false;
    }

    outPC = document.serialize();
    return true;
}
