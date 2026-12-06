#include "shared.h"
#include "xbox_render_file.h"

#include "big_endian.h"
#include "field_layout.h"

#include <cmath>
#include <functional>

// RenderFile header {u16 major, u16 minor, u32 flags, u32 size, u32 magic} and
// section header {u32 type, u16, u16, u32 size, u32 data size}
static constexpr uint32_t kHeaderSize = 0x10u;

static constexpr uint32_t Fourcc( const char *pName ) {
    return uint32_t( uint8_t( pName[0] ) ) |
           ( uint32_t( uint8_t( pName[1] ) ) << 8 ) |
           ( uint32_t( uint8_t( pName[2] ) ) << 16 ) |
           ( uint32_t( uint8_t( pName[3] ) ) << 24 );
}

static constexpr uint32_t k3DDMagic = Fourcc( ".3DD" );
static constexpr uint32_t k2DMMagic = Fourcc( ".2DM" );
static constexpr uint32_t k3DGMagic = Fourcc( ".3DG" );
static constexpr uint32_t kRelocationMagic = Fourcc( "REAL" );
static constexpr uint32_t kHashMagic = Fourcc( "HASH" );
static constexpr uint32_t kPrimitiveMagic = Fourcc( "PRIM" );
static constexpr uint32_t kGeometryMagic = Fourcc( "GEOM" );
static constexpr uint32_t kVertexBufferMagic = Fourcc( "DXVB" );
static constexpr uint32_t kIndexBufferMagic = Fourcc( "DXIB" );

static const std::string kHashEntryLayout = "qdd";
static const std::string kInstanceLayout =
    Repeat( "d", 19 ) + "ww" + Repeat( "d", 20 );
static const std::string kHierarchyNodeLayout = "ddwwd";
static const std::string kMaterialLayout = "wwddd" + Repeat( "b", 12 ) + "d" +
                                           Repeat( "b", 20 ) + "ddd" +
                                           Repeat( "b", 4 ) + "ddd";
static const std::string kMaterialParameterLayout = "ddq" + Repeat( "b", 0x30 );
static const std::string kMaterialLayerLayout =
    "ddd" + Repeat( "b", 4 ) + Repeat( "qqd" + Repeat( "b", 8 ) + "d", 8 );
static const std::string kPrimitiveLayout = "dddddd"
                                            "bbww"
                                            "bb"
                                            "dddd" +
                                            Repeat( "b", 0x38 ) + "dddd";
static const std::string kGeometryBufferLayout = "dddddd"
                                                 "wbbd" +
                                                 Repeat( "b", 0x20 );

struct RenderSection {
    uint32_t Type = 0u;
    uint16_t VersionMajor = 0u;
    uint16_t VersionMinor = 0u;
    std::vector<uint8_t> Data; // past the 0x10 byte header
    std::vector<RenderSection> Children;

    uint32_t OldOffset = 0u;
    uint32_t OldSize = 0u;
    uint32_t NewOffset = 0u;
    bool bDropped = false;
};

static bool ParseSections( const uint8_t *pFile,
                           const uint32_t begin,
                           const uint32_t end,
                           std::vector<RenderSection> &outSections,
                           std::string &outError ) {
    uint32_t cursor = begin;
    while ( cursor + kHeaderSize <= end ) {
        const uint8_t *pHeader = pFile + cursor;
        RenderSection section;
        section.Type = ReadBE32( pHeader );
        section.VersionMajor = ReadBE16( pHeader + 4 );
        section.VersionMinor = ReadBE16( pHeader + 6 );
        section.OldOffset = cursor;
        section.OldSize = ReadBE32( pHeader + 8 );
        const uint32_t dataSize = ReadBE32( pHeader + 12 );
        if ( section.OldSize < kHeaderSize || dataSize < kHeaderSize ||
             dataSize > section.OldSize || cursor + section.OldSize > end ) {
            outError = "corrupt section table";
            return false;
        }

        section.Data.assign( pHeader + kHeaderSize, pHeader + dataSize );
        if ( !ParseSections( pFile, cursor + dataSize, cursor + section.OldSize,
                             section.Children, outError ) ) {
            return false;
        }
        outSections.push_back( std::move( section ) );
        cursor += section.OldSize;
    }

    if ( cursor != end ) {
        outError = "trailing bytes in a section";
        return false;
    }
    return true;
}

