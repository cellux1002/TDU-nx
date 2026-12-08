#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// Shared asset-extraction core. Unpacks the packed .ini files and, on request,
// the retail shader tables from TestDriveUnlimited.exe (MC 1.66A)
namespace AssetExtractor {
    struct ExtractionParams {
        const char *pExecutablePath = nullptr; // Path to TestDriveUnlimited.exe
        const char *pOutputPath = nullptr; // Base output path (parent of EURO/)
        bool bForceExtraction =
            false; // Re-extract everything even if assets already exist
        bool bExtractShaders =
            false; // Extract the retail shader tables (shader lifter tools
                   // only; the client runs EURO/Shaders/rebuilt.bin)
    };

    struct ExtractionResult {
        bool bSuccess = false;
        uint32_t ShaderTablesExtracted = 0;
        uint32_t IniFilesExtracted = 0;
        bool bUnsupportedExecutable = false;
        std::string ExecutableVersion; // FileVersion (e.g. 'MC 1.66 A')
    };

    // Performs the one-shot asset extraction (packed .ini files + optional
    // shader tables). Both pExecutablePath and pOutputPath must be valid;
    // output folders are created on demand.
    ExtractionResult Run( const ExtractionParams &params );
    bool AreIniFilesExtracted( const char *pOutputPath,
                               const char *pFallbackPath = nullptr );
    uint64_t FingerprintSourceFiles(
        const std::vector<std::filesystem::path> &sourceFiles );
    bool IsGeneratedAssetStampCurrent( const std::filesystem::path &assetPath,
                                       const uint32_t version,
                                       const uint64_t fingerprint );
    bool WriteGeneratedAssetStamp( const std::filesystem::path &assetPath,
                                   const uint32_t version,
                                   const uint64_t fingerprint );

    // OpenTDU front-end movies, generated from the user's own retail banks
    // (see flash/vmf/vmf_movie_builder.h). A bank is only rewritten when its
    // content changed. Returns false if a source bank could not be used.
    bool BuildGeneratedMovies( const char *pSourcePath,
                               const char *pOutputPath );
    bool AreGeneratedMoviesBuilt( const char *pSourcePath,
                                  const char *pOutputPath );

    // Far impostor pack (world/far_impostor_pack.h), baked from the sector
    // banks of the level
    bool BuildFarImpostors( const char *pSourcePath, const char *pOutputPath );
    bool AreFarImpostorsBuilt( const char *pSourcePath,
                               const char *pOutputPath );

    // World spot hashcodes in .SPT order (online/net/ed_net_spot_table.h), read
    // by the server to build the session density of the map.
    bool BuildSpotTable( const char *pSourcePath, const char *pOutputPath );
    bool IsSpotTableBuilt( const char *pSourcePath, const char *pOutputPath );

    // Car data for the server's eBay filters (online/net/ed_net_car_table.h),
    // read from the retail databases
    bool BuildCarTable( const char *pSourcePath, const char *pOutputPath );
    bool IsCarTableBuilt( const char *pSourcePath, const char *pOutputPath );
} // namespace AssetExtractor
