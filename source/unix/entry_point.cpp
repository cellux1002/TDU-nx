#include "shared.h"
#include "tdu_instance.h"

#ifdef OTDU_IOS
#include <SDL3/SDL_main.h>
#endif

#if defined( OTDU_UNIX ) && !defined( OTDU_SWITCH )
#if defined( OTDU_IOS )
// Game fs root is the app Documents folder (the bundle itself is read-only)
static void ChangeWorkingDirToDocuments() {
    const char *pHome = getenv( "HOME" );
    if ( pHome == nullptr ) {
        return;
    }

    const std::filesystem::path documentsPath =
        std::filesystem::path( pHome ) / "Documents";
    std::error_code errorCode;
    std::filesystem::create_directories( documentsPath, errorCode );
    std::filesystem::current_path( documentsPath, errorCode );
}
#elif defined( OTDU_MACOS )
// Find game fs root (app bundles set working dir as '/')
static void ChangeWorkingDirToBundleParent() {
    std::error_code errorCode;
    if ( std::filesystem::exists( "opentdu_data", errorCode ) ) {
        return;
    }

    CFBundleRef pMainBundle = CFBundleGetMainBundle();
    if ( pMainBundle == nullptr ) {
        return;
    }

    CFURLRef pBundleURL = CFBundleCopyBundleURL( pMainBundle );
    if ( pBundleURL == nullptr ) {
        return;
    }

    char pBundlePath[OTDU_MAX_PATH];
    const bool bResolved = CFURLGetFileSystemRepresentation(
        pBundleURL, true, reinterpret_cast<UInt8 *>( pBundlePath ),
        sizeof( pBundlePath ) );
    CFRelease( pBundleURL );
    if ( !bResolved ) {
        return;
    }

    const std::filesystem::path bundlePath( pBundlePath );
    if ( bundlePath.extension() != ".app" ) {
        return;
    }

    std::filesystem::current_path( bundlePath.parent_path(), errorCode );
}
#endif

#ifdef OTDU_IOS
int main( int argc, char *argv[] ) {
    ChangeWorkingDirToDocuments();
    return TestDrive::InitAndRun( const_cast<const char **>( argv ), argc );
}
#else
int main( int argc, const char **argv ) {
#ifdef OTDU_MACOS
    ChangeWorkingDirToBundleParent();
#endif
    return TestDrive::InitAndRun( argv, argc );
}
#endif
#endif
