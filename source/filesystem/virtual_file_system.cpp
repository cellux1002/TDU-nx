#include "shared.h"
#include "switch_dbg.h"
#include "virtual_file_system.h"
#include "file_path_register.h"
#include "host_path.h"

#include <mutex>
#include <unordered_map>

#ifdef OTDU_SWITCH
#include <sys/stat.h>
#include <dirent.h>
#else
#include <filesystem>
#endif

VirtualFileSystemRegister gVirtualFileSystemRegister = {};

void PathSplit( char *param_1,
                char *param_2,
                char *param_3,
                char *param_4,
                char *param_5 ) {
    char cVar1;
    char *pcVar2;
    char *pcVar3;

    if ( ( *param_5 != '\0' ) && ( *param_5 == '<' ) ) {
        do {
            cVar1 = *param_5;
            if ( param_1 != (char *)0x0 ) {
                *param_1 = cVar1;
                param_1 = param_1 + 1;
            }
        } while ( ( cVar1 != '\0' ) &&
                  ( param_5 = param_5 + 1, cVar1 != '>' ) );
    }
    if ( param_1 != (char *)0x0 ) {
        *param_1 = '\0';
    }
    if ( ( *param_5 != '\0' ) &&
         ( ( pcVar2 = strchr( param_5, '/' ), pcVar2 != (char *)0x0 ) ||
           ( pcVar2 = strchr( param_5, ':' ), pcVar2 != (char *)0x0 ) ) ) {
        do {
            cVar1 = *param_5;
            if ( param_2 != (char *)0x0 ) {
                *param_2 = cVar1;
                param_2 = param_2 + 1;
            }
        } while ( ( cVar1 != '\0' ) &&
                  ( param_5 = param_5 + 1, cVar1 != ':' ) );
    }
    if ( param_2 != (char *)0x0 ) {
        *param_2 = '\0';
    }
    if ( ( *param_5 != '\0' ) &&
         ( ( pcVar2 = strchr( param_5, '/' ), pcVar2 != (char *)0x0 ) ||
           ( pcVar2 = strchr( param_5, '\\' ), pcVar2 != (char *)0x0 ) ) ) {
        pcVar2 = param_5;
        do {
            cVar1 = *pcVar2;
            pcVar2 = pcVar2 + 1;
        } while ( cVar1 != '\0' );
        pcVar3 = param_5 + ( (size_t)pcVar2 - (size_t)( param_5 + 1 ) );
        cVar1 = param_5[(size_t)pcVar2 - (size_t)( param_5 + 1 )];
        while ( cVar1 != '\\' ) {
            pcVar2 = pcVar3 + -1;
            pcVar3 = pcVar3 + -1;
            cVar1 = *pcVar2;
        }
        for ( ; ( param_5 != pcVar3 + 1 && ( *param_5 != '\0' ) );
              param_5 = param_5 + 1 ) {
            if ( param_3 != (char *)0x0 ) {
                *param_3 = *param_5;
                param_3 = param_3 + 1;
            }
        }
    }
    if ( param_3 != (char *)0x0 ) {
        *param_3 = '\0';
    }
    cVar1 = *param_5;
    while ( cVar1 != '\0' ) {
        if ( param_4 != (char *)0x0 ) {
            *param_4 = cVar1;
            param_4 = param_4 + 1;
        }
        if ( cVar1 != '\0' ) {
            param_5 = param_5 + 1;
        }
        cVar1 = *param_5;
    }
    if ( param_4 != (char *)0x0 ) {
        *param_4 = '\0';
    }
}

#ifdef OTDU_UNIX
inline bool IsCharEqualInsensitive(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    return std::equal(a.begin(), a.end(), b.begin(), [](char ac, char bc) {
        return std::tolower(static_cast<unsigned char>(ac)) == std::tolower(static_cast<unsigned char>(bc));
    });
}

