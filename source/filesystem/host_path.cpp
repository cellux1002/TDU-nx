#include "shared.h"
#include "host_path.h"

#include <algorithm>
#include <mutex>
#include <set>

#ifdef OTDU_UNIX
inline bool IsCharEqualInsensitive( const std::string &a,
                                    const std::string &b ) {
    if ( a.size() != b.size() )
        return false;
    return std::equal( a.begin(), a.end(), b.begin(), []( char ac, char bc ) {
        return std::tolower( static_cast<unsigned char>( ac ) ) ==
               std::tolower( static_cast<unsigned char>( bc ) );
    } );
}

std::filesystem::path
ResolvePathInsensitive( const std::filesystem::path &targetPath ) {
    std::filesystem::path currentResolved = targetPath.is_absolute()
                                                ? targetPath.root_path()
                                                : std::filesystem::path( "." );

    for ( const auto &component : targetPath.relative_path() ) {
        std::string targetComponentStr = component.string();
        if ( targetComponentStr.empty() ) {
            continue; // Trailing separator
        }

        std::error_code errorCode;
        if ( !std::filesystem::is_directory( currentResolved, errorCode ) ) {
            return std::filesystem::path{};
        }

        // Scan the directory for a case-insensitive match
        std::vector<std::string> matches;
        std::filesystem::directory_iterator it( currentResolved, errorCode );
        for ( ; !errorCode && it != std::filesystem::directory_iterator();
              it.increment( errorCode ) ) {
            std::string entryName = it->path().filename().string();
            if ( IsCharEqualInsensitive( entryName, targetComponentStr ) ) {
                matches.push_back( entryName );
            }
        }

        if ( matches.empty() ) {
            return std::filesystem::path{};
        }

        std::sort( matches.begin(), matches.end() );
        auto exactMatch =
            std::find( matches.begin(), matches.end(), targetComponentStr );
        const std::string &selectedMatch =
            ( exactMatch != matches.end() ) ? *exactMatch : matches.front();

        // Only possible on case-sensitive filesystems (e.g. a partially renamed
        // install)
        if ( matches.size() > 1 ) {
            static std::mutex sReportedLock;
            static std::set<std::string> sReportedPaths;

            const std::filesystem::path duplicatePath =
                currentResolved / targetComponentStr;
            std::lock_guard<std::mutex> lock( sReportedLock );
            if ( sReportedPaths.insert( duplicatePath.string() ).second ) {
                std::string candidates;
                for ( const std::string &match : matches ) {
                    candidates += candidates.empty() ? "'" : ", '";
                    candidates += match;
                    candidates += "'";
                }
                OTDU_LOG_WARN( "Path '%s' matches %zu entries with different "
                               "casing (%s); using '%s'. "
                               "Merge them into a single folder to avoid "
                               "loading mismatched files!\n",
                               duplicatePath.string().c_str(), matches.size(),
                               candidates.c_str(), selectedMatch.c_str() );
            }
        }

        currentResolved /= selectedMatch;
    }

    return currentResolved;
}
#endif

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
