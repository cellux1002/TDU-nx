#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

struct DatabaseTable {
    std::string Name;
    std::string Text;
    std::vector<std::string> Columns;
    std::vector<char> ColumnTypes; // 'x' key, 'u'/'h' string id, 'r' ref...

    // Data rows in file order. The first field is not unique in every table
    // (TDU_CarColors holds one row per color of a car).
    std::vector<std::string> Lines;

    // First column (the row hashcode) -> full row line.
    std::map<std::string, std::string> Rows;
    std::vector<std::string> RowOrder;
};

struct StringTable {
    std::string Name;
    std::map<std::string, std::string> Strings; // hashcode -> text (UTF-8)
};

// Tables of a DB.bnk: plain text on Xbox 360, TEA encrypted on PC.
bool ReadXboxDatabase( const std::vector<uint8_t> &pcLayoutBank,
                       std::vector<DatabaseTable> &outTables,
                       std::string &outError );
bool ReadPCDatabase( const std::vector<uint8_t> &bank,
                     std::vector<DatabaseTable> &outTables,
                     std::string &outError );

// Tables of a DB_<lang>.bnk: UTF-16LE text on both platforms.
bool ReadStringTables( const std::vector<uint8_t> &pcLayoutBank,
                       std::vector<StringTable> &outTables,
                       std::string &outError );

// Every table of one DB_<lang>.bnk
struct LocalizedStringTables {
    std::string Language; // contentdesc language code ("us", "fr"...)
    std::vector<StringTable> Tables;
};

struct DatabaseString {
    std::string Table;
    std::string Hashcode;
    std::vector<std::pair<std::string, std::string>> Translations;
};

struct DatabaseRow {
    std::string Table;
    std::string Row;
};

// What a mod pack needs to turn the PC database into the Xbox one: every
// group of rows (same first field) that differs, with its string ids
// translated to the PC ones holding the same text in every language.
struct DatabaseActions {
    std::vector<DatabaseRow> ReplacedRows;
    std::vector<DatabaseString> Strings;
};

bool BuildDatabaseActions(
    const std::vector<DatabaseTable> &xboxTables,
    const std::vector<DatabaseTable> &pcTables,
    const std::vector<LocalizedStringTables> &xboxStrings,
    const std::vector<LocalizedStringTables> &pcStrings,
    DatabaseActions &outActions,
    std::string &outReport,
    std::string &outError );

void WriteDatabaseReport( const std::vector<DatabaseTable> &xboxTables,
                          const std::vector<DatabaseTable> &pcTables,
                          const std::vector<uint32_t> &dlcCarIDs,
                          std::string &outReport );