#ifdef OTDU_SWITCH
namespace {
    struct CachedFileStat {
        bool bExists = false;
        bool bIsFolder = false;
        uint32_t Size = 0;
    };
    std::mutex gStatCacheMutex;
    std::unordered_map<std::string, CachedFileStat> gStatCache;

    // ResolvePathInsensitive scans whole directories with opendir/readdir +
    // std::filesystem::exists per entry. On the Switch's SD card every one of
    // those is an expensive FAT lookup, and missing banks (probed every frame
    // by the prefetcher/core) re-scan the same directories forever. Remember
    // the result per full path, both positive and negative.
    std::mutex gResolveCacheMutex;
    std::unordered_map<std::string, std::string> gResolveCache;

    bool IsStaticGameDataPath( const std::string &path ) {
        // Case-insensitive: the install folder is "Euro/" (not "EURO/") and
        // paths may or may not carry a leading slash / root prefix.
        std::string lower;
        lower.reserve( path.size() );
        for ( const char c : path ) {
            lower.push_back( static_cast<char>(
                std::tolower( static_cast<unsigned char>( c ) ) ) );
        }
        return lower.find( "/euro/" ) != std::string::npos ||
               lower.find( "/opentdu_data/" ) != std::string::npos ||
               lower.rfind( "euro/", 0 ) == 0 ||
               lower.rfind( "opentdu_data/", 0 ) == 0;
    }
} // namespace
#endif

std::filesystem::path ResolvePathInsensitive(const std::filesystem::path& targetPath) {
#ifdef OTDU_SWITCH
    {
        std::string key = targetPath.string();
        std::lock_guard<std::mutex> lock( gResolveCacheMutex );
        auto it = gResolveCache.find( key );
        if ( it != gResolveCache.end() ) {
            return it->second.empty() ? std::filesystem::path{}
                                      : std::filesystem::path( it->second );
        }
    }
#endif
    SwDbg( "RPI: [%s]\n", targetPath.string().c_str() );
    std::filesystem::path currentResolved = targetPath.root_path();
    SwDbg( "RPI: root=[%s]\n", currentResolved.string().c_str() );

    for (const auto& component : targetPath.relative_path()) {
        std::string targetComponentStr = component.string();
        SwDbg( "RPI: comp=[%s] cur=[%s]\n", targetComponentStr.c_str(),
               currentResolved.string().c_str() );

#ifdef OTDU_SWITCH
        struct stat dirStat;
        if ( ::stat( currentResolved.c_str(), &dirStat ) != 0 ||
             !S_ISDIR( dirStat.st_mode ) ) {
            SwDbg( "RPI: cur not a dir\n" );
            return std::filesystem::path{};
        }
#else
        if (!std::filesystem::exists(currentResolved) || !std::filesystem::is_directory(currentResolved)) {
            SwDbg( "RPI: cur not a dir\n" );
            return std::filesystem::path{};
        }
#endif

        // Scan the directory for a case-insensitive match
        SwDbg( "RPI: scanning dir\n" );
        std::vector<std::string> matches;
        bool bDirReadable = true;
#ifdef OTDU_SWITCH
        // opendir/readdir instead of std::filesystem::directory_iterator:
        // the latter stats every entry, which is a FAT lookup per file on the
        // SD card. We only need the names here.
        {
            DIR *pDir = ::opendir( currentResolved.c_str() );
            if ( pDir == nullptr ) {
                bDirReadable = false;
            } else {
                struct dirent *pEntry = nullptr;
                while ( ( pEntry = ::readdir( pDir ) ) != nullptr ) {
                    std::string entryName = pEntry->d_name;
                    if ( entryName == "." || entryName == ".." ) {
                        continue;
                    }
                    if ( IsCharEqualInsensitive( entryName, targetComponentStr ) ) {
                        matches.push_back( entryName );
                    }
                }
                ::closedir( pDir );
            }
        }
#else
        for (const auto& entry : std::filesystem::directory_iterator(currentResolved)) {
            std::string entryName = entry.path().filename().string();
            if (IsCharEqualInsensitive(entryName, targetComponentStr)) {
                matches.push_back(entryName);
            }
        }
#endif
        SwDbg( "RPI: scan done matches=%zu\n", matches.size() );
        if ( !bDirReadable ) {
            return std::filesystem::path{};
        }

        if (matches.empty()) {
#ifdef OTDU_SWITCH
            if ( IsStaticGameDataPath( targetPath.string() ) ) {
                std::lock_guard<std::mutex> lock( gResolveCacheMutex );
                gResolveCache.emplace( targetPath.string(), std::string() );
            }
#endif
            return std::filesystem::path{};
        }

        std::sort(matches.begin(), matches.end());
        auto exactMatch = std::find(matches.begin(), matches.end(), targetComponentStr);
        const std::string& selectedMatch = (exactMatch != matches.end()) ? *exactMatch : matches.front();

        // Only possible on case-sensitive filesystems (e.g. a partially renamed install)
        if (matches.size() > 1) {
            static std::mutex sReportedLock;
            static std::set<std::string> sReportedPaths;

            const std::filesystem::path duplicatePath = currentResolved / targetComponentStr;
            std::lock_guard<std::mutex> lock(sReportedLock);
            if (sReportedPaths.insert(duplicatePath.string()).second) {
                std::string candidates;
                for (const std::string& match : matches) {
                    candidates += candidates.empty() ? "'" : ", '";
                    candidates += match;
                    candidates += "'";
                }
                OTDU_LOG_WARN("Path '%s' matches %zu entries with different casing (%s); using '%s'. "
                              "Merge them into a single folder to avoid loading mismatched files!\n",
                              duplicatePath.string().c_str(), matches.size(), candidates.c_str(),
                              selectedMatch.c_str());
            }
        }

        currentResolved /= selectedMatch;
    }

#ifdef OTDU_SWITCH
    if ( IsStaticGameDataPath( targetPath.string() ) ) {
        std::lock_guard<std::mutex> lock( gResolveCacheMutex );
        gResolveCache.emplace( targetPath.string(), currentResolved.string() );
    }
#endif
    return currentResolved;
}
#endif


