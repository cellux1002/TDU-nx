#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ModPackFile {
    std::string RelativePath; // relative to the resource root (EURO/BNK/)
    std::filesystem::path SourcePath;
};

// Packs a folder mirroring the resource root into CarPack.big/.map plus the
// files.txt sidecar, then reads the pack back to verify it
bool WriteModPack( const std::filesystem::path &inputPath,
                   const std::filesystem::path &outputPath,
                   uint32_t version,
                   std::string &outError );

// Same, from an explicit file list. A pack whose files do not fit one bigfile
// is split into parts: CarPack.map/.big, then CarPack1.map/.big...
bool WriteModPack( const std::vector<ModPackFile> &files,
                   const std::filesystem::path &outputPath,
                   uint32_t version,
                   std::string &outError );

// Turns a pack on in the mod manager state file (same layout as
// ModManager::save)
bool EnableModPack( const std::filesystem::path &statePath,
                    const std::string &packId );