static void CollectSections( std::vector<RenderSection> &sections,
                             std::vector<RenderSection *> &outSections ) {
    for ( RenderSection &section : sections ) {
        outSections.push_back( &section );
        CollectSections( section.Children, outSections );
    }
}

static void WriteSections( std::vector<RenderSection> &sections,
                           std::vector<uint8_t> &out ) {
    for ( RenderSection &section : sections ) {
        if ( section.bDropped ) {
            continue;
        }

        section.NewOffset = uint32_t( out.size() );
        out.resize( out.size() + kHeaderSize );
        out.insert( out.end(), section.Data.begin(), section.Data.end() );
        WriteSections( section.Children, out );

        uint8_t *pHeader = out.data() + section.NewOffset;
        WriteLE32( pHeader, section.Type );
        pHeader[4] = uint8_t( section.VersionMajor );
        pHeader[5] = uint8_t( section.VersionMajor >> 8 );
        pHeader[6] = uint8_t( section.VersionMinor );
        pHeader[7] = uint8_t( section.VersionMinor >> 8 );
        WriteLE32( pHeader + 8, uint32_t( out.size() ) - section.NewOffset );
        WriteLE32( pHeader + 12,
                   kHeaderSize + uint32_t( section.Data.size() ) );
    }
}

// Old file offset -> new file offset, through the innermost section holding it
static bool RemapOffset( const std::vector<RenderSection *> &sections,
                         const uint32_t oldOffset,
                         uint32_t &outNewOffset ) {
    const RenderSection *pBest = nullptr;
    for ( const RenderSection *pSection : sections ) {
        if ( oldOffset >= pSection->OldOffset &&
             oldOffset < pSection->OldOffset + pSection->OldSize ) {
            pBest = pSection;
        }
    }

    if ( oldOffset < kHeaderSize ) {
        outNewOffset = oldOffset;
        return true;
    }
    if ( pBest == nullptr || pBest->bDropped ) {
        return false;
    }
    outNewOffset = pBest->NewOffset + ( oldOffset - pBest->OldOffset );
    return true;
}

using LeafConverter = std::function<bool( RenderSection &, std::string & )>;

static bool ConvertRenderFile(
    const uint8_t *pXbox,
    const size_t size,
    const uint32_t magic,
    const std::function<bool( std::vector<RenderSection> &, std::string & )>
        &prepare,
    const LeafConverter &convertLeaf,
    std::vector<uint8_t> &outPC,
    std::string &outError ) {
    outPC.clear();
    if ( size < kHeaderSize || ReadBE32( pXbox + 12 ) != magic ) {
        outError = "unexpected render file type";
        return false;
    }

    const uint32_t fileSize = ReadBE32( pXbox + 8 );
    if ( fileSize > size || fileSize < kHeaderSize ) {
        outError = "render file larger than its bank entry";
        return false;
    }

    std::vector<RenderSection> sections;
    if ( !ParseSections( pXbox, kHeaderSize, fileSize, sections, outError ) ) {
        return false;
    }

    std::vector<RenderSection *> allSections;
    CollectSections( sections, allSections );

    std::vector<uint32_t> relocations;
    RenderSection *pRelocations = nullptr;
    for ( RenderSection *pSection : allSections ) {
        if ( pSection->Type == kRelocationMagic ) {
            pRelocations = pSection;
            for ( size_t i = 0; i + 4u <= pSection->Data.size(); i += 4u ) {
                relocations.push_back( ReadBE32( pSection->Data.data() + i ) );
            }
        }
    }

    // Converters read big endian pointers, so this runs before any swap.
    if ( prepare && !prepare( sections, outError ) ) {
        return false;
    }

    for ( RenderSection *pSection : allSections ) {
        if ( pSection->bDropped ) {
            continue;
        }
        if ( pSection->Type == kRelocationMagic ) {
            if ( !SwapFields( pSection->Data.data(), pSection->Data.size(), "",
                              false ) ) {
                outError = "misaligned relocation table";
                return false;
            }
            continue;
        }
        if ( pSection->Children.empty() && !pSection->Data.empty() &&
             !convertLeaf( *pSection, outError ) ) {
            return false;
        }
        if ( !pSection->Children.empty() && !pSection->Data.empty() ) {
            outError = "container section with a payload";
            return false;
        }
    }

    outPC.assign( pXbox, pXbox + kHeaderSize );
    SwapInPlace16( outPC.data() );
    SwapInPlace16( outPC.data() + 2 );
    SwapInPlace32( outPC.data() + 4 );
    SwapInPlace32( outPC.data() + 12 );
    WriteSections( sections, outPC );
    WriteLE32( outPC.data() + 8, uint32_t( outPC.size() ) );

    // Every relocated field holds a file offset: move both the field and the
    // offset it holds to where their sections now sit.
    if ( pRelocations != nullptr ) {
        uint8_t *pTable = outPC.data() + pRelocations->NewOffset + kHeaderSize;
        for ( size_t i = 0; i < relocations.size(); i++ ) {
            if ( relocations[i] == 0u ) {
                continue;
            }

            uint32_t field = 0u;
            if ( !RemapOffset( allSections, relocations[i], field ) ||
                 field + 4u > outPC.size() ) {
                outError = "relocation outside of any section";
                return false;
            }

            const uint32_t pointer = ReadLE32( outPC.data() + field );
            uint32_t newPointer = 0u;
            if ( pointer != 0u &&
                 !RemapOffset( allSections, pointer, newPointer ) ) {
                outError = "pointer outside of any section";
                return false;
            }
            WriteLE32( outPC.data() + field, newPointer );
            WriteLE32( pTable + i * 4u, field );
        }
    }
    return true;
}

