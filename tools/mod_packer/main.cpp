

#include "shared.h"

#include "core/arg_parser.h"
#include "core/assert.h"
#include "core/logger.h"

#include "mod_pack_writer.h"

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

static char gpOutputPath[OTDU_MAX_PATH];
static CmdLineArg CmdLineArgOutput( "output", []( const char *pArg ) {
    strncpy( gpOutputPath, pArg, OTDU_MAX_PATH - 1 );
} );

static uint32_t gPackVersion = 1u;
static CmdLineArg CmdLineArgVersion( "version", []( const char *pArg ) {
    gPackVersion = (uint32_t)strtoul( pArg, nullptr, 10 );
} );

[[noreturn]] static void PrintUsage() {
    OTDU_LOG_ALWAYS(
        "USAGE: opentdu_modPacker -input <contentDir> [-output <packDir>] "
        "[-version <n>]\n"
        "\n"
        "Packs a folder into the CarPack.big / CarPack.map pair a mod pack "
        "ships,\n"
        "plus a files.txt sidecar naming what is inside it.\n"
        "\n"
        "-input:   Folder whose tree mirrors the resource root, so that\n"
        "          <contentDir>/DataBase/DB.bnk overrides EURO/BNK/DataBase/"
        "DB.bnk.\n"
        "-output:  Where to write the pack. Defaults to the parent of -input,\n"
        "          which is the Mods/<pack>/Files layout.\n"
        "-version: Content revision stamped on every entry (default 1). The "
        "game\n"
        "          keeps the highest across mounted packs and only logs a hit "
        "for\n"
        "          a non-zero one, so leave this alone unless you mean it.\n" );
    exit( 1 );
}

int main( int argc, char *argv[] ) {
    memset( gpInputPath, 0, sizeof( gpInputPath ) );
    memset( gpOutputPath, 0, sizeof( gpOutputPath ) );

    GetArgParserRegister().parseCmdLineArgs( (const char **)argv, argc );

    if ( *gpInputPath == '\0' ) {
        OTDU_LOG_ALWAYS( "Missing cmdline arg 'input'!\n" );
        PrintUsage();
    }

    const std::filesystem::path inputPath =
        std::filesystem::path( gpInputPath ).lexically_normal();

    std::filesystem::path outputPath =
        ( *gpOutputPath != '\0' ) ? std::filesystem::path( gpOutputPath )
                                  : inputPath.parent_path();
    if ( outputPath.empty() ) {
        outputPath = ".";
    }

    std::string error;
    if ( !WriteModPack( inputPath, outputPath, gPackVersion, error ) ) {
        OTDU_LOG_ALWAYS( "%s\n", error.c_str() );
        return 1;
    }
    return 0;
}
