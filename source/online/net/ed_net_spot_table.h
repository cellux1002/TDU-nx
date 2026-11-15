#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace edNetSpotTable {
    static constexpr uint32_t kMagic = 0x5450534f; // "OSPT"
    static constexpr uint32_t kVersion = 1u;
    static constexpr const char *kFileName = "spot_table.bin";

    struct Header {
        uint32_t Magic = kMagic;
        uint32_t Version = kVersion;
        uint32_t NumSpots = 0u;
        uint32_t Reserved = 0u;
    };

    inline bool Write( const char *pPath,
                       const std::vector<uint64_t> &hashcodes ) {
        std::ofstream file( pPath, std::ios::binary | std::ios::trunc );
        if ( !file ) {
            return false;
        }
        Header header;
        header.NumSpots = uint32_t( hashcodes.size() );
        file.write( reinterpret_cast<const char *>( &header ),
                    sizeof( header ) );
        file.write( reinterpret_cast<const char *>( hashcodes.data() ),
                    std::streamsize( hashcodes.size() * sizeof( uint64_t ) ) );
        return bool( file );
    }

    inline bool Read( const char *pPath, std::vector<uint64_t> &outHashcodes ) {
        std::ifstream file( pPath, std::ios::binary );
        Header header;
        file.read( reinterpret_cast<char *>( &header ), sizeof( header ) );
        if ( !file || header.Magic != kMagic || header.Version != kVersion ) {
            return false;
        }
        outHashcodes.resize( header.NumSpots );
        file.read( reinterpret_cast<char *>( outHashcodes.data() ),
                   std::streamsize( header.NumSpots * sizeof( uint64_t ) ) );
        return bool( file );
    }
} // namespace edNetSpotTable