static bool ConvertLeafWithLayout( RenderSection &section,
                                   const std::string &layout,
                                   const bool bRepeat,
                                   std::string &outError ) {
    if ( !SwapFields( section.Data.data(), section.Data.size(), layout,
                      bRepeat ) ) {
        outError = "section size does not fit its layout";
        return false;
    }
    return true;
}

bool ConvertXbox3DD( const uint8_t *pXbox,
                     const size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    auto convertLeaf = []( RenderSection &section, std::string &outError ) {
        switch ( section.Type ) {
        case Fourcc( "MBNK" ):
        case kHashMagic:
            return ConvertLeafWithLayout( section, kHashEntryLayout, true,
                                          outError );
        case Fourcc( "OBJ." ):
            return ConvertLeafWithLayout( section, "", false, outError );
        case Fourcc( "INS." ):
            return ConvertLeafWithLayout( section, kInstanceLayout, false,
                                          outError );
        case Fourcc( "HIE." ):
            return ConvertLeafWithLayout( section, kHierarchyNodeLayout, false,
                                          outError );
        default:
            outError = "unknown .3DD section";
            return false;
        }
    };
    return ConvertRenderFile( pXbox, size, k3DDMagic, nullptr, convertLeaf,
                              outPC, outError );
}

bool ConvertXbox2DM( const uint8_t *pXbox,
                     const size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    auto convertLeaf = []( RenderSection &section, std::string &outError ) {
        switch ( section.Type ) {
        case kHashMagic:
            return ConvertLeafWithLayout( section, kHashEntryLayout, true,
                                          outError );
        case Fourcc( "MAT." ):
            return ConvertLeafWithLayout( section, kMaterialLayout, false,
                                          outError );
        case Fourcc( "PAR." ):
            // Generic parameters only: {type, format, size, VS} + float data
            if ( section.Data.size() < 4u ||
                 ReadBE32( section.Data.data() ) != 2u ) {
                outError = "unsupported material parameter type";
                return false;
            }
            return ConvertLeafWithLayout( section, kMaterialParameterLayout,
                                          false, outError );
        case Fourcc( "LAY." ):
            return ConvertLeafWithLayout( section, kMaterialLayerLayout, false,
                                          outError );
        default:
            outError = "unknown .2DM section";
            return false;
        }
    };
    return ConvertRenderFile( pXbox, size, k2DMMagic, nullptr, convertLeaf,
                              outPC, outError );
}

// Geometry -------------------------------------------------------------------

