#include "shared.h"
#include "tdu_instance.h"

#ifdef OTDU_UNIX
#ifdef OTDU_MACOS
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

int main( int argc, const char **argv ) {
#ifdef OTDU_MACOS
    ChangeWorkingDirToBundleParent();
#endif
    return TestDrive::InitAndRun( argv, argc );
}
#endif
