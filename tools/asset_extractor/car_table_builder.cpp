#include "asset_extractor.h"
#include "shared.h"
#include "core/crypto/tea.h"
#include "core/logger.h"
#include "filesystem/bank.h"
#include "filesystem/virtual_file_system.h"
#include "online/net/ed_net_car_table.h"

#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

namespace AssetExtractor {
    namespace {
        constexpr const char *kDatabaseFolder = "EURO/BNK/DataBase/";
        constexpr const char *kDataFolder = "opentdu_data/";
        constexpr uint32_t kBankPrefixSize = 8;
        constexpr uint64_t kBikeCategoryHashcode = 0x35da5b5ull;
        constexpr uint32_t kTEAKeysBank[4] = { 0x4FE23C4A, 0x80BAC211,
                                               0x6917BD3A, 0xF0528EBD };

        using StringTable = std::unordered_map<uint64_t, std::string>;

        struct Table {
            std::vector<std::string> Columns;
            std::vector<std::vector<std::string>> Rows;

            int32_t findColumn( const char *pName ) const {
                for ( size_t i = 0; i < Columns.size(); i++ ) {
                    if ( Columns[i] == pName ) {
                        return int32_t( i );
                    }
                }
                return -1;
            }
        };

        bool ReadSections( const std::filesystem::path &path,
                           std::vector<std::vector<uint8_t>> &outSections ) {
            std::ifstream file( path, std::ios::binary );
            if ( !file ) {
                return false;
            }
            const std::vector<uint8_t> data(
                ( std::istreambuf_iterator<char>( file ) ),
                std::istreambuf_iterator<char>() );
            if ( data.size() < kBankPrefixSize + sizeof( BankHeader ) ) {
                return false;
            }

            BankHeader header;
            std::memcpy( &header, data.data() + kBankPrefixSize,
                         sizeof( header ) );
            if ( std::memcmp( header.Magic, "KNAB", 4 ) != 0 ||
                 header.NumEntries <= 0 ) {
                return false;
            }

            const size_t tableOffset =
                kBankPrefixSize + size_t( header.SectionOffsetTable );
            for ( int32_t i = 0; i < header.NumEntries; i++ ) {
                BankSection section;
                const size_t entryOffset = tableOffset + size_t( i ) * 16;
                if ( entryOffset + sizeof( section ) > data.size() ) {
                    return false;
                }
                std::memcpy( &section, data.data() + entryOffset,
                             sizeof( section ) );
                const size_t offset =
                    kBankPrefixSize + size_t( section.Offset );
                if ( section.Size < 0 || offset + section.Size > data.size() ) {
                    return false;
                }
                outSections.emplace_back( data.begin() + offset,
                                          data.begin() + offset +
                                              section.Size );
            }
            return true;
        }

        // Bank::DecryptTEA (FUN_006dde40): each block is XORed with the TEA
        // plaintext of the (still encrypted) block that follows it
        void DecryptSection( std::vector<uint8_t> &section ) {
            const size_t numWords = section.size() / 4;
            std::vector<uint32_t> words( numWords );
            std::memcpy( words.data(), section.data(), numWords * 4 );
            for ( size_t i = 0; i < ( ( section.size() - 8 ) >> 3 ); i++ ) {
                uint32_t pad[2];
                TestDriveTEADecrypt( pad, &words[2 * i + 2], kTEAKeysBank );
                words[2 * i] ^= pad[0];
                words[2 * i + 1] ^= pad[1];
            }
            std::memcpy( section.data(), words.data(), numWords * 4 );
        }

        std::string Utf16ToUtf8( const std::vector<uint8_t> &section ) {
            std::string text;
            text.reserve( section.size() / 2 );
            for ( size_t i = 0; i + 1 < section.size(); i += 2 ) {
                const uint32_t c = section[i] | ( section[i + 1] << 8 );
                if ( c < 0x80 ) {
                    text += char( c );
                } else if ( c < 0x800 ) {
                    text += char( 0xc0 | ( c >> 6 ) );
                    text += char( 0x80 | ( c & 0x3f ) );
                } else {
                    text += char( 0xe0 | ( c >> 12 ) );
                    text += char( 0x80 | ( ( c >> 6 ) & 0x3f ) );
                    text += char( 0x80 | ( c & 0x3f ) );
                }
            }
            return text;
        }

        std::vector<std::string> SplitLines( const std::string &text ) {
            std::vector<std::string> lines;
            size_t start = 0;
            while ( start < text.size() ) {
                size_t end = text.find( '\n', start );
                if ( end == std::string::npos ) {
                    end = text.size();
                }
                std::string line = text.substr( start, end - start );
                if ( !line.empty() && line.back() == '\r' ) {
                    line.pop_back();
                }
                lines.push_back( line );
                start = end + 1;
            }
            return lines;
        }