static constexpr uint32_t kGeometryBufferSize = 0x40u;
static constexpr uint32_t kGeometryBufferDataOffset = 0x18u;
static constexpr uint32_t kPrimitiveFixedSize = 0x78u;
static constexpr uint32_t kPrimitiveTypeOffset = 0x04u;
static constexpr uint32_t kPrimitiveIndexBufferOffset = 0x08u;
static constexpr uint32_t kPrimitiveVertexBufferOffset = 0x0cu;
static constexpr uint32_t kPrimitiveBonesBufferOffset = 0x10u;
static constexpr uint32_t kPrimitiveIndexTypeOffset = 0x1cu;
static constexpr uint32_t kPrimitiveVertexOffsetOffset = 0x20u;
static constexpr uint32_t kPrimitiveNumVertexOffset = 0x24u;
static constexpr uint32_t kPrimitiveIndexOffsetOffset = 0x28u;
static constexpr uint32_t kPrimitiveNumIndexOffset = 0x2cu;
static constexpr uint32_t kPrimitiveStreamsOffset = 0x30u;
static constexpr uint32_t kPrimitiveNumAttributesOffset = 0x64u;
static constexpr uint32_t kNumVertexStreams = 13u;
// Streams after BoneWeight are never sized by the engine
static constexpr uint32_t kNumSizedVertexStreams = 9u;
static constexpr uint32_t kPrimitiveTriangleStrip = 4u;
static constexpr uint16_t kRestartIndex = 0xffffu;

// eVertexAttributeFormat (source/render/render_api.h)
enum : uint8_t {
    kFormatFloat3 = 0x0,
    kFormatColor = 0x2,
    kFormatNormalDec3N = 0x9,
    kFormatNormalHalf4 = 0xb,
    kFormatTexcoordFloat2 = 0xc,
    kFormatTexcoordHalf2 = 0xe,
    kFormatBoneIndex = 0x11,
    kFormatTangentDec3N = 0x16,
};

static uint8_t GetPCFormat( const uint8_t xboxFormat ) {
    switch ( xboxFormat ) {
    case kFormatNormalHalf4:
        return kFormatNormalDec3N;
    case kFormatTexcoordHalf2:
        return kFormatTexcoordFloat2;
    default:
        return xboxFormat;
    }
}

static uint32_t GetFormatSize( const uint8_t format ) {
    switch ( format ) {
    case kFormatFloat3:
        return 12u;
    case kFormatColor:
    case kFormatNormalDec3N:
    case kFormatTexcoordHalf2:
    case kFormatBoneIndex:
    case kFormatTangentDec3N:
        return 4u;
    case kFormatNormalHalf4:
    case kFormatTexcoordFloat2:
        return 8u;
    default:
        return 0u;
    }
}

static float HalfToFloat( const uint16_t half ) {
    const uint32_t sign = uint32_t( half >> 15 ) << 31;
    const uint32_t exponent = ( half >> 10 ) & 0x1fu;
    const uint32_t mantissa = half & 0x3ffu;

    float value = 0.0f;
    if ( exponent == 0u ) {
        value = std::ldexp( float( mantissa ), -24 );
    } else if ( exponent == 0x1fu ) {
        value = mantissa == 0u ? INFINITY : NAN;
    } else {
        value = std::ldexp( float( mantissa | 0x400u ), int( exponent ) - 25 );
    }
    return sign != 0u ? -value : value;
}

static uint32_t PackDec3N( const float x, const float y, const float z ) {
    auto quantize = []( const float value ) {
        const float clamped = std::isnan( value )
                                  ? 0.0f
                                  : std::min( 1.0f, std::max( -1.0f, value ) );
        return uint32_t( int32_t( std::lround( clamped * 511.0f ) ) ) & 0x3ffu;
    };
    return quantize( x ) | ( quantize( y ) << 10 ) | ( quantize( z ) << 20 );
}

static void AppendLE32( std::vector<uint8_t> &out, const uint32_t value ) {
    const uint8_t bytes[4] = { uint8_t( value ), uint8_t( value >> 8 ),
                               uint8_t( value >> 16 ), uint8_t( value >> 24 ) };
    out.insert( out.end(), bytes, bytes + 4 );
}

static void AppendFloat( std::vector<uint8_t> &out, const float value ) {
    uint32_t bits = 0u;
    memcpy( &bits, &value, sizeof( bits ) );
    AppendLE32( out, bits );
}

