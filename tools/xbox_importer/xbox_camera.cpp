#include "shared.h"
#include "xbox_camera.h"

#include "field_layout.h"

// CameraVehicle::load (FUN_008d2b60): the record grows with its version
static constexpr uint32_t kVersionOffset = 0xb8u;
static constexpr uint32_t kVersionBumps = 0x186abu;
static constexpr uint32_t kVersionBrake = 0x186acu;
static constexpr uint32_t kVersionBrakeInertia = 0x186adu;

static const std::string kSpringLayout = "www" + Repeat( "b", 6 );
static const std::string kCameraLayout =
    Repeat( "d", 6 ) + Repeat( "d", 32 ) + Repeat( "d", 8 ) + "ddd" +
    Repeat( "b", 16 ) // name
    + "d" + Repeat( "d", 24 ) + "d" + Repeat( "b", 8 ) + "dddd" + "d" +
    Repeat( "d", 7 ) + "d" + Repeat( "d", 7 ) // follow, follow fast
    + Repeat( "d", 9 ) + Repeat( kSpringLayout, 4 ) +
    Repeat( "b", 8 ) // FOV lerp, shake
    + Repeat( "d", 8 );
static const std::string kBumpsLayout = Repeat( "d", 9 );
static const std::string kBikeLayout = Repeat( "b", 12 ) + Repeat( "d", 6 );
static const std::string kBrakeLayout = Repeat( "d", 7 );
static const std::string kBrakeInertiaLayout = "d";

static bool SwapDwords( std::vector<uint8_t> &data,
                        const size_t offset,
                        const size_t count ) {
    if ( offset + count * 4u > data.size() ) {
        return false;
    }
    for ( size_t i = 0; i < count; i++ ) {
        SwapInPlace32( data.data() + offset + i * 4u );
    }
    return true;
}

static bool SwapLayout( std::vector<uint8_t> &data,
                        size_t &cursor,
                        const std::string &layout ) {
    size_t layoutSize = 0u;
    for ( const char field : layout ) {
        layoutSize += ( field == 'q' )   ? 8u
                      : ( field == 'd' ) ? 4u
                      : ( field == 'w' ) ? 2u
                                         : 1u;
    }
    if ( cursor + layoutSize > data.size() ||
         !SwapFields( data.data() + cursor, layoutSize, layout, false ) ) {
        return false;
    }
    cursor += layoutSize;
    return true;
}

bool ConvertXboxCameraDB( const uint8_t *pXbox,
                          const size_t size,
                          std::vector<uint8_t> &outPC,
                          std::string &outError ) {
    outPC.assign( pXbox, pXbox + size );
    if ( size < 8u ) {
        outError = "camera database too small";
        return false;
    }

    // {numTransitions, offset of the transitions}, transitions,
    // {numEntries, offset of the entries}, entries {car, numCameras, pointer},
    // one pointer per camera, then the cameras
    const uint32_t numTransitions = ReadBE32( pXbox );
    const uint32_t transitionsOffset = ReadBE32( pXbox + 4 );
    const size_t entriesHeader = 8u + size_t( numTransitions ) * 4u;
    if ( transitionsOffset != 8u || entriesHeader + 8u > size ) {
        outError = "unexpected camera transition table";
        return false;
    }

    const uint32_t numEntries = ReadBE32( pXbox + entriesHeader );
    const uint32_t entriesOffset = ReadBE32( pXbox + entriesHeader + 4u );
    if ( entriesOffset != entriesHeader + 8u ||
         entriesOffset + size_t( numEntries ) * 12u > size ) {
        outError = "unexpected camera entry table";
        return false;
    }

    size_t numCameras = 0u;
    for ( uint32_t i = 1; i < numEntries; i++ ) {
        const int32_t count =
            int32_t( ReadBE32( pXbox + entriesOffset + i * 12u + 4u ) );
        numCameras += count > 0 ? size_t( count ) : 0u;
    }

    const size_t camerasOffset =
        entriesOffset + size_t( numEntries ) * 12u + numCameras * 4u;
    if ( !SwapDwords( outPC, 0u, camerasOffset / 4u ) ) {
        outError = "truncated camera tables";
        return false;
    }

    size_t cursor = camerasOffset;
    for ( size_t i = 0; i < numCameras; i++ ) {
        if ( cursor + kVersionOffset + 4u > size ) {
            outError = "truncated camera";
            return false;
        }

        const uint32_t version = ReadBE32( pXbox + cursor + kVersionOffset );
        bool bValid = SwapLayout( outPC, cursor, kCameraLayout );
        if ( bValid && version >= kVersionBumps ) {
            bValid = SwapLayout( outPC, cursor, kBumpsLayout );
        }
        bValid = bValid && SwapLayout( outPC, cursor, kBikeLayout );
        if ( bValid && version >= kVersionBrake ) {
            bValid = SwapLayout( outPC, cursor, kBrakeLayout );
        }
        if ( bValid && version >= kVersionBrakeInertia ) {
            bValid = SwapLayout( outPC, cursor, kBrakeInertiaLayout );
        }
        if ( !bValid ) {
            outError = "truncated camera";
            return false;
        }
    }

    if ( cursor != size ) {
        outError = "trailing bytes after the cameras";
        return false;
    }
    return true;
}