inline bool FileExists( FileIterator *pIterator, const std::string& completeResourcePath ) {
#ifdef OTDU_SWITCH
    // std::filesystem::exists + status + file_size each hit the SD card with
    // its own stat() call; a single stat is several times cheaper here.
    // Every SD metadata op can stall when the card is busy (prefetch reads),
    // and the same asset paths are queried over and over (vehicle rims, banks,
    // shaders...) -> cache the result for the static game data (the save
    // folder is excluded: its content changes at runtime).
    const bool bCacheable = IsStaticGameDataPath( completeResourcePath );
    if ( bCacheable ) {
        std::lock_guard<std::mutex> lock( gStatCacheMutex );
        auto it = gStatCache.find( completeResourcePath );
        if ( it != gStatCache.end() ) {
            const CachedFileStat &cached = it->second;
            if ( !cached.bExists ) {
                return false;
            }
            pIterator->ItInfos.bIsFolder = cached.bIsFolder;
            pIterator->ItInfos.Filename = completeResourcePath;
            pIterator->ItInfos.Size = cached.Size;
            return true;
        }
    }

    CachedFileStat result;
    struct stat fileStat;
    if ( ::stat( completeResourcePath.c_str(), &fileStat ) == 0 ) {
        OTDU_LOG_DEBUG( "File '%s' exists!\n", completeResourcePath.c_str() );
        result.bExists = true;
        result.bIsFolder = S_ISDIR( fileStat.st_mode );
        result.Size = result.bIsFolder
                          ? 0
                          : static_cast<uint32_t>( fileStat.st_size );
    }

    if ( bCacheable ) {
        std::lock_guard<std::mutex> lock( gStatCacheMutex );
        gStatCache.emplace( completeResourcePath, result );
    }

    if ( !result.bExists ) {
        return false;
    }
    pIterator->ItInfos.bIsFolder = result.bIsFolder;
    pIterator->ItInfos.Filename = completeResourcePath;
    pIterator->ItInfos.Size = result.Size;
    return true;
#else
    // Use the non-throwing overloads: a path with characters the FS rejects
    // (e.g. '?' in a car gauge name that resolves to "??") makes the throwing
    // status/exists overloads raise std::filesystem::filesystem_error.
    std::error_code ec;
    if ( std::filesystem::exists( completeResourcePath, ec ) && !ec ) {
        OTDU_LOG_DEBUG( "File '%s' exists!\n", completeResourcePath.c_str() );

        std::filesystem::file_status status =
            std::filesystem::status( completeResourcePath, ec );
        if ( ec ) {
            return false;
        }
        pIterator->ItInfos.bIsFolder = std::filesystem::is_directory( status );
        pIterator->ItInfos.Filename = completeResourcePath;
        pIterator->ItInfos.Size =
            pIterator->ItInfos.bIsFolder
                ? 0
                : static_cast<uint32_t>(
                      std::filesystem::file_size( completeResourcePath, ec ) );

        // TODO: AFAIK those are useless so we can skip all this crap for now...
        // pIterator->ItInfos.CreationDate =
        // std::filesystem::last_write_time(completeResourcePath);
        // pIterator->ItInfos.ModificationDate =
        // std::filesystem::last_write_time(completeResourcePath);

        return true;
    }
    return false;
#endif
}