static bool ConvertVertexStream( const uint8_t *pSource,
                                 const uint8_t format,
                                 const uint32_t numElements,
                                 std::vector<uint8_t> &out ) {
    for ( uint32_t i = 0; i < numElements; i++ ) {
        switch ( format ) {
        case kFormatFloat3:
            for ( uint32_t j = 0; j < 3u; j++ ) {
                AppendLE32( out, ReadBE32( pSource + i * 12u + j * 4u ) );
            }
            break;
        case kFormatColor:
        case kFormatTangentDec3N:
        case kFormatNormalDec3N:
            AppendLE32( out, ReadBE32( pSource + i * 4u ) );
            break;
        case kFormatTexcoordFloat2:
            AppendLE32( out, ReadBE32( pSource + i * 8u ) );
            AppendLE32( out, ReadBE32( pSource + i * 8u + 4u ) );
            break;
        case kFormatTexcoordHalf2:
            AppendFloat( out, HalfToFloat( ReadBE16( pSource + i * 4u ) ) );
            AppendFloat( out,
                         HalfToFloat( ReadBE16( pSource + i * 4u + 2u ) ) );
            break;
        case kFormatNormalHalf4: {
            const uint8_t *pNormal = pSource + i * 8u;
            AppendLE32( out,
                        PackDec3N( HalfToFloat( ReadBE16( pNormal ) ),
                                   HalfToFloat( ReadBE16( pNormal + 2 ) ),
                                   HalfToFloat( ReadBE16( pNormal + 4 ) ) ) );
            break;
        }
        default:
            return false;
        }
    }
    return true;
}

static void AlignTo16( std::vector<uint8_t> &data ) {
    data.resize( ( data.size() + 15u ) & ~size_t( 15u ), 0u );
}

// {header, DataOffset bytes of padding, payload}: returns the payload and
// leaves a swapped header with no padding in 'outBuffer'
static bool SplitGeometryBuffer( const std::vector<uint8_t> &data,
                                 std::vector<uint8_t> &outBuffer,
                                 const uint8_t *&outPayload,
                                 size_t &outPayloadSize ) {
    if ( data.size() < kGeometryBufferSize ) {
        return false;
    }

    const uint32_t padding =
        ReadBE16( data.data() + kGeometryBufferDataOffset );
    if ( kGeometryBufferSize + padding > data.size() ) {
        return false;
    }

    outBuffer.assign( data.begin(), data.begin() + kGeometryBufferSize );
    SwapFields( outBuffer.data(), outBuffer.size(), kGeometryBufferLayout,
                false );
    outBuffer[kGeometryBufferDataOffset] = 0u;
    outBuffer[kGeometryBufferDataOffset + 1] = 0u;

    outPayload = data.data() + kGeometryBufferSize + padding;
    outPayloadSize = data.size() - kGeometryBufferSize - padding;
    return true;
}

static void JoinRestartStrips( const std::vector<uint16_t> &indices,
                               std::vector<uint16_t> &outIndices ) {
    std::vector<uint16_t> strip;
    auto flush = [&]() {
        if ( strip.empty() ) {
            return;
        }
        if ( !outIndices.empty() ) {
            // Degenerate triangles; the next strip must start on an even index
            // to keep its winding
            outIndices.push_back( outIndices.back() );
            outIndices.push_back( strip.front() );
            if ( outIndices.size() % 2u != 0u ) {
                outIndices.push_back( strip.front() );
            }
        }
        outIndices.insert( outIndices.end(), strip.begin(), strip.end() );
        strip.clear();
    };

    for ( const uint16_t index : indices ) {
        if ( index == kRestartIndex ) {
            flush();
        } else {
            strip.push_back( index );
        }
    }
    flush();
}

