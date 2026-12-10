#include "shared.h"

#include "core/arg_parser.h"
#include "core/assert.h"
#include "core/logger.h"

#include "dlc_install.h"
#include "pc_mod_import.h"
#include "xbox_import.h"

#ifdef OTDU_MOD_IMPORTER_PICKER
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <atomic>
#endif

#if OTDU_DEVBUILD
bool gBreakOnAssertFailure = true; // DAT_00f47931
static CmdLineArg CmdLineArgDbgBreakOnAssertFailure( "break_on_assert_failure",
                                                     []( const char *pArg ) {
                                                         gBreakOnAssertFailure =
                                                             true;
                                                     } );

bool gDisableAssert = false;
static CmdLineArg CmdLineArgDisableAssert( "disable_assert",
                                           []( const char *pArg ) {
                                               gDisableAssert = true;
                                           } );
#endif

static char gpInputPath[OTDU_MAX_PATH];
static CmdLineArg CmdLineArgInput( "input", []( const char *pArg ) {
    strncpy( gpInputPath, pArg, OTDU_MAX_PATH - 1 );
} );

static char gpGamePath[OTDU_MAX_PATH];
static CmdLineArg CmdLineArgGame( "game", []( const char *pArg ) {
    strncpy( gpGamePath, pArg, OTDU_MAX_PATH - 1 );
} );

static char gpOutputPath[OTDU_MAX_PATH];
static CmdLineArg CmdLineArgOutput( "output", []( const char *pArg ) {
    strncpy( gpOutputPath, pArg, OTDU_MAX_PATH - 1 );
} );

static char gpPackName[OTDU_MAX_PATH];
static CmdLineArg CmdLineArgName( "name", []( const char *pArg ) {
    strncpy( gpPackName, pArg, OTDU_MAX_PATH - 1 );
} );

static bool gbDryRun = false;
static CmdLineArg CmdLineArgDryRun( "dry_run", []( const char *pArg ) {
    gbDryRun = true;
} );

static bool gbKeepRaw = false;
static CmdLineArg CmdLineArgKeepRaw( "keep_raw", []( const char *pArg ) {
    gbKeepRaw = true;
} );

[[noreturn]] static void PrintUsage() {
    OTDU_LOG_ALWAYS(
        "USAGE: opentdu_modImporter [-input <modOrFolder>] [-game "
        "<gameFolder>]\n"
        "                           [-name <packName>] [-output <folder>] "
        "[-dry_run] [-keep_raw]\n"
        "\n"
        "Converts mods into OpenTDU mod packs, installed and enabled in\n"
        "<game>/opentdu_data/mods:\n"
        "  - Xbox 360 Test Drive Unlimited marketplace packages;\n"
        "  - PC mods shipped as files to copy over the game (TDU Platinum, "
        "TDUMT\n"
        "    exports...): only what differs from your install is packed.\n"
        "Without arguments, asks for the mod folder with a file picker.\n"
        "\n"
        "-input:    An Xbox Live package (the extensionless file under\n"
        "           <titleID>/00000002/), a folder to search for them, or a PC "
        "mod\n"
        "           (its Euro/Bnk folder, or any folder above it).\n"
        "-game:     Your PC install (the folder holding EURO/BNK). Found next "
        "to the\n"
        "           importer when omitted.\n"
        "-name:     PC mod: name shown in the mod manager. Defaults to the "
        "-input\n"
        "           folder name.\n"
        "-output:   PC mod: write the pack there instead of installing it.\n"
        "           Xbox: debug, write staging/, report.txt and "
        "contentdesc.xml for\n"
        "           one package there instead of installing it.\n"
        "-dry_run:  PC mod: only write import_report.txt and the mod's "
        "decrypted\n"
        "           database tables (database/*.db) to the current folder.\n"
        "-keep_raw: Xbox, with -output: also write every file as unpacked "
        "from the\n"
        "           package.\n" );
    exit( 1 );
}

static constexpr const char *kAppTitle = "OpenTDU - Mod import";

#ifdef OTDU_MOD_IMPORTER_PICKER
static void ShowMessage( const bool bError, const std::string &text ) {
    SDL_ShowSimpleMessageBox( bError ? SDL_MESSAGEBOX_ERROR
                                     : SDL_MESSAGEBOX_INFORMATION,
                              kAppTitle, text.c_str(), nullptr );
}