VirtualFileSystem::VirtualFileSystem()
    : pFirstDeviceHandle( nullptr ),
      flagCaps( 0x2F ),
      name( "<PC>" ),
      defaultUnit( "" ) {}

VirtualFileSystem::~VirtualFileSystem() {}

void VirtualFileSystem::initialize() {
    // TODO: Support multiple type of VFS? (TDU1 only support HDD)
    char pWorkingDirectory[512];

#ifdef OTDU_WIN32
    GetCurrentDirectoryA( 512, pWorkingDirectory );
#elif defined( OTDU_UNIX )
    getcwd( pWorkingDirectory, 512 * sizeof( char ) );
#endif

    setDefaultPath( pWorkingDirectory );

    std::string path = name;
    path += pWorkingDirectory;
    path += "\\";

    gFilePathRegister.registerPath( path );
}

static bool MatchesWildcard( const char *pName, const char *pPattern ) {
    if ( *pPattern == '\0' ) {
        return *pName == '\0';
    }

    if ( *pPattern == '*' ) {
        for ( const char *pSuffix = pName;; pSuffix++ ) {
            if ( MatchesWildcard( pSuffix, pPattern + 1 ) ) {
                return true;
            }
            if ( *pSuffix == '\0' ) {
                return false;
            }
        }
    }

    if ( *pName == '\0' ) {
        return false;
    }

    if ( *pPattern != '?' && tolower( (unsigned char)*pName ) !=
                                 tolower( (unsigned char)*pPattern ) ) {
        return false;
    }

    return MatchesWildcard( pName + 1, pPattern + 1 );
}

