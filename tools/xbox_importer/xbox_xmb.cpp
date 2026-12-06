#include "shared.h"
#include "xbox_xmb.h"

#include "big_endian.h"
#include "core/ed_xmb.h"

static constexpr size_t kHeaderSize = 0x1cu;

bool ConvertXboxXMB( const uint8_t *pXbox,
                     const size_t size,
                     std::vector<uint8_t> &outPC,
                     std::string &outError ) {
    if ( size < kHeaderSize || memcmp( pXbox, "XMBF", 4 ) != 0 ) {
        outError = "not an XMBF document";
        return false;
    }

    const uint32_t stringPool = ReadBE32( pXbox + 0x08 );
    const uint32_t nodeTable = ReadBE32( pXbox + 0x0c );
    const uint32_t dataBase = ReadBE32( pXbox + 0x10 );

    if ( pXbox[0x0b] == 0u || nodeTable < kHeaderSize || nodeTable > dataBase ||
         dataBase > size || stringPool > size ) {
        outError = "unexpected XMBF layout";
        return false;
    }

    outPC.assign( pXbox, pXbox + size );
    const edXMBNode root( outPC.data() );
    if ( !root.isValid() ) {
        outError = "XMBF swap failed";
        return false;
    }
    return true;
}
