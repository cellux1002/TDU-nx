#include "shared.h"
#include "host_path.h"

#include <algorithm>
#include <mutex>
#include <set>


std::filesystem::path
ResolveHostPathCasing( const std::filesystem::path &targetPath ) {
#ifdef OTDU_UNIX
    std::error_code errorCode;
    if ( !std::filesystem::exists( targetPath, errorCode ) ) {
        const std::filesystem::path resolvedPath =
            ResolvePathInsensitive( targetPath );
        if ( !resolvedPath.empty() ) {
            return resolvedPath;
        }
    }
#endif
    return targetPath;
}
