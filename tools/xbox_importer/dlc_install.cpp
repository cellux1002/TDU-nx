#include "shared.h"
#include "dlc_install.h"

#include "xbox_import.h"

#include "../mod_packer/mod_pack_writer.h"

#include <cctype>

static constexpr const char *kModsFolder = "opentdu_data/mods";
static constexpr const char *kModsStateFileName = "mods.ini";
static constexpr const char *kPackIdPrefix = "xbox360_";
static constexpr const char *kReportFileName = "import_report.txt";
static constexpr uint32_t kPackVersion = 1u;
static constexpr int32_t kMaxGameFolderDepth = 4;
static constexpr int32_t kMaxScanDepth = 8;

std::filesystem::path FindGameFolder( const std::filesystem::path &start ) {
    std::filesystem::path candidate = start;
    for ( int32_t i = 0; i <= kMaxGameFolderDepth && !candidate.empty(); i++ ) {
        if ( !FindResourceRoot( candidate ).empty() ) {
            return candidate;
        }
        const std::filesystem::path parent = candidate.parent_path();
        if ( parent == candidate ) {
            break;
        }
        candidate = parent;
    }
    return {};
}

static void AddIfTDUPackage( const std::filesystem::path &path,
                             std::vector<DLCPackage> &packages,
                             uint32_t &numOtherGames ) {
    DLCPackage package;
    if ( !StfsPackage::Probe( path, package.Info ) ) {
        return;
    }
    if ( package.Info.TitleID != kTDUTitleID ) {
        numOtherGames++;
        return;
    }
    package.Path = path;
    packages.push_back( package );
}

std::vector<DLCPackage> FindDLCPackages( const std::filesystem::path &path,
                                         uint32_t &outNumOtherGames ) {
    std::vector<DLCPackage> packages;
    outNumOtherGames = 0u;

    std::error_code errorCode;
    if ( std::filesystem::is_regular_file( path, errorCode ) ) {
        AddIfTDUPackage( path, packages, outNumOtherGames );
        return packages;
    }

    std::filesystem::recursive_directory_iterator it(
        path, std::filesystem::directory_options::skip_permission_denied,
        errorCode );
    for ( ; !errorCode && it != std::filesystem::recursive_directory_iterator();
          it.increment( errorCode ) ) {
        if ( it.depth() >= kMaxScanDepth ) {
            it.disable_recursion_pending();
        }
        std::error_code entryError;
        if ( it->is_regular_file( entryError ) ) {
            AddIfTDUPackage( it->path(), packages, outNumOtherGames );
        }
    }

    std::sort( packages.begin(), packages.end(),
               []( const DLCPackage &lhs, const DLCPackage &rhs ) {
                   return lhs.Info.DisplayName < rhs.Info.DisplayName;
               } );
    return packages;
}

static std::string MakePackId( const DLCPackage &package ) {
    std::string name = package.Info.DisplayName;
    if ( name.empty() ) {
        name = package.Path.filename().string();
    }

    std::string id = kPackIdPrefix;
    bool bPendingSeparator = false;
    for ( const char character : name ) {
        if ( isalnum( (unsigned char)character ) ) {
            if ( bPendingSeparator && id.back() != '_' ) {
                id += '_';
            }
            id += character;
            bPendingSeparator = false;
        } else {
            bPendingSeparator = true;
        }
    }
    return id;
}

static bool CopyIntoMods( const std::filesystem::path &packFolder,
                          const std::filesystem::path &modsFolder,
                          const std::string &packId,
                          std::string &outError ) {
    std::error_code errorCode;
    const std::filesystem::path target = modsFolder / packId;
    const std::filesystem::path partial = modsFolder / ( packId + ".partial" );

    std::filesystem::create_directories( modsFolder, errorCode );
    std::filesystem::remove_all( partial, errorCode );
    std::filesystem::copy( packFolder, partial,
                           std::filesystem::copy_options::recursive,
                           errorCode );
    if ( errorCode ) {
        std::filesystem::remove_all( partial, errorCode );
        outError = "Cannot write into '" + modsFolder.string() + "'";
        return false;
    }

    std::filesystem::remove_all( target, errorCode );
    std::filesystem::rename( partial, target, errorCode );
    if ( errorCode ) {
        std::filesystem::remove_all( partial, errorCode );
        outError =
            "Cannot replace '" + target.string() + "' (is the game running?)";
        return false;
    }
    return true;
}

DLCInstallResult InstallDLCPackage( const DLCPackage &package,
                                    const std::filesystem::path &gameFolder ) {
    DLCInstallResult result;
    result.DisplayName = package.Info.DisplayName;
    result.PackId = MakePackId( package );

    std::error_code errorCode;
    const std::filesystem::path workFolder =
        std::filesystem::temp_directory_path( errorCode ) /
        "opentdu_xbox_import" / result.PackId;
    std::filesystem::remove_all( workFolder, errorCode );

    XboxImportSettings settings;
    settings.Package = package.Path;
    settings.Game = gameFolder;
    settings.Output = workFolder / "import";
    settings.PackId = result.PackId;

    XboxImportResult import;
    const std::filesystem::path packFolder = workFolder / "pack";
    std::string error;
    if ( !ImportXboxPackage( settings, import ) ) {
        result.Error = import.Error;
    } else if ( !WriteModPack( settings.Output / "staging", packFolder,
                               kPackVersion, error ) ) {
        result.Error = error;
    } else {
        std::filesystem::copy_file(
            settings.Output / "contentdesc.xml", packFolder / "contentdesc.xml",
            std::filesystem::copy_options::overwrite_existing, errorCode );
        std::filesystem::copy_file(
            settings.Output / "report.txt", packFolder / kReportFileName,
            std::filesystem::copy_options::overwrite_existing, errorCode );

        const std::filesystem::path modsFolder = gameFolder / kModsFolder;
        if ( CopyIntoMods( packFolder, modsFolder, result.PackId, error ) ) {
            result.bInstalled = true;
            result.NumVehicles = import.NumVehicles;
            result.NumSkipped = import.NumSkipped + import.NumFailed;
            if ( !EnableModPack( modsFolder / kModsStateFileName,
                                 result.PackId ) ) {
                result.Error = "Installed, but could not enable it in "
                               "mods.ini: turn it on from the Mods menu";
            }
        } else {
            result.Error = error;
        }
    }

    std::filesystem::remove_all( workFolder, errorCode );
    return result;
}
