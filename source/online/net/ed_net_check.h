#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

class edStore;

namespace edNetCheck {
    static constexpr int32_t kNumModes = 5; // FUN_008292c0 modes 0..4
    static constexpr uint32_t kAddonKeyLength = 20;

    // Check::r_check_phys(int,int,int) (server -> client)
    struct PhysRequest {
        int32_t UserID = 0;
        int32_t Mode = 0;
        int32_t WithAddonKey = 0;

        void write( edStore &out ) const;
        bool parse( edStore &in );
    };

    // Check::a_check_phys_v4(...) (client -> server, FUN_008540e0)
    struct PhysAnswer {
        int32_t UserID = 0;
        int32_t CarID = 0;
        int32_t Mode = 0;
        int32_t WithAddonKey = 0;
        uint64_t PackHashcode = 0ull;
        uint32_t Value = 0u; // packed words, sent as the bits of a float
        int32_t SampleCarID = 0;
        float SamplePeaks[3] = {};
        bool bHasAddonKey = false;
        char AddonKey[kAddonKeyLength] = {};

        bool parse( edStore &in );
    };

    static constexpr uint32_t kMagic = 0x4b43544f; // "OTCK"
    static constexpr uint32_t kVersion = 1u;
    static constexpr const char *kFileName = "check_reference.bin";

    struct Header {
        uint32_t Magic = kMagic;
        uint32_t Version = kVersion;
        uint32_t NumEntries = 0u;
        uint32_t Reserved = 0u;
    };

    struct ReferenceEntry {
        static constexpr uint32_t kFlagSimuMode = 1u; // Hardcore driving

        int32_t CarID = 0;
        uint32_t Flags = 0u;
        uint64_t PackHashcode = 0ull; // 0 = no pack
        uint32_t Values[kNumModes] = {};
        uint32_t Padding = 0u;
    };
    static_assert( sizeof( ReferenceEntry ) == 40, "check_reference.bin" );

    inline bool WriteReference( const char *pPath,
                                const std::vector<ReferenceEntry> &entries ) {
        std::ofstream file( pPath, std::ios::binary | std::ios::trunc );
        if ( !file ) {
            return false;
        }
        Header header;
        header.NumEntries = uint32_t( entries.size() );
        file.write( reinterpret_cast<const char *>( &header ),
                    sizeof( header ) );
        file.write(
            reinterpret_cast<const char *>( entries.data() ),
            std::streamsize( entries.size() * sizeof( ReferenceEntry ) ) );
        return bool( file );
    }

    inline bool ReadReference( const char *pPath,
                               std::vector<ReferenceEntry> &outEntries ) {
        std::ifstream file( pPath, std::ios::binary );
        Header header;
        file.read( reinterpret_cast<char *>( &header ), sizeof( header ) );
        if ( !file || header.Magic != kMagic || header.Version != kVersion ) {
            return false;
        }
        outEntries.resize( header.NumEntries );
        file.read(
            reinterpret_cast<char *>( outEntries.data() ),
            std::streamsize( header.NumEntries * sizeof( ReferenceEntry ) ) );
        return bool( file );
    }
} // namespace edNetCheck
