#pragma once

#include <cstdint>
#include <string>
#include <vector>

struct XboxBankEntry {
    uint32_t Offset = 0u;
    uint32_t Size = 0u;
    int16_t Type = 0;
    int16_t Group = 0;
    char FourCC[5] = {};
    bool bPayloadConverted = false;
};

struct XboxBankInfo {
    uint32_t NumEntries = 0u;
    std::vector<XboxBankEntry> Entries;

    // Printable runs from the directory section: the bank's source path on
    // the build machine plus the names of the files it holds.
    std::vector<std::string> DirectoryWords;
};

inline bool IsBigEndianBank( const std::vector<uint8_t> &content ) {
    return content.size() >= 0x48u && content[8] == 'B' && content[9] == 'A' &&
           content[10] == 'N' && content[11] == 'K';
}

// Converts the bank container (header, section table, type table, index
// tables, checksums) from Xbox 360 big endian to the PC layout in place.
// Entry payloads are left untouched: each asset type needs its own
// converter.
bool SwapBankContainer( std::vector<uint8_t> &content,
                        XboxBankInfo &outInfo,
                        std::string &outError );

// Checks a little endian bank the way BankInstance::load does (magic,
// header and section checksums, bounds).
bool ValidatePCBankContainer( const std::vector<uint8_t> &content,
                              std::string &outError );

// Entry offsets/sizes/types of a little endian bank.
bool ReadPCBankEntries( const std::vector<uint8_t> &content,
                        std::vector<XboxBankEntry> &outEntries,
                        std::string &outError );

uint32_t CalculateBankCRC( const uint8_t *pData, size_t size );