struct PickerResult {
    std::atomic<bool> bDone = false;
    std::string Path;
    std::string Error;
};

// May run on another thread
static void SDLCALL OnFolderPicked( void *pUserData,
                                    const char *const *ppFileList,
                                    int ) {
    PickerResult *pResult = static_cast<PickerResult *>( pUserData );
    if ( ppFileList == nullptr ) {
        pResult->Error = SDL_GetError();
    } else if ( ppFileList[0] != nullptr ) {
        pResult->Path = ppFileList[0];
    }
    pResult->bDone = true;
}

static std::filesystem::path PickFolder( const char *pTitle ) {
    PickerResult result;
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetStringProperty( properties, SDL_PROP_FILE_DIALOG_TITLE_STRING,
                           pTitle );
    SDL_ShowFileDialogWithProperties( SDL_FILEDIALOG_OPENFOLDER, OnFolderPicked,
                                      &result, properties );
    while ( !result.bDone ) {
        SDL_Event event;
        SDL_WaitEventTimeout( &event, 50 );
    }
    SDL_DestroyProperties( properties );

    // No portal/zenity on Linux, for instance (an empty list is a cancel)
    if ( !result.Error.empty() ) {
        const std::string text =
            "The file picker could not be opened (" + result.Error +
            ").\n\nRun the importer from a terminal instead, with "
            "-input <DLC folder>.";
        OTDU_LOG_ALWAYS( "%s\n", text.c_str() );
        ShowMessage( true, text );
    }
    return std::filesystem::u8path( result.Path );
}

static bool AskConfirmation( const std::string &text ) {
    static constexpr int32_t kButtonImport = 1;
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0,             "Cancel"},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, kButtonImport, "Import"},
    };
    SDL_MessageBoxData data = {};
    data.flags = SDL_MESSAGEBOX_INFORMATION;
    data.title = kAppTitle;
    data.message = text.c_str();
    data.numbuttons = SDL_arraysize( buttons );
    data.buttons = buttons;
    int32_t button = 0;
    return SDL_ShowMessageBox( &data, &button ) && button == kButtonImport;
}
#else
static std::filesystem::path PickFolder( const char * ) { return {}; }
static void ShowMessage( const bool, const std::string & ) {}
static bool AskConfirmation( const std::string & ) { return true; }
#endif

// Logs the message too: the console is the only output without a picker
static int32_t Fail( const bool bInteractive, const std::string &text ) {
    OTDU_LOG_ALWAYS( "%s\n", text.c_str() );
    if ( bInteractive ) {
        ShowMessage( true, text );
    }
    return 1;
}

static std::filesystem::path
ResolveGameFolder( const std::filesystem::path &gamePath,
                   const std::filesystem::path &executableFolder,
                   const bool bInteractive ) {
    if ( !gamePath.empty() ) {
        return gamePath;
    }
    std::filesystem::path gameFolder = FindGameFolder( executableFolder );
    if ( gameFolder.empty() ) {
        gameFolder = FindGameFolder( std::filesystem::current_path() );
    }
    if ( gameFolder.empty() && bInteractive ) {
        ShowMessage(
            false,
            "Test Drive Unlimited folder not found.\n\nPlease select the "
            "folder where the game is installed (ie. where EURO is)." );
        gameFolder =
            FindGameFolder( PickFolder( "Select your Test Drive Unlimited "
                                        "folder" ) );
    }
    return gameFolder;
}