static bool ConvertPrimitive( RenderSection &primitive,
                              RenderSection &vertexBuffer,
                              RenderSection &indexBuffer,
                              std::string &outError ) {
    std::vector<uint8_t> &data = primitive.Data;
    if ( data.size() < kPrimitiveFixedSize ) {
        outError = "PRIM too small";
        return false;
    }

    const uint32_t type = ReadBE32( data.data() + kPrimitiveTypeOffset );
    const uint32_t numVertex =
        ReadBE32( data.data() + kPrimitiveNumVertexOffset );
    const uint32_t numIndex =
        ReadBE32( data.data() + kPrimitiveNumIndexOffset );
    if ( type != kPrimitiveTriangleStrip ||
         ReadBE16( data.data() + kPrimitiveIndexTypeOffset ) != 1u ||
         ReadBE32( data.data() + kPrimitiveBonesBufferOffset ) != 0u ||
         ReadBE32( data.data() + kPrimitiveVertexOffsetOffset ) != 0u ||
         ReadBE32( data.data() + kPrimitiveIndexOffsetOffset ) != 0u ) {
        outError = "unsupported primitive (not a 16 bit strip with its own "
                   "buffers)";
        return false;
    }

    // Vertices: one block per attribute, in stream order
    std::vector<uint8_t> vertexHeader;
    const uint8_t *pVertices = nullptr;
    size_t verticesSize = 0u;
    if ( !SplitGeometryBuffer( vertexBuffer.Data, vertexHeader, pVertices,
                               verticesSize ) ) {
        outError = "corrupt vertex buffer";
        return false;
    }

    uint8_t *pStreams = data.data() + kPrimitiveStreamsOffset;
    std::vector<uint32_t> xboxOffsets, pcOffsets;
    std::vector<uint8_t> vertices;
    uint32_t xboxOffset = 0u;
    for ( uint32_t stream = 0; stream < kNumVertexStreams; stream++ ) {
        const uint8_t number = pStreams[stream * 4u];
        const uint8_t format = pStreams[stream * 4u + 1u];
        pStreams[stream * 4u + 1u] = GetPCFormat( format );
        if ( number == 0u ) {
            continue;
        }

        const uint32_t size = GetFormatSize( format );
        if ( stream >= kNumSizedVertexStreams || size == 0u ) {
            outError =
                "unsupported vertex stream format " + std::to_string( format );
            return false;
        }

        for ( uint8_t i = 0; i < number; i++ ) {
            if ( xboxOffset + uint64_t( size ) * numVertex > verticesSize ) {
                outError = "vertex stream past the vertex buffer";
                return false;
            }

            xboxOffsets.push_back( xboxOffset );
            pcOffsets.push_back( uint32_t( vertices.size() ) );
            if ( !ConvertVertexStream( pVertices + xboxOffset, format,
                                       numVertex, vertices ) ) {
                outError =
                    "cannot convert vertex format " + std::to_string( format );
                return false;
            }
            xboxOffset += size * numVertex;
        }
    }

    const uint32_t numAttributes = uint32_t( xboxOffsets.size() );
    if ( kPrimitiveFixedSize + numAttributes * 4u > data.size() ) {
        outError = "PRIM too small for its attribute offsets";
        return false;
    }
    for ( uint32_t i = 0; i < numAttributes; i++ ) {
        if ( ReadBE32( data.data() + kPrimitiveFixedSize + i * 4u ) !=
             xboxOffsets[i] ) {
            outError = "vertex stream offsets do not match their formats";
            return false;
        }
    }

    // Indices: restart strips -> one strip with degenerate triangles
    std::vector<uint8_t> indexHeader;
    const uint8_t *pIndices = nullptr;
    size_t indicesSize = 0u;
    if ( !SplitGeometryBuffer( indexBuffer.Data, indexHeader, pIndices,
                               indicesSize ) ||
         size_t( numIndex ) * 2u > indicesSize ) {
        outError = "corrupt index buffer";
        return false;
    }

    std::vector<uint16_t> xboxIndices( numIndex );
    for ( uint32_t i = 0; i < numIndex; i++ ) {
        xboxIndices[i] = ReadBE16( pIndices + i * 2u );
        if ( xboxIndices[i] != kRestartIndex && xboxIndices[i] >= numVertex ) {
            outError = "index past the vertex buffer";
            return false;
        }
    }
    std::vector<uint16_t> pcIndices;
    JoinRestartStrips( xboxIndices, pcIndices );

    vertexBuffer.Data = vertexHeader;
    vertexBuffer.Data.insert( vertexBuffer.Data.end(), vertices.begin(),
                              vertices.end() );
    AlignTo16( vertexBuffer.Data );

    indexBuffer.Data = indexHeader;
    for ( const uint16_t index : pcIndices ) {
        indexBuffer.Data.push_back( uint8_t( index ) );
        indexBuffer.Data.push_back( uint8_t( index >> 8 ) );
    }
    AlignTo16( indexBuffer.Data );

    // Fixed part, then the PC attribute offsets; the bytes past them are
    // runtime junk, identical on both platforms.
    SwapFields( data.data(), kPrimitiveFixedSize, kPrimitiveLayout, false );
    WriteLE32( data.data() + kPrimitiveNumIndexOffset,
               uint32_t( pcIndices.size() ) );
    data[kPrimitiveNumAttributesOffset] = 0u;
    for ( uint32_t i = 0; i < numAttributes; i++ ) {
        WriteLE32( data.data() + kPrimitiveFixedSize + i * 4u, pcOffsets[i] );
    }
    return true;
}

