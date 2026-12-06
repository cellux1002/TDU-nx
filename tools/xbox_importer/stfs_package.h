#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Xbox 360 STFS container (LIVE / PIRS / CON). Only what a marketplace DLC
// needs: the file table and files stored as consecutive blocks.
struct StfsFile {
    std::string Path;
    uint32_t Size = 0u;
    uint32_t StartBlock = 0u;
    uint32_t NumBlocks = 0u;
    bool bDirectory = false;
    bool bConsecutive = false;
};

struct StfsPackageInfo {
    std::string DisplayName;
    uint32_t TitleID = 0u;
    uint32_t ContentType = 0u;
    uint64_t Size = 0u;
};

class StfsPackage {
public:
    // Header only: cheap enough to scan a whole content folder
    static bool Probe( const std::filesystem::path &path,
                       StfsPackageInfo &outInfo );

    bool open( const std::filesystem::path &path );

    bool readFile( const StfsFile &file,
                   std::vector<uint8_t> &outContent,
                   std::string &outError ) const;

    const std::vector<StfsFile> &getFiles() const { return files; }
    const std::string &getDisplayName() const { return displayName; }
    uint32_t getTitleID() const { return titleID; }
    uint32_t getContentType() const { return contentType; }

private:
    uint64_t blockToOffset( const uint32_t block ) const;

private:
    std::vector<uint8_t> content;
    std::vector<StfsFile> files;
    std::string displayName;

    uint32_t titleID = 0u;
    uint32_t contentType = 0u;
    uint32_t firstHashTableOffset = 0u;
    uint32_t blockShift = 0u;
};