static int32_t InstallXboxPackages( const std::vector<DLCPackage> &packages,
                                    const std::filesystem::path &gameFolder,
                                    const bool bInteractive ) {
    const std::filesystem::path modsFolder = gameFolder / "opentdu_data/mods";
    std::string confirmation = "Found " + std::to_string( packages.size() ) +
                               " Xbox 360 Test Drive Unlimited package(s):\n";
    for ( const DLCPackage &package : packages ) {
        confirmation += "  - " + package.Info.DisplayName + "\n";
    }
    confirmation += "\nInstallation destination: " + modsFolder.u8string();
    OTDU_LOG_ALWAYS( "%s\n", confirmation.c_str() );
    if ( bInteractive && !AskConfirmation( confirmation ) ) {
        return 0;
    }

    std::string summary;
    uint32_t numInstalled = 0u;
    for ( size_t i = 0; i < packages.size(); i++ ) {
        OTDU_LOG_ALWAYS( "[%zu/%zu] Importing '%s'...\n", i + 1,
                         packages.size(),
                         packages[i].Info.DisplayName.c_str() );
        const DLCInstallResult result =
            InstallDLCPackage( packages[i], gameFolder );

        summary += result.bInstalled ? "Import SUCCESS:\n" : "Import FAILED:\n";
        summary += result.DisplayName;
        if ( result.bInstalled ) {
            numInstalled++;
            summary +=
                " (" + std::to_string( result.NumVehicles ) + " vehicle(s))";
            if ( result.NumSkipped != 0u ) {
                summary += ", " + std::to_string( result.NumSkipped ) +
                           " file(s) could not be converted (see "
                           "import_report.txt)";
            }
        }
        if ( !result.Error.empty() ) {
            summary += ": " + result.Error;
        }
        summary += "\n";
    }

    summary += "\n" + std::to_string( numInstalled ) + " of " +
               std::to_string( packages.size() ) +
               " package(s) installed and enabled (can be disabled from the "
               "Mods menu)";
    OTDU_LOG_ALWAYS( "\n%s\n", summary.c_str() );
    if ( bInteractive ) {
        ShowMessage( numInstalled != packages.size(), summary );
    }
    return numInstalled == packages.size() ? 0 : 2;
}

static int32_t ImportXboxToFolder( const std::filesystem::path &package,
                                   const std::filesystem::path &gameFolder ) {
    XboxImportSettings settings;
    settings.Package = package;
    settings.Game = gameFolder;
    settings.Output = std::filesystem::u8path( gpOutputPath );
    settings.bKeepRaw = gbKeepRaw;

    XboxImportResult result;
    const bool bImported = ImportXboxPackage( settings, result );
    fputs( result.Report.c_str(), stdout );
    if ( !bImported ) {
        OTDU_LOG_ALWAYS( "Import failed: %s\n", result.Error.c_str() );
        return 1;
    }

    OTDU_LOG_ALWAYS( "\n%zu file(s), %zu staged, %u skipped, %u unnamed, %u "
                     "bank container failure(s). Report written to "
                     "'%s'.\n",
                     result.NumFiles, result.NumStaged, result.NumSkipped,
                     result.NumUnnamed, result.NumFailed,
                     ( settings.Output / "report.txt" ).string().c_str() );

    return ( result.NumUnnamed == 0u && result.NumFailed == 0u &&
             result.bDatabaseBuilt )
               ? 0
               : 2;
}

static int32_t ImportPCModPack( const std::filesystem::path &input,
                                const std::filesystem::path &modRoot,
                                const std::filesystem::path &gameFolder,
                                const bool bInteractive ) {
    PCModImportSettings settings;
    settings.Input = input;
    settings.Game = gameFolder;
    settings.PackId = gpPackName;
    settings.bDryRun = gbDryRun;
    if ( *gpOutputPath != '\0' ) {
        settings.Output = std::filesystem::u8path( gpOutputPath );
    }

    if ( bInteractive ) {
        const std::string confirmation =
            "Found a PC mod:\n  " + modRoot.u8string() +
            "\n\nOnly the files that differ from your install are imported; "
            "large mods take several minutes.\n\nInstallation destination: " +
            ( gameFolder / "opentdu_data/mods" ).u8string();
        if ( !AskConfirmation( confirmation ) ) {
            return 0;
        }
    }

    OTDU_LOG_ALWAYS( "Importing PC mod '%s'...\n", modRoot.u8string().c_str() );
    PCModImportResult result;
    if ( !ImportPCMod( settings, result ) ) {
        return Fail( bInteractive, "Import FAILED: " + result.Error );
    }

    std::string summary;
    if ( settings.bDryRun ) {
        summary = "Dry run: see '" + result.ReportPath.u8string() + "'";
    } else if ( result.bInstalled ) {
        summary = "Import SUCCESS:\n" + result.PackId +
                  " installed and enabled (can be disabled from the Mods "
                  "menu).\n\nDetails: " +
                  result.ReportPath.u8string();
    } else {
        summary = "Wrote '" + result.PackId + "' to '" +
                  result.PackPath.u8string() + "'";
    }
    OTDU_LOG_ALWAYS( "%s\n", summary.c_str() );
    if ( bInteractive ) {
        ShowMessage( false, summary );
    }
    return 0;
}