bool VirtualFileSystem::findFile( FileIterator *pIterator,
                                  const FileIterator::eOpenMode mode ) {
    // FUN_0060b360
    if ( mode == FileIterator::eOpenMode::FIOM_Close ) {
        pIterator->Matches.clear();
        pIterator->ItHandle = 0;
        return true;
    }

    if ( mode == FileIterator::eOpenMode::FIOM_FindNext ) {
        if ( pIterator->ItHandle < 0 ||
             pIterator->ItHandle >= (int32_t)pIterator->Matches.size() ) {
            return false;
        }
        return FileExists( pIterator,
                           pIterator->Matches[pIterator->ItHandle++] );
    }

    pIterator->Matches.clear();
    pIterator->ItHandle = 0;

    // YOLO: Check for direct access (we're on PC and don't really need to check
    // disk or other kind of external devices)
    std::string completeResourcePath = pIterator->SearchDirectory;
    completeResourcePath += "/";
    completeResourcePath += pIterator->SearchPattern;
    SwDbg( "VFS::findFile complete=[%s]\n", completeResourcePath.c_str() );
    if ( FileExists( pIterator, completeResourcePath ) ) {
        SwDbg( "VFS::findFile direct exists -> true\n" );
        return true;
    }

#ifdef OTDU_UNIX
    // TDU1 filename casing is very inconsistent (codebase, banks and assets). 
    // To avoid patchins assets we do another insensitive lookup on Linux.
    SwDbg( "VFS::findFile calling RPI\n" );
    auto insensitiveFilepath = ResolvePathInsensitive(completeResourcePath);
    SwDbg( "VFS::findFile RPI -> [%s]\n", insensitiveFilepath.string().c_str() );
    if (!insensitiveFilepath.empty()) {
        OTDU_LOG_WARN( "Filepath '%s' casing is incorrect! Found closest match '%s'\n", 
            completeResourcePath.c_str(),insensitiveFilepath.string().c_str() );

        completeResourcePath = insensitiveFilepath.string();

        if ( FileExists( pIterator, completeResourcePath ) ) {
            return true;
        }
    }
#endif

    if ( pIterator->SearchPattern.find_first_of( "*?" ) == std::string::npos ) {
        return false;
    }

    const std::filesystem::path searchPath( completeResourcePath );
    std::filesystem::path searchFolder = searchPath.parent_path();
    std::string namePattern = searchPath.filename().string();
    if ( namePattern == "*.*" ) {
        namePattern = "*";
    }

    std::error_code errorCode;
#ifdef OTDU_UNIX
    if ( !std::filesystem::is_directory( searchFolder, errorCode ) ) {
        searchFolder = ResolvePathInsensitive( searchFolder );
    }
#endif
    if ( searchFolder.empty() ||
         !std::filesystem::is_directory( searchFolder, errorCode ) ) {
        return false;
    }

    std::filesystem::directory_iterator it( searchFolder, errorCode );
    for ( ; !errorCode && it != std::filesystem::directory_iterator();
          it.increment( errorCode ) ) {
        const std::string entryName = it->path().filename().string();
        if ( MatchesWildcard( entryName.c_str(), namePattern.c_str() ) ) {
            pIterator->Matches.push_back( it->path().string() );
        }
    }

    if ( pIterator->Matches.empty() ) {
        return false;
    }

    std::sort( pIterator->Matches.begin(), pIterator->Matches.end() );
    pIterator->ItHandle = 1;
    return FileExists( pIterator, pIterator->Matches[0] );
}

void VirtualFileSystem::setDefaultPath( const char *param_1 ) {
    char pDefaultUnit[512];
    char local_200[512];
    strcpy( local_200, param_1 );

    PathSplit( nullptr, pDefaultUnit, nullptr, nullptr, local_200 );

    defaultUnit = param_1;

    OTDU_LOG_DEBUG( "Default unit set to '%s'\n", defaultUnit.c_str() );
}

bool VirtualFileSystem::getDefaultPath( std::string &param_2 ) {
    param_2 = defaultUnit;
    return !defaultUnit.empty();

    // char cVar1;
    // char *pcVar2;
    // char *pcVar3;

    // pcVar3 = this->pDefaultUnit;
    // pcVar2 = pcVar3;
    // do {
    //     cVar1 = *pcVar2;
    //     pcVar2[(size_t)param_2 - (size_t)pcVar3] = cVar1;
    //     pcVar2 = pcVar2 + 1;
    // } while (cVar1 != '\0');
    // do {
    //     cVar1 = *pcVar3;
    //     pcVar3 = pcVar3 + 1;
    // } while (cVar1 != '\0');
    // return (size_t)pcVar3 - (size_t)(this->pDefaultUnit + 1);
}