bool ConvertXbox3DG( const uint8_t *pXbox,
                     const size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    std::vector<RenderSection *> allSections;
    std::vector<RenderSection *> convertedSections;
    auto prepare = [&]( std::vector<RenderSection> &sections,
                        std::string &outError ) {
        CollectSections( sections, allSections );

        // The Xbox toolchain closes some GEOA with an extra, empty GEOM
        for ( RenderSection *pSection : allSections ) {
            if ( pSection->Type == kGeometryMagic && pSection->Data.empty() &&
                 pSection->Children.empty() ) {
                pSection->bDropped = true;
            }
        }

        auto findSection = [&]( const uint32_t offset,
                                const uint32_t type ) -> RenderSection * {
            for ( RenderSection *pSection : allSections ) {
                if ( pSection->OldOffset == offset && pSection->Type == type ) {
                    return pSection;
                }
            }
            return nullptr;
        };

        std::vector<RenderSection *> converted;
        for ( RenderSection *pSection : allSections ) {
            if ( pSection->Type != kPrimitiveMagic ) {
                continue;
            }

            const std::vector<uint8_t> &data = pSection->Data;
            if ( data.size() < kPrimitiveFixedSize ) {
                outError = "PRIM too small";
                return false;
            }
            RenderSection *pVertexBuffer = findSection(
                ReadBE32( data.data() + kPrimitiveVertexBufferOffset ),
                kVertexBufferMagic );
            RenderSection *pIndexBuffer = findSection(
                ReadBE32( data.data() + kPrimitiveIndexBufferOffset ),
                kIndexBufferMagic );
            if ( pVertexBuffer == nullptr || pIndexBuffer == nullptr ||
                 std::find( converted.begin(), converted.end(),
                            pVertexBuffer ) != converted.end() ||
                 std::find( converted.begin(), converted.end(),
                            pIndexBuffer ) != converted.end() ) {
                outError = "PRIM buffers are missing or shared";
                return false;
            }

            if ( !ConvertPrimitive( *pSection, *pVertexBuffer, *pIndexBuffer,
                                    outError ) ) {
                return false;
            }
            converted.push_back( pVertexBuffer );
            converted.push_back( pIndexBuffer );
            converted.push_back( pSection );
        }

        for ( RenderSection *pSection : allSections ) {
            if ( ( pSection->Type == kVertexBufferMagic ||
                   pSection->Type == kIndexBufferMagic ) &&
                 std::find( converted.begin(), converted.end(), pSection ) ==
                     converted.end() ) {
                outError = "geometry buffer without a primitive";
                return false;
            }
        }

        // Little endian already: the generic pass must skip them
        convertedSections = converted;
        return true;
    };

    auto convertLeaf = [&]( RenderSection &section, std::string &outError ) {
        if ( std::find( convertedSections.begin(), convertedSections.end(),
                        &section ) != convertedSections.end() ) {
            return true;
        }
        switch ( section.Type ) {
        case kHashMagic:
            return ConvertLeafWithLayout( section, kHashEntryLayout, true,
                                          outError );
        default:
            outError = "unknown .3DG section";
            return false;
        }
    };

    return ConvertRenderFile( pXbox, size, k3DGMagic, prepare, convertLeaf,
                              outPC, outError );
}
