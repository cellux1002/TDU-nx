#include "shared.h"
#include "xbox_database.h"

#include "big_endian.h"
#include "xbox_bank.h"
#include "xbox_tea.h"

#include <map>

static constexpr const char *kCarIDColumn = "ID_Car";

static std::vector<std::string> SplitLines( const std::string &text ) {
    std::vector<std::string> lines;
    size_t start = 0u;
    while ( start < text.size() ) {
        size_t end = text.find( '\n', start );
        if ( end == std::string::npos ) {
            end = text.size();
        }

        std::string line = text.substr( start, end - start );
        while ( !line.empty() &&
                ( line.back() == '\r' || line.back() == '\0' ) ) {
            line.pop_back();
        }
        lines.push_back( line );
        start = end + 1u;
    }
    return lines;
}

static std::string GetBraceName( const std::string &line ) {
    const size_t close = line.find( '}' );
    return ( close == std::string::npos ) ? std::string()
                                          : line.substr( 1u, close - 1u );
}

static void ParseTable( const std::string &text, DatabaseTable &outTable ) {
    outTable.Text = text;
    for ( const std::string &line : SplitLines( text ) ) {
        if ( line.empty() || line[0] == '\0' ||
             line.compare( 0, 2, "//" ) == 0 ) {
            continue;
        }

        if ( line[0] == '{' ) {
            if ( outTable.Name.empty() ) {
                outTable.Name = GetBraceName( line );
            } else {
                const size_t type =
                    line.find_first_not_of( ' ', line.find( '}' ) + 1u );
                outTable.Columns.push_back( GetBraceName( line ) );
                outTable.ColumnTypes.push_back(
                    type == std::string::npos ? '?' : line[type] );
            }
            continue;
        }

        outTable.Lines.push_back( line );
        const std::string key = line.substr( 0u, line.find( ';' ) );
        if ( outTable.Rows.emplace( key, line ).second ) {
            outTable.RowOrder.push_back( key );
        }
    }
}

static bool ReadDatabase( const std::vector<uint8_t> &bank,
                          const bool bEncrypted,
                          std::vector<DatabaseTable> &outTables,
                          std::string &outError ) {
    outTables.clear();

    std::vector<XboxBankEntry> entries;
    if ( !ReadPCBankEntries( bank, entries, outError ) ) {
        return false;
    }

    for ( const XboxBankEntry &entry : entries ) {
        std::vector<uint8_t> section( bank.begin() + entry.Offset,
                                      bank.begin() + entry.Offset +
                                          entry.Size );
        if ( bEncrypted ) {
            DecryptBankTEA( section.data(), entry.Size );
        }

        DatabaseTable table;
        ParseTable( std::string( section.begin(), section.end() ), table );
        outTables.push_back( table );
    }

    return true;
}

bool ReadXboxDatabase( const std::vector<uint8_t> &pcLayoutBank,
                       std::vector<DatabaseTable> &outTables,
                       std::string &outError ) {
    return ReadDatabase( pcLayoutBank, false, outTables, outError );
}

bool ReadPCDatabase( const std::vector<uint8_t> &bank,
                     std::vector<DatabaseTable> &outTables,
                     std::string &outError ) {
    return ReadDatabase( bank, true, outTables, outError );
}

