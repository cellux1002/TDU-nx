#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

// Packs a folder mirroring the resource root into CarPack.big/.map plus the
// files.txt sidecar, then reads the pack back to verify it
bool WriteModPack( const std::filesystem::path &inputPath,
                   const std::filesystem::path &outputPath,
                   uint32_t version,
                   std::string &outError );