static int32_t Import( std::filesystem::path input,
                       const std::filesystem::path &gamePath,
                       const std::filesystem::path &executableFolder,
                       const bool bInteractive ) {
    const std::filesystem::path gameFolder =
        ResolveGameFolder( gamePath, executableFolder, bInteractive );
    if ( gameFolder.empty() || FindResourceRoot( gameFolder ).empty() ) {
        return Fail( bInteractive, "No Test Drive Unlimited install was found. "
                                   "Nothing was imported." );
    }

    if ( input.empty() && bInteractive ) {
        input = PickFolder( "Select the mod to import (Xbox 360 DLC backup "
                            "or PC mod folder)" );
        if ( input.empty() ) {
            return 0;
        }
    }
    input = input.lexically_normal();

    uint32_t numOtherGames = 0u;
    const std::vector<DLCPackage> packages =
        FindDLCPackages( input, numOtherGames );
    if ( !packages.empty() ) {
        if ( *gpOutputPath == '\0' ) {
            return InstallXboxPackages( packages, gameFolder, bInteractive );
        }
        if ( packages.size() != 1u ) {
            return Fail( bInteractive,
                         "-output takes a single Xbox package as -input" );
        }
        return ImportXboxToFolder( packages.front().Path, gameFolder );
    }

    std::filesystem::path modRoot;
    std::string pcError;
    if ( FindPCModRoot( input, modRoot, pcError ) ) {
        std::error_code errorCode;
        if ( std::filesystem::equivalent(
                 modRoot, FindResourceRoot( gameFolder ), errorCode ) ) {
            return Fail( bInteractive,
                         "'" + input.u8string() +
                             "' is your Test Drive Unlimited install, not a "
                             "mod. Nothing was imported." );
        }
        return ImportPCModPack( input, modRoot, gameFolder, bInteractive );
    }

    std::string text = "Nothing to import was found in '" + input.u8string() +
                       "': no Xbox 360 Test Drive Unlimited package, and no "
                       "PC mod (" +
                       pcError + ").";
    if ( numOtherGames != 0u ) {
        text += "\n\n" + std::to_string( numOtherGames ) +
                " Xbox package(s) from other games were ignored.";
    }
    return Fail( bInteractive, text );
}

int main( int argc, char *argv[] ) {
    memset( gpInputPath, 0, sizeof( gpInputPath ) );
    memset( gpGamePath, 0, sizeof( gpGamePath ) );
    memset( gpOutputPath, 0, sizeof( gpOutputPath ) );
    memset( gpPackName, 0, sizeof( gpPackName ) );

    GetArgParserRegister().parseCmdLineArgs( (const char **)argv, argc );

    std::error_code errorCode;
    std::filesystem::path executableFolder =
        std::filesystem::absolute( std::filesystem::u8path( argv[0] ),
                                   errorCode )
            .parent_path();
    bool bInteractive = false;

#ifdef OTDU_MOD_IMPORTER_PICKER
    bInteractive = ( *gpInputPath == '\0' );
    if ( bInteractive ) {
        SDL_SetMainReady();
        if ( !SDL_Init( SDL_INIT_VIDEO ) ) {
            OTDU_LOG_ALWAYS( "Cannot init SDL file picker: %s\n",
                             SDL_GetError() );
            PrintUsage();
        }
        if ( const char *pBasePath = SDL_GetBasePath() ) {
            executableFolder = std::filesystem::u8path( pBasePath );
        }
    }
#endif
    if ( !bInteractive && *gpInputPath == '\0' ) {
        PrintUsage();
    }

    const int32_t exitCode = Import( std::filesystem::u8path( gpInputPath ),
                                     std::filesystem::u8path( gpGamePath ),
                                     executableFolder, bInteractive );

#ifdef OTDU_MOD_IMPORTER_PICKER
    if ( bInteractive ) {
        SDL_Quit();
    }
#endif
    return exitCode;
}
