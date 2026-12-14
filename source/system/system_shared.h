#pragma once

#ifdef OTDU_WIN32
#define WIN32_LEAN_AND_MEAN
#define NOIME
#define NOGDICAPMASKS
#define NOMENUS
#define NOKEYSTATES
#define NORASTEROPS
#define OEMRESOURCE
#define NOATOM
#define NOMEMMGR
#define NOMETAFILE
#define NOOPENFILE
#define NOSCROLL
#define NOSERVICE
#define NOSOUND
#define NOWH
#define NOCOMM
#define NOKANJI
#define NOHELP
#define NOPROFILER
#define NODEFERWINDOWPOS
#define NOMCX
#define NOCRYPT
#define NOMINMAX
#include <windows.h>

#include <WinUser.h>
#include <timeapi.h>
#include <Shlobj.h>

// TODO: Figure out who owns this...
extern HINSTANCE gHINSTANCE;
extern int32_t gNCmdShow;

#define OTDU_MAX_PATH MAX_PATH

#elif defined( OTDU_UNIX )
#include <fcntl.h>
#include <semaphore.h>
#include <stdlib.h>
#include <sys/file.h>
#include <spawn.h>
#include <sys/types.h>
#include <unistd.h>
#include <vector>

extern char **environ;

#if defined( OTDU_MACOS )
#include <CoreFoundation/CoreFoundation.h>
#include <mach-o/dyld.h>
#include <sys/sysctl.h>

#undef kInvalidID
#endif
#define OTDU_MAX_PATH PATH_MAX
#endif

namespace TestDrive {
#if defined( OTDU_WIN32 )
#if defined( _WIN64 )
    inline void *Alloc( const size_t size ) { return malloc( size ); }

    inline void *Realloc( void *pMemory, size_t size ) {
        return realloc( pMemory, size );
    }

    inline void Free( void *pMemory ) { free( pMemory ); }
#else
    // x86 CRT malloc is only 8 bytes aligned; Eigen types (and SSE code) need
    // 16 bytes alignment (see
    // https://github.com/opentestdriveunlimited/OpenTestDriveUnlimited/issues/605)
    inline void *Alloc( const size_t size ) {
        return _aligned_malloc( size, 0x10 );
    }

    inline void *Realloc( void *pMemory, size_t size ) {
        return _aligned_realloc( pMemory, size, 0x10 );
    }

    inline void Free( void *pMemory ) { _aligned_free( pMemory ); }
#endif

    inline void *AllocAligned( const size_t size,
                               const size_t alignment = 0x10 ) {
        return _aligned_malloc( size, alignment );
    }

    inline void FreeAligned( void *pMemory ) { _aligned_free( pMemory ); }

    inline void GetWorkingDir( char *pBuffer, const size_t size ) {
        GetCurrentDirectoryA( static_cast<DWORD>( size ), pBuffer );
    }

    inline HANDLE gRunLockMutex = nullptr;

    inline bool IsAlreadyRunning() {
        gRunLockMutex =
            CreateMutexA( (LPSECURITY_ATTRIBUTES)0x0, 0, "TestDriveUnlimited" );
        HRESULT mutexCreationResult = GetLastError();
        return ( mutexCreationResult == ERROR_ALREADY_EXISTS );
    }

    // OTDU_ADDITION (restart): the relaunched process must take the lock
    inline void ReleaseRunLock() {
        if ( gRunLockMutex != nullptr ) {
            CloseHandle( gRunLockMutex );
            gRunLockMutex = nullptr;
        }
    }

    inline bool RelaunchProcess( const char **, const int32_t ) {
        char executablePath[MAX_PATH] = {};
        if ( GetModuleFileNameA( nullptr, executablePath, MAX_PATH ) == 0 ) {
            return false;
        }
        STARTUPINFOA startupInfo = {};
        startupInfo.cb = sizeof( startupInfo );
        PROCESS_INFORMATION processInfo = {};
        std::string commandLine = GetCommandLineA();
        if ( !CreateProcessA( executablePath, commandLine.data(), nullptr,
                              nullptr, FALSE, 0, nullptr, nullptr, &startupInfo,
                              &processInfo ) ) {
            return false;
        }
        CloseHandle( processInfo.hThread );
        CloseHandle( processInfo.hProcess );
        return true;
    }

    inline uint64_t GetAvailableVirtualMemory() {
        MEMORYSTATUSEX memoryStatus = { 0 };
        memoryStatus.dwLength = 64;

        GlobalMemoryStatusEx( &memoryStatus );
        return memoryStatus.ullTotalPhys;
    }

