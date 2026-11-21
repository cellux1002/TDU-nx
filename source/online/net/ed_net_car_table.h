#pragma once

#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

// Car data the server needs for the eBay filters and sorts, built by the asset
// extractor
namespace edNetCarTable {
    static constexpr const char *kFileName = "car_table.txt";
    static constexpr const char *kHeader = "OpenTDU car table 2";
    static constexpr uint32_t kNumPacks = 3;

    struct Entry {
        int32_t CarID = -1;
        uint64_t BrandHash = 0ull; // TDU_Brands Manufacturer_ID
        bool bBike = false;
        std::string Group;
        uint64_t Packs[kNumPacks] = {};
        std::string Name; // GetFullCarName

        int32_t getUpgradeLevel( const uint64_t packHashcode ) const {
            for ( uint32_t i = 0; i < kNumPacks; i++ ) {
                if ( packHashcode != 0ull && Packs[i] == packHashcode ) {
                    return int32_t( i ) + 2;
                }
            }
            return 1;
        }
    };

    inline bool Write( const char *pPath, const std::vector<Entry> &entries ) {
        std::ofstream file( pPath, std::ios::trunc );
        if ( !file ) {
            return false;
        }
        file << kHeader << '\n';
        for ( const Entry &entry : entries ) {
            file << entry.CarID << ';' << entry.BrandHash << ';'
                 << ( entry.bBike ? 1 : 0 ) << ';' << entry.Group;
            for ( const uint64_t pack : entry.Packs ) {
                file << ';' << pack;
            }
            file << ';' << entry.Name << '\n';
        }
        return bool( file );
    }

    inline bool Read( const char *pPath, std::vector<Entry> &outEntries ) {
        std::ifstream file( pPath );
        std::string line;
        if ( !std::getline( file, line ) || line != kHeader ) {
            return false;
        }

        outEntries.clear();
        while ( std::getline( file, line ) ) {
            std::vector<std::string> fields;
            size_t start = 0;
            while ( fields.size() < 7 ) {
                const size_t end = line.find( ';', start );
                if ( end == std::string::npos ) {
                    break;
                }
                fields.push_back( line.substr( start, end - start ) );
                start = end + 1;
            }
            if ( fields.size() < 7 ) {
                continue;
            }

            Entry entry;
            entry.CarID = atoi( fields[0].c_str() );
            entry.BrandHash = strtoull( fields[1].c_str(), nullptr, 10 );
            entry.bBike = fields[2] == "1";
            entry.Group = fields[3];
            for ( uint32_t i = 0; i < kNumPacks; i++ ) {
                entry.Packs[i] = strtoull( fields[4 + i].c_str(), nullptr, 10 );
            }
            entry.Name = line.substr( start );
            outEntries.push_back( entry );
        }
        return true;
    }
} // namespace edNetCarTable
