#pragma once

// OTDU_ADDITION: rewrites a .bnk with one entry's content replaced. Does not
// generate valid banks for the vanilla game (CRC table is stale)
bool ReplaceBankEntry( const std::vector<uint8_t> &bank,
                       const int32_t entryIndex,
                       const std::vector<uint8_t> &content,
                       std::vector<uint8_t> &outBank,
                       std::string &outError );

struct BankWriterEntry {
    // Backslash separated; the extension becomes a directory level, as in the
    // vanilla banks (e.g. "cinematics\\attract.cin")
    std::string Path;
    int32_t Type = 0;    // ParsedBankEntry::Type
    int32_t SubType = 0; // ParsedBankEntry::SubType
    std::vector<uint8_t> Content;
};

// OTDU_ADDITION: builds a new bank holding 'entries' (in that order), with a
// directory so that BankInstance::getEntry( name ) resolves them
bool WriteBank( const std::vector<BankWriterEntry> &entries,
                std::vector<uint8_t> &outBank,
                std::string &outError );

// Index of the first entry whose content starts with 'magic', or -1
int32_t FindBankEntryByMagic( const std::vector<uint8_t> &bank,
                              const uint32_t magic );