static std::string UTF16LEToUTF8( const uint8_t *pData, const uint32_t size ) {
    std::string out;
    for ( uint32_t i = 0; i + 1u < size; i += 2u ) {
        uint32_t codepoint = ReadLE16( pData + i );
        if ( codepoint >= 0xd800u && codepoint < 0xdc00u && i + 3u < size ) {
            const uint32_t low = ReadLE16( pData + i + 2u );
            codepoint = 0x10000u + ( ( codepoint - 0xd800u ) << 10 ) +
                        ( low - 0xdc00u );
            i += 2u;
        }

        if ( codepoint == 0xfeffu ) {
            continue;
        }

        if ( codepoint < 0x80u ) {
            out += char( codepoint );
        } else if ( codepoint < 0x800u ) {
            out += char( 0xc0u | ( codepoint >> 6 ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        } else if ( codepoint < 0x10000u ) {
            out += char( 0xe0u | ( codepoint >> 12 ) );
            out += char( 0x80u | ( ( codepoint >> 6 ) & 0x3fu ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        } else {
            out += char( 0xf0u | ( codepoint >> 18 ) );
            out += char( 0x80u | ( ( codepoint >> 12 ) & 0x3fu ) );
            out += char( 0x80u | ( ( codepoint >> 6 ) & 0x3fu ) );
            out += char( 0x80u | ( codepoint & 0x3fu ) );
        }
    }
    return out;
}

bool ReadStringTables( const std::vector<uint8_t> &pcLayoutBank,
                       std::vector<StringTable> &outTables,
                       std::string &outError ) {
    outTables.clear();

    std::vector<XboxBankEntry> entries;
    if ( !ReadPCBankEntries( pcLayoutBank, entries, outError ) ) {
        return false;
    }

    for ( const XboxBankEntry &entry : entries ) {
        const std::string text =
            UTF16LEToUTF8( pcLayoutBank.data() + entry.Offset, entry.Size );

        StringTable table;
        for ( const std::string &line : SplitLines( text ) ) {
            if ( line.compare( 0, 3, "// " ) == 0 && table.Name.empty() ) {
                table.Name = line.substr( 3u );
                continue;
            }

            if ( line.empty() || line[0] != '{' ) {
                continue;
            }

            const size_t close = line.find( '}' );
            if ( close == std::string::npos ) {
                continue;
            }

            std::string hashcode = line.substr( close + 1u );
            hashcode.erase( 0u, hashcode.find_first_not_of( ' ' ) );
            table.Strings.emplace( hashcode, line.substr( 1u, close - 1u ) );
        }
        outTables.push_back( table );
    }

    return true;
}

static std::vector<std::string> SplitRow( const std::string &row ) {
    std::vector<std::string> fields;
    size_t start = 0u;
    while ( true ) {
        const size_t end = row.find( ';', start );
        if ( end == std::string::npos ) {
            break;
        }
        fields.push_back( row.substr( start, end - start ) );
        start = end + 1u;
    }
    return fields;
}

static void AppendLine( std::string &report, const char *pFormat, ... ) {
    char buffer[1024];
    va_list args;
    va_start( args, pFormat );
    vsnprintf( buffer, sizeof( buffer ), pFormat, args );
    va_end( args );
    report += buffer;
}

static void ReportCarRows( const DatabaseTable &xbox,
                           const DatabaseTable &pc,
                           const std::vector<uint32_t> &dlcCarIDs,
                           std::string &report ) {
    const auto column =
        std::find( xbox.Columns.begin(), xbox.Columns.end(), kCarIDColumn );
    if ( column == xbox.Columns.end() ) {
        AppendLine( report, "  (no %s column, cannot map the DLC cars)\n",
                    kCarIDColumn );
        return;
    }

    const size_t carIDIndex = size_t( column - xbox.Columns.begin() );
    for ( const uint32_t carID : dlcCarIDs ) {
        const std::string carIDText = std::to_string( carID );

        bool bFound = false;
        for ( const std::string &key : xbox.RowOrder ) {
            const std::vector<std::string> fields =
                SplitRow( xbox.Rows.at( key ) );
            if ( fields.size() <= carIDIndex ||
                 fields[carIDIndex] != carIDText ) {
                continue;
            }

            bFound = true;
            const auto pcRow = pc.Rows.find( key );
            if ( pcRow == pc.Rows.end() ) {
                AppendLine( report, "  car %5u  row %-11s NEW on PC\n", carID,
                            key.c_str() );
                continue;
            }

            if ( pcRow->second == xbox.Rows.at( key ) ) {
                AppendLine( report, "  car %5u  row %-11s identical\n", carID,
                            key.c_str() );
                continue;
            }

            const std::vector<std::string> pcFields = SplitRow( pcRow->second );
            std::string changed;
            uint32_t numChanged = 0u;
            for ( size_t i = 0; i < fields.size() && i < pcFields.size() &&
                                i < xbox.Columns.size();
                  i++ ) {
                if ( fields[i] == pcFields[i] ) {
                    continue;
                }

                if ( numChanged++ < 4u ) {
                    changed += " " + xbox.Columns[i] + "(" + pcFields[i] +
                               "->" + fields[i] + ")";
                }
            }
            AppendLine( report,
                        "  car %5u  row %-11s differs in %u column(s):%s%s\n",
                        carID, key.c_str(), numChanged, changed.c_str(),
                        numChanged > 4u ? " ..." : "" );
        }

        if ( !bFound ) {
            AppendLine( report, "  car %5u  NOT FOUND in the Xbox database\n",
                        carID );
        }
    }
}

void WriteDatabaseReport( const std::vector<DatabaseTable> &xboxTables,
                          const std::vector<DatabaseTable> &pcTables,
                          const std::vector<uint32_t> &dlcCarIDs,
                          std::string &outReport ) {
    if ( xboxTables.empty() || pcTables.empty() ) {
        return;
    }

    AppendLine( outReport,
                "== DLC cars (ADDVEHICLE database_id -> %s in %s) ==\n",
                kCarIDColumn, xboxTables[0].Name.c_str() );
    ReportCarRows( xboxTables[0], pcTables[0], dlcCarIDs, outReport );
}

static std::string GetRowKey( const std::string &row ) {
    return row.substr( 0u, row.find( ';' ) );
}

static std::string JoinRow( const std::vector<std::string> &fields ) {
    std::string row;
    for ( const std::string &field : fields ) {
        row += field;
        row += ';';
    }
    return row;
}

using RowGroups = std::vector<std::pair<std::string, std::vector<std::string>>>;

static RowGroups GroupRows( const std::vector<std::string> &lines ) {
    RowGroups groups;
    std::map<std::string, size_t> indexes;
    for ( const std::string &line : lines ) {
        const std::string key = GetRowKey( line );
        const auto found = indexes.find( key );
        if ( found == indexes.end() ) {
            indexes.emplace( key, groups.size() );
            groups.push_back( { key, { line } } );
        } else {
            groups[found->second].second.push_back( line );
        }
    }
    return groups;
}

static const StringTable *FindStringTable( const LocalizedStringTables &tables,
                                           const std::string &name ) {
    for ( const StringTable &table : tables.Tables ) {
        const std::string stem =
            table.Name.substr( 0u, table.Name.find( '.' ) );
        if ( StringCmpI( stem.c_str(), name.c_str() ) == 0 ) {
            return &table;
        }
    }
    return nullptr;
}

// Text of one string id in every language (missing ones stay empty)
using StringTexts = std::vector<std::string>;

class StringIDRemapper {
public:
    StringIDRemapper( const std::string &table,
                      const std::vector<LocalizedStringTables> &xboxStrings,
                      const std::vector<LocalizedStringTables> &pcStrings )
        : tableName( table ) {
        for ( const LocalizedStringTables &xbox : xboxStrings ) {
            for ( const LocalizedStringTables &pc : pcStrings ) {
                if ( xbox.Language != pc.Language ) {
                    continue;
                }

                const StringTable *pXbox = FindStringTable( xbox, table );
                const StringTable *pPC = FindStringTable( pc, table );
                if ( pXbox != nullptr && pPC != nullptr ) {
                    languages.push_back( xbox.Language );
                    xboxTables.push_back( pXbox );
                    pcTables.push_back( pPC );
                }
            }
        }

        for ( size_t i = 0; i < pcTables.size(); i++ ) {
            for ( const auto &string : pcTables[i]->Strings ) {
                pcIDs.insert( string.first );
            }
        }
        for ( const std::string &id : pcIDs ) {
            pcIDByTexts.emplace( getTexts( pcTables, id ), id );
        }
    }

    bool isValid() const { return !languages.empty(); }

    std::string remap( const std::string &xboxID,
                       std::vector<DatabaseString> &outStrings ) {
        const auto cached = remapped.find( xboxID );
        if ( cached != remapped.end() ) {
            return cached->second;
        }

        const StringTexts texts = getTexts( xboxTables, xboxID );
        std::string pcID;
        if ( pcIDs.count( xboxID ) != 0u &&
             getTexts( pcTables, xboxID ) == texts ) {
            pcID = xboxID;
        } else if ( pcIDByTexts.count( texts ) != 0u ) {
            pcID = pcIDByTexts.at( texts );
        } else {
            pcID = allocateID( xboxID );

            DatabaseString string;
            string.Table = tableName;
            string.Hashcode = pcID;
            for ( size_t i = 0; i < languages.size(); i++ ) {
                string.Translations.push_back( { languages[i], texts[i] } );
            }
            outStrings.push_back( string );
        }

        numRemapped += ( pcID != xboxID ) ? 1u : 0u;
        remapped.emplace( xboxID, pcID );
        return pcID;
    }

    uint32_t getNumRemapped() const { return numRemapped; }

private:
    static StringTexts getTexts( const std::vector<const StringTable *> &tables,
                                 const std::string &id ) {
        StringTexts texts;
        for ( const StringTable *pTable : tables ) {
            const auto found = pTable->Strings.find( id );
            texts.push_back( found == pTable->Strings.end() ? std::string()
                                                            : found->second );
        }
        return texts;
    }

    // The Xbox id when the PC table does not use it, so that two volumes
    // shipping the same new string agree on its id
    std::string allocateID( const std::string &xboxID ) {
        uint64_t candidate = strtoull( xboxID.c_str(), nullptr, 10 );
        while ( pcIDs.count( std::to_string( candidate ) ) != 0u ) {
            candidate = ( candidate * 2654435761ull + 1ull ) % 2147483647ull;
        }
        const std::string id = std::to_string( candidate );
        pcIDs.insert( id );
        return id;
    }

private:
    std::string tableName;
    std::vector<std::string> languages;
    std::vector<const StringTable *> xboxTables;
    std::vector<const StringTable *> pcTables;
    std::set<std::string> pcIDs;
    std::map<StringTexts, std::string> pcIDByTexts;
    std::map<std::string, std::string> remapped;
    uint32_t numRemapped = 0u;
};

bool BuildDatabaseActions(
    const std::vector<DatabaseTable> &xboxTables,
    const std::vector<DatabaseTable> &pcTables,
    const std::vector<LocalizedStringTables> &xboxStrings,
    const std::vector<LocalizedStringTables> &pcStrings,
    DatabaseActions &outActions,
    std::string &outReport,
    std::string &outError ) {
    AppendLine( outReport,
                "== Database actions (row groups keyed by the first field) "
                "==\n" );
    for ( const DatabaseTable &xbox : xboxTables ) {
        const auto pc = std::find_if( pcTables.begin(), pcTables.end(),
                                      [&xbox]( const DatabaseTable &table ) {
                                          return table.Name == xbox.Name;
                                      } );
        if ( pc == pcTables.end() ) {
            outError = "the PC database has no " + xbox.Name;
            return false;
        }
        if ( pc->ColumnTypes != xbox.ColumnTypes ) {
            outError = xbox.Name + " has different columns on PC";
            return false;
        }

        StringIDRemapper remapper( xbox.Name, xboxStrings, pcStrings );
        if ( !remapper.isValid() ) {
            outError = "no localized strings for " + xbox.Name;
            return false;
        }

        std::map<std::string, std::vector<std::string>> pcGroups;
        for ( auto &group : GroupRows( pc->Lines ) ) {
            pcGroups.emplace( group.first, std::move( group.second ) );
        }

        std::vector<DatabaseString> strings;
        std::set<std::string> usedStrings;
        uint32_t numNew = 0u;
        uint32_t numChanged = 0u;
        uint32_t numRows = 0u;
        std::string changedKeys;
        for ( const auto &group : GroupRows( xbox.Lines ) ) {
            std::vector<std::string> rows;
            for ( const std::string &line : group.second ) {
                std::vector<std::string> fields = SplitRow( line );
                for ( size_t i = 0;
                      i < fields.size() && i < xbox.ColumnTypes.size(); i++ ) {
                    const char type = xbox.ColumnTypes[i];
                    if ( type == 'u' || type == 'h' ) {
                        fields[i] = remapper.remap( fields[i], strings );
                    }
                }
                rows.push_back( JoinRow( fields ) );
            }

            const auto pcGroup = pcGroups.find( group.first );
            if ( pcGroup != pcGroups.end() ) {
                std::vector<std::string> pcRows;
                for ( const std::string &line : pcGroup->second ) {
                    pcRows.push_back( JoinRow( SplitRow( line ) ) );
                }
                if ( pcRows == rows ) {
                    continue;
                }
                numChanged++;
            } else {
                numNew++;
            }

            if ( changedKeys.size() < 64u ) {
                changedKeys += " " + group.first;
            }
            for ( const std::string &row : rows ) {
                const std::vector<std::string> fields = SplitRow( row );
                for ( size_t i = 0;
                      i < fields.size() && i < xbox.ColumnTypes.size(); i++ ) {
                    const char type = xbox.ColumnTypes[i];
                    if ( type == 'u' || type == 'h' ) {
                        usedStrings.insert( fields[i] );
                    }
                }
                outActions.ReplacedRows.push_back( { xbox.Name, row } );
                numRows++;
            }
        }

        uint32_t numNewStrings = 0u;
        for ( const DatabaseString &string : strings ) {
            if ( usedStrings.count( string.Hashcode ) != 0u ) {
                outActions.Strings.push_back( string );
                numNewStrings++;
            }
        }

        size_t numPCOnly = 0u;
        for ( const auto &group : pcGroups ) {
            numPCOnly +=
                std::none_of( xbox.Lines.begin(), xbox.Lines.end(),
                              [&group]( const std::string &line ) {
                                  return GetRowKey( line ) == group.first;
                              } );
        }

        if ( numNew == 0u && numChanged == 0u ) {
            continue;
        }
        AppendLine( outReport,
                    "%-24s groups: new=%3u changed=%3u (%u rows) pc-only=%zu "
                    "| string ids remapped=%u new=%u |%s%s\n",
                    xbox.Name.c_str(), numNew, numChanged, numRows, numPCOnly,
                    remapper.getNumRemapped(), numNewStrings,
                    changedKeys.c_str(),
                    changedKeys.size() >= 64u ? " ..." : "" );
    }
    return true;
}
