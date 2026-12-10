#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

static constexpr uint32_t kTDUTitleID = 0x494707d4u;

struct XboxImportSettings {
    std::filesystem::path Package; // STFS file (<titleID>/00000002/<id>)
    std::filesystem::path Game;    // PC install, the folder holding EURO/BNK
    std::filesystem::path Output;  // staging/, contentdesc.xml, report.txt
    std::string PackId; // its mods folder name, whose own string ids are free
    bool bKeepRaw = false;
    // 0..1 over the conversion of one package
    std::function<void( float progress )> OnProgress;
};

struct XboxImportResult {
    std::string DisplayName;
    uint32_t TitleID = 0u;
    uint32_t Revision = 0u;
    size_t NumFiles = 0u;
    size_t NumStaged = 0u;
    uint32_t NumUnnamed = 0u;
    uint32_t NumFailed = 0u;   // bank containers that did not convert
    uint32_t NumSkipped = 0u;  // files left out of staging/
    uint32_t NumVehicles = 0u; // ADDVEHICLE actions
    bool bDatabaseBuilt = false;
    std::string Report;
    std::string Error; // why nothing usable was written
};

// The PC resource root (EURO/BNK) under a game folder; empty when not found
std::filesystem::path FindResourceRoot( const std::filesystem::path &gamePath );

// Returns false when the package could not be imported at all; a partial
// import returns true with NumSkipped/NumFailed set.
bool ImportXboxPackage( const XboxImportSettings &settings,
                        XboxImportResult &outResult );
