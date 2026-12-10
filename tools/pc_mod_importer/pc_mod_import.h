#pragma once

#include <filesystem>
#include <string>

// Turns a PC mod distributed as a modified game tree (files meant to be
// copied over the install: TDU Platinum, TDUMT exports...) into an OpenTDU
// mod pack: only the files that differ from the user's own install are
// packed, the database becomes REPLACEDBROW/ADDDBSTRING actions and radio
// stations become ADDRADIOSTATION ones.
struct PCModImportSettings {
    std::filesystem::path Input;  // the mod, or any folder above its Euro/Bnk
    std::filesystem::path Game;   // the folder holding EURO/BNK
    std::filesystem::path Output; // pack folder; empty = install into the game
    std::string PackId;           // mod manager name; empty = from Input
    bool bDryRun = false; // write import_report.txt + the mod's tables only
};

struct PCModImportResult {
    std::string PackId;
    std::filesystem::path PackPath;
    std::filesystem::path ReportPath;
    bool bInstalled = false;
    std::string Error;
};

// The mod's Euro/Bnk: the input itself, or the shallowest one below it
bool FindPCModRoot( const std::filesystem::path &input,
                    std::filesystem::path &outRoot,
                    std::string &outError );

bool ImportPCMod( const PCModImportSettings &settings,
                  PCModImportResult &outResult );
