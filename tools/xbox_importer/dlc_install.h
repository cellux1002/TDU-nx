#pragma once

#include "stfs_package.h"

#include <filesystem>
#include <string>
#include <vector>

struct DLCPackage {
    std::filesystem::path Path;
    StfsPackageInfo Info;
};

struct DLCInstallResult {
    std::string DisplayName;
    std::string PackId;
    bool bInstalled = false;
    uint32_t NumVehicles = 0u;
    uint32_t NumSkipped = 0u; // files left out (see import_report.txt)
    std::string Error;
};

// The game folder holding EURO/BNK, searched from `start` up to its parents
// (the importer ships next to the game, or inside its .app bundle)
std::filesystem::path FindGameFolder( const std::filesystem::path &start );

// Every Test Drive Unlimited package under `path` (a package file, or a folder
// such as a USB drive's Content/ tree)
std::vector<DLCPackage> FindDLCPackages( const std::filesystem::path &path,
                                         uint32_t &outNumOtherGames );

// Converts the package, packs it into <game>/opentdu_data/mods/<id> (replacing
// a previous import) and enables it in mods.ini
DLCInstallResult InstallDLCPackage( const DLCPackage &package,
                                    const std::filesystem::path &gameFolder );