        // "{Column} type ..." lines, then "// items: n", then ';' rows
        bool ParseTable( const std::string &text,
                         const char *pTableName,
                         Table &outTable ) {
            const std::vector<std::string> lines = SplitLines( text );
            bool bFound = false;
            bool bItems = false;
            for ( const std::string &line : lines ) {
                if ( !bFound ) {
                    bFound = line.rfind( std::string( "{" ) + pTableName + "}",
                                         0 ) == 0;
                    continue;
                }
                if ( line.rfind( "// items", 0 ) == 0 ) {
                    bItems = true;
                    continue;
                }
                if ( !bItems ) {
                    const size_t end = line.find( '}' );
                    if ( line.size() > 1 && line[0] == '{' &&
                         end != std::string::npos ) {
                        outTable.Columns.push_back( line.substr( 1, end - 1 ) );
                    }
                    continue;
                }
                if ( line.empty() || line[0] == '\0' ) {
                    continue;
                }

                std::vector<std::string> row;
                size_t start = 0;
                size_t end = 0;
                while ( ( end = line.find( ';', start ) ) !=
                        std::string::npos ) {
                    row.push_back( line.substr( start, end - start ) );
                    start = end + 1;
                }
                if ( row.size() >= outTable.Columns.size() ) {
                    outTable.Rows.push_back( row );
                }
            }
            return bFound && !outTable.Rows.empty();
        }

        // Localised tables: "{text} hashcode" lines
        void ParseStrings( const std::string &text, StringTable &outStrings ) {
            for ( const std::string &line : SplitLines( text ) ) {
                const size_t end = line.rfind( "} " );
                if ( line.empty() || line[0] != '{' ||
                     end == std::string::npos ) {
                    continue;
                }
                const uint64_t hashcode =
                    strtoull( line.c_str() + end + 2, nullptr, 10 );
                outStrings.emplace( hashcode, line.substr( 1, end - 1 ) );
            }
        }

        bool FindTable( const std::vector<std::string> &texts,
                        const char *pName,
                        Table &outTable ) {
            for ( const std::string &text : texts ) {
                if ( ParseTable( text, pName, outTable ) ) {
                    return true;
                }
            }
            return false;
        }

        uint64_t ToHashcode( const std::string &field ) {
            return strtoull( field.c_str(), nullptr, 10 );
        }

        std::string Lookup( const StringTable &strings,
                            const std::string &field ) {
            const auto it = strings.find( ToHashcode( field ) );
            return ( it != strings.end() ) ? it->second : std::string();
        }

        // Bump when the table content changes
        constexpr uint32_t kCarTableVersion = 1;

        std::filesystem::path GetCarTablePath( const char *pOutputPath ) {
            return std::filesystem::path( pOutputPath ) / kDataFolder /
                   edNetCarTable::kFileName;
        }

        std::filesystem::path GetDatabaseBankPath( const char *pSourcePath,
                                                   const char *pBankName ) {
            std::filesystem::path path = std::filesystem::path( pSourcePath ) /
                                         kDatabaseFolder / pBankName;
#ifdef OTDU_UNIX
            const std::filesystem::path insensitivePath =
                ResolvePathInsensitive( path );
            if ( !insensitivePath.empty() ) {
                path = insensitivePath;
            }
#endif
            return path;
        }

        uint64_t FingerprintDatabaseBanks( const char *pSourcePath ) {
            return FingerprintSourceFiles(
                { GetDatabaseBankPath( pSourcePath, "DB.bnk" ),
                  GetDatabaseBankPath( pSourcePath, "DB_US.bnk" ) } );
        }
    } // namespace