VirtualFileSystemRegister::VirtualFileSystemRegister() {}

VirtualFileSystemRegister::~VirtualFileSystemRegister() {}

VirtualFileSystem *VirtualFileSystemRegister::find( const char *param_1 ) {
    for ( VirtualFileSystem *pVFS : vfsList ) {
        if ( pVFS->getName() == param_1 ) {
            return pVFS;
        }
    }

    OTDU_LOG_WARN( "Failed to find VFS with root '%s'", param_1 );
    return nullptr;
}

VirtualFileSystem *VirtualFileSystemRegister::get( std::string &param_2,
                                                   std::string &param_3,
                                                   const bool param_4 ) {
    if ( param_3.empty() ) {
        param_3 = "";
    }

    size_t iVar7 = 0;
    if ( param_3[0] == '<' ) {
        bool bVar1 = false;
        for ( uint32_t i = 1; i < param_3.length(); i++ ) {
            char cVar2 = param_3[i];
            if ( cVar2 == '>' ) {
                bVar1 = true;
                break;
            }

            char cVar3 = cVar2;
            if ( ( '`' < cVar2 ) && ( cVar2 < '{' ) ) {
                cVar3 = cVar2 + -0x20;
            }
            param_2 += cVar3;
            iVar7++;
        }

        if ( !bVar1 ) {
            param_2.clear();
            return nullptr;
        }
    } else {
        iVar7 = gFilePathRegister.getFiler( param_2.c_str() );
    }

    VirtualFileSystem *peVar4 = findVFS( param_2 );
    if ( peVar4 != nullptr ) {
        if ( param_3[0] == '|' ) {
            uint32_t i = 0;
            for ( i = 0; i < param_3.length(); i++ ) {
                char cVar2 = param_3[i];

                if ( ( '`' < cVar2 ) && ( cVar2 < '{' ) ) {
                    cVar2 = cVar2 + -0x20;
                }

                param_2 += cVar2;
                iVar7++;

                if ( param_3[i + 1] == '|' || param_3[i + 1] == '\0' ) {
                    break;
                }
            }

            if ( i < param_3.length() ) {
                return nullptr;
            }
        } else {
            int32_t iVar5 = 0;
            auto pcVar8 = param_3.find( ':' );
            if ( pcVar8 == std::string::npos ) {
                iVar5 = peVar4->getDefaultPath( param_2 );
                iVar7 += iVar5;
            } else {
                for ( size_t i = 1; i < param_3.length(); i++ ) {
                    char cVar3 = param_3[i];
                    if ( ( '`' < cVar3 ) && ( cVar3 < '{' ) ) {
                        cVar3 = cVar3 + -0x20;
                    }

                    param_2[iVar7] = cVar3;
                    iVar7++;
                    if ( cVar3 == ':' )
                        break;
                }
            }
            char local_200[512];
            local_200[0] = '\0';
            char *pcVar9 = nullptr;

            size_t pcVar7 = 0;
            if ( !param_4 ) {
                auto pcVar7 = param_3.find( '/' );
                if ( pcVar7 == std::string::npos ) {
                    pcVar7 = param_3.find( '\\' );
                }
            }
        }

        return peVar4;
    }

    param_2.clear();
    return nullptr;
}

VirtualFileSystem *VirtualFileSystemRegister::findVFS( std::string &param_2 ) {
    for ( VirtualFileSystem *vfs : vfsList ) {
        if ( vfs->getName() == param_2 ||
             vfs->getName() == "<PC>" ) { // TODO: FIXME:
            return vfs;
        }
    }
    return nullptr;
}

void VirtualFileSystemRegister::registerVFS( VirtualFileSystem *pVfs ) {
    vfsList.push_back( pVfs );
}