    inline void
    DisplayMessageBox( const char *pErrorMessage,
                       const char *pWindowTitle = "Test Drive Unlimited" ) {
        MessageBoxA( 0, pErrorMessage, pWindowTitle, 0 );
    }

    inline bool RetrieveUsername( std::string &username ) {
        username.resize( 0x100 );
        DWORD usernameLength = 0x0;
        BOOL result = GetUserNameA( username.data(), &usernameLength );
        return result;
    }
#elif defined( OTDU_UNIX )
    inline void *Alloc( const size_t size ) { return malloc( size ); }

    inline void *Realloc( void *pMemory, size_t size ) {
        return realloc( pMemory, size );
    }

    inline void Free( void *pMemory ) { free( pMemory ); }

    inline void *AllocAligned( const size_t size,
                               const size_t alignment = 0x10 ) {
        size_t a = alignment < sizeof( void * ) ? sizeof( void * ) : alignment;
        void *pMemory = nullptr;
        if ( posix_memalign( &pMemory, a, size ) != 0 ) {
            return nullptr;
        }
        return pMemory;
    }

    inline void FreeAligned( void *pMemory ) { free( pMemory ); }

    inline void GetWorkingDir( char *pBuffer, const size_t size ) {
        getcwd( pBuffer, size );
    }

    inline int gRunLockFile = -1;

    inline bool IsAlreadyRunning() {
#if defined( OTDU_SWITCH )
        // Horizon enforces single-instance at the OS level; no flock available.
        return false;
#else
        int pid_file = open( "/tmp/opentdu.pid", O_CREAT | O_RDWR, 0666 );
        gRunLockFile = pid_file;
        int rc = flock( pid_file, LOCK_EX | LOCK_NB );
        if ( rc ) {
            return ( EWOULDBLOCK == errno );
        }

        return false;
#endif
    }

    // OTDU_ADDITION (restart): the relaunched process must take the lock (a
    // spawned child would otherwise inherit the locked descriptor)
    inline void ReleaseRunLock() {
#if defined( OTDU_SWITCH )
        (void)gRunLockFile;
#else
        if ( gRunLockFile != -1 ) {
            flock( gRunLockFile, LOCK_UN );
            close( gRunLockFile );
            gRunLockFile = -1;
        }
#endif
    }

    inline bool RelaunchProcess( const char **pArgs, const int32_t argCount ) {
#if defined( OTDU_IOS ) || defined( OTDU_SWITCH )
        // iOS bundles and Horizon: no /proc/self/exe, no posix_spawn.
        return false;
#else
        char executablePath[PATH_MAX] = {};
#if defined( OTDU_MACOS )
        uint32_t pathSize = sizeof( executablePath );
        if ( _NSGetExecutablePath( executablePath, &pathSize ) != 0 ) {
            return false;
        }
#else
        const ssize_t length = readlink( "/proc/self/exe", executablePath,
                                         sizeof( executablePath ) - 1 );
        if ( length <= 0 ) {
            return false;
        }
        executablePath[length] = '\0';
#endif
        std::vector<char *> args;
        args.push_back( executablePath );
        for ( int32_t i = 1; i < argCount; i++ ) {
            args.push_back( const_cast<char *>( pArgs[i] ) );
        }
        args.push_back( nullptr );
        pid_t pid = 0;
        return posix_spawn( &pid, executablePath, nullptr, nullptr, args.data(),
                            environ ) == 0;
#endif
    }

    inline uint64_t GetAvailableVirtualMemory() {
#if defined( OTDU_MACOS )
        size_t pagesz = sysconf( _SC_PAGE_SIZE );
        uint64_t mem = 0ull;
        size_t len = sizeof( mem );
        sysctlbyname( "hw.memsize", &mem, &len, NULL, 0 );
        return mem;
#elif defined( OTDU_SWITCH )
        // newlib has no _SC_PHYS_PAGES; the Switch has a fixed 4 GB LPDDR4.
        return 4ull * 1024 * 1024 * 1024;
#else
        long pages = sysconf( _SC_PHYS_PAGES );
        long page_size = sysconf( _SC_PAGE_SIZE );
        return pages * page_size;
#endif
    }

    inline void
    DisplayMessageBox( const char *pErrorMessage,
                       const char *pWindowTitle = "Test Drive Unlimited" ) {
        SDL_ShowSimpleMessageBox( SDL_MESSAGEBOX_ERROR, pWindowTitle,
                                  pErrorMessage, nullptr );
    }

    inline bool RetrieveUsername( std::string &username ) {
#if defined( OTDU_SWITCH )
        username = "player";
        return true;
#else
        username.resize( 0x100 );
        int32_t result = getlogin_r( username.data(), username.size() );
        return result == 0;
#endif
    }
#endif
} // namespace TestDrive