    bool BuildCarTable( const char *pSourcePath, const char *pOutputPath ) {
        const std::filesystem::path dbPath =
            GetDatabaseBankPath( pSourcePath, "DB.bnk" );
        const std::filesystem::path stringsPath =
            GetDatabaseBankPath( pSourcePath, "DB_US.bnk" );

        std::vector<std::vector<uint8_t>> dbSections;
        std::vector<std::vector<uint8_t>> stringSections;
        if ( !ReadSections( dbPath, dbSections ) ||
             !ReadSections( stringsPath, stringSections ) ) {
            OTDU_LOG_ALWAYS( "Car table: cannot read '%s' / '%s'\n",
                             dbPath.string().c_str(),
                             stringsPath.string().c_str() );
            return false;
        }

        std::vector<std::string> texts;
        for ( std::vector<uint8_t> &section : dbSections ) {
            DecryptSection( section );
            texts.emplace_back( section.begin(), section.end() );
        }
        StringTable strings;
        for ( const std::vector<uint8_t> &section : stringSections ) {
            ParseStrings( Utf16ToUtf8( section ), strings );
        }

        Table cars;
        Table brands;
        Table packs;
        if ( !FindTable( texts, "TDU_CarPhysicsData", cars ) ||
             !FindTable( texts, "TDU_Brands", brands ) ||
             !FindTable( texts, "TDU_CarPacks", packs ) ) {
            OTDU_LOG_ALWAYS( "Car table: database tables not found\n" );
            return false;
        }

        const int32_t carRef = cars.findColumn( "REF" );
        const int32_t carBrand = cars.findColumn( "Car_Brand" );
        const int32_t carGroup = cars.findColumn( "Group" );
        const int32_t carCategory = cars.findColumn( "TestDrive_Cat" );
        const int32_t carRealName = cars.findColumn( "Car_RealName" );
        const int32_t carModelName = cars.findColumn( "Model_Name" );
        const int32_t carVersionName = cars.findColumn( "Version_Name" );
        const int32_t carID = cars.findColumn( "ID_Car" );
        const int32_t brandRef = brands.findColumn( "REF" );
        const int32_t brandID = brands.findColumn( "Manufacturer_ID" );
        const int32_t brandName = brands.findColumn( "Manufacturer_Name" );
        const int32_t packCar = packs.findColumn( "Car" );
        const int32_t packColumns[edNetCarTable::kNumPacks] = {
            packs.findColumn( "Pack_1" ), packs.findColumn( "Pack_2" ),
            packs.findColumn( "Pack_3" ) };
        if ( carRef < 0 || carBrand < 0 || carGroup < 0 || carCategory < 0 ||
             carRealName < 0 || carModelName < 0 || carVersionName < 0 ||
             carID < 0 || brandRef < 0 || brandID < 0 || brandName < 0 ||
             packCar < 0 || packColumns[0] < 0 || packColumns[1] < 0 ||
             packColumns[2] < 0 ) {
            OTDU_LOG_ALWAYS( "Car table: unexpected database columns\n" );
            return false;
        }

        std::unordered_map<uint64_t, std::string> brandNames;
        std::unordered_map<uint64_t, uint64_t> brandIDs;
        for ( const std::vector<std::string> &row : brands.Rows ) {
            brandNames[ToHashcode( row[brandRef] )] =
                Lookup( strings, row[brandName] );
            brandIDs[ToHashcode( row[brandRef] )] = ToHashcode( row[brandID] );
        }
        std::unordered_map<uint64_t, const std::vector<std::string> *> carPacks;
        for ( const std::vector<std::string> &row : packs.Rows ) {
            carPacks[ToHashcode( row[packCar] )] = &row;
        }

        std::vector<edNetCarTable::Entry> entries;
        for ( const std::vector<std::string> &row : cars.Rows ) {
            edNetCarTable::Entry entry;
            entry.CarID = atoi( row[carID].c_str() );
            const uint64_t brandRow = ToHashcode( row[carBrand] );
            entry.BrandHash = brandIDs[brandRow];
            entry.bBike =
                ToHashcode( row[carCategory] ) == kBikeCategoryHashcode;
            entry.Group = Lookup( strings, row[carGroup] );

            const auto packIt = carPacks.find( ToHashcode( row[carRef] ) );
            if ( packIt != carPacks.end() ) {
                for ( uint32_t i = 0; i < edNetCarTable::kNumPacks; i++ ) {
                    entry.Packs[i] =
                        ToHashcode( ( *packIt->second )[packColumns[i]] );
                }
            }

            // GetFullCarName (FUN_009a91f0)
            entry.Name = Lookup( strings, row[carRealName] );
            if ( entry.Name.empty() || entry.Name[0] == '?' ) {
                entry.Name.clear();
                const std::string parts[3] = {
                    brandNames[brandRow], Lookup( strings, row[carModelName] ),
                    Lookup( strings, row[carVersionName] ) };
                for ( const std::string &part : parts ) {
                    if ( part.empty() || part == "??" ) {
                        continue;
                    }
                    if ( !entry.Name.empty() ) {
                        entry.Name += ' ';
                    }
                    entry.Name += part;
                }
            }
            entries.push_back( entry );
        }

        const std::filesystem::path outPath = GetCarTablePath( pOutputPath );
        std::error_code errorCode;
        std::filesystem::create_directories( outPath.parent_path(), errorCode );
        if ( !edNetCarTable::Write( outPath.string().c_str(), entries ) ) {
            OTDU_LOG_ALWAYS( "Car table: failed to write '%s'\n",
                             outPath.string().c_str() );
            return false;
        }
        OTDU_LOG_ALWAYS( "Car table: %zu car(s) written to '%s'\n",
                         entries.size(), outPath.string().c_str() );
        WriteGeneratedAssetStamp( outPath, kCarTableVersion,
                                  FingerprintDatabaseBanks( pSourcePath ) );
        return true;
    }

    bool IsCarTableBuilt( const char *pSourcePath, const char *pOutputPath ) {
        std::vector<edNetCarTable::Entry> entries;
        return edNetCarTable::Read(
                   GetCarTablePath( pOutputPath ).string().c_str(), entries ) &&
               !entries.empty() &&
               IsGeneratedAssetStampCurrent(
                   GetCarTablePath( pOutputPath ), kCarTableVersion,
                   FingerprintDatabaseBanks( pSourcePath ) );
    }
} // namespace AssetExtractor
