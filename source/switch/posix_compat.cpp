// readv/writev for Horizon, implemented over libnx's recvmsg/sendmsg.
// Only valid for socket descriptors (asio's only use case).
#include <sys/uio.h>
#include <sys/socket.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <sys/signal.h>
#include <sys/types.h>
#include <sys/iosupport.h>
#include <sys/reent.h>
// libnx service headers have no extern "C" guards of their own (switch.h opens
// the guard around them); include them inside it or the calls get C++ mangled.
#ifdef __cplusplus
extern "C" {
#endif
#include <switch/arm/thread_context.h>
#include <switch/services/fatal.h>
#include <switch/services/fs.h>
#ifdef __cplusplus
}
#endif
#include <stdio.h>

// For the crash handler's anchor log (&main).
int main(int argc, char *argv[]);

extern "C" {

ssize_t readv( int fd, const struct iovec *iov, int iovcnt ) {
    struct msghdr msg;
    memset( &msg, 0, sizeof( msg ) );
    msg.msg_iov    = const_cast<struct iovec *>( iov );
    msg.msg_iovlen = iovcnt;
    return recvmsg( fd, &msg, 0 );
}

ssize_t writev( int fd, const struct iovec *iov, int iovcnt ) {
    struct msghdr msg;
    memset( &msg, 0, sizeof( msg ) );
    msg.msg_iov    = const_cast<struct iovec *>( iov );
    msg.msg_iovlen = iovcnt;
    return sendmsg( fd, &msg, 0 );
}

// Interface name<->index mapping: Horizon exposes none, and these are only used
// for IPv6 scope_id resolution (unused by the online code). Fail gracefully.
char *if_indextoname( unsigned int ifindex, char *ifname ) {
    (void)ifindex;
    (void)ifname;
    return nullptr;
}

unsigned int if_nametoindex( const char *ifname ) {
    (void)ifname;
    return 0;
}

// dlfcn stubs: Horizon has no dynamic loader. volk's dlopen-based loader is never
// used (we call volkInitializeCustom), so these only need to exist to link.
void *dlopen( const char *filename, int flag ) {
    (void)filename;
    (void)flag;
    return nullptr;
}

void *dlsym( void *handle, const char *symbol ) {
    (void)handle;
    (void)symbol;
    return nullptr;
}

int dlclose( void *handle ) {
    (void)handle;
    return 0;
}

char *dlerror( void ) {
    return nullptr;
}

// POSIX process/signal/pipe functions that newlib declares but does not
// implement on the bare-metal devkitA64 target. asio's signal/pipe code and the
// engine reference these; none are meaningful on Horizon (no fork/exec/pipes/
// real signal masking), so they return "not supported" / no-op.

int pthread_sigmask( int how, const sigset_t *set, sigset_t *oldset ) {
    (void)how;
    (void)set;
    (void)oldset;
    return 0;
}

// libnx has no pipe(): asio's select_reactor (pipe_select_interrupter) calls
// pipe() while building an io_context and throws when it fails. Emulate the
// wake-up pipe with two connected loopback UDP sockets: a byte written to one
// end is readable on the other one, and select()/read() behave like a pipe.
int pipe( int fildes[2] ) {
    if ( fildes == nullptr ) {
        errno = EFAULT;
        return -1;
    }
    int readEnd = socket( AF_INET, SOCK_DGRAM, 0 );
    if ( readEnd < 0 ) {
        errno = EMFILE;
        return -1;
    }
    int writeEnd = socket( AF_INET, SOCK_DGRAM, 0 );
    if ( writeEnd < 0 ) {
        close( readEnd );
        errno = EMFILE;
        return -1;
    }

    struct sockaddr_in address;
    memset( &address, 0, sizeof( address ) );
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl( INADDR_LOOPBACK );
    address.sin_port = 0;

    struct sockaddr_in readAddress;
    struct sockaddr_in writeAddress;
    memset( &readAddress, 0, sizeof( readAddress ) );
    memset( &writeAddress, 0, sizeof( writeAddress ) );
    socklen_t readLen = sizeof( readAddress );
    socklen_t writeLen = sizeof( writeAddress );

    if ( bind( readEnd, (struct sockaddr *)&address, sizeof( address ) ) != 0 ||
         bind( writeEnd, (struct sockaddr *)&address, sizeof( address ) ) != 0 ||
         getsockname( readEnd, (struct sockaddr *)&readAddress, &readLen ) != 0 ||
         getsockname( writeEnd, (struct sockaddr *)&writeAddress, &writeLen ) != 0 ||
         connect( readEnd, (struct sockaddr *)&writeAddress, sizeof( writeAddress ) ) != 0 ||
         connect( writeEnd, (struct sockaddr *)&readAddress, sizeof( readAddress ) ) != 0 ) {
        close( readEnd );
        close( writeEnd );
        return -1;
    }

    fildes[0] = readEnd;
    fildes[1] = writeEnd;
    return 0;
}

long sysconf( int name ) {
    (void)name;
    errno = EINVAL;
    return -1;
}

int pause( void ) {
    errno = ENOSYS;
    return -1;
}

pid_t waitpid( pid_t pid, int *stat_loc, int options ) {
    (void)pid;
    (void)stat_loc;
    (void)options;
    errno = ECHILD;
    return -1;
}

int execvp( const char *file, char *const argv[] ) {
    (void)file;
    (void)argv;
    errno = ENOSYS;
    return -1;
}

// NOTE: chdir() is provided by newlib's libsysbase.a (sets the default device
// and path, exactly what we need). Do NOT reimplement it over devops->chdir_r:
// libnx's fsdev_chdir dereferences _REENT->deviceData, which is only set after
// an open() — calling it at startup (via __libnx_init_cwd) crashes on null+0x118.

// Crash handler: libnx defines this as weak; overriding it lets us write the
// faulting PC/LR/FAR to the SD card (raw fs, best effort) before the fatal
// screen, so crashes are localizable without Atmosphère's context reports.
extern int g_nxlinkFd;
void __libnx_exception_handler( ThreadExceptionDump *ctx ) {
    fsInitialize(); // best effort (no-op/error if already up)
    FsFileSystem sdfs;
    if ( R_SUCCEEDED( fsOpenSdCardFileSystem( &sdfs ) ) ) {
        fsFsCreateDirectory( &sdfs, "/switch" );
        fsFsCreateDirectory( &sdfs, "/switch/opentdu" );
        fsFsCreateFile( &sdfs, "/switch/opentdu/crash.log", 0, 0 ); // ignore result
        FsFile f;
        if ( R_SUCCEEDED( fsFsOpenFile( &sdfs, "/switch/opentdu/crash.log",
                                        FsOpenMode_Write | FsOpenMode_Append, &f ) ) ) {
            char buf[512];
            int n = snprintf( buf, sizeof( buf ),
                              "CRASH: desc=0x%X pc=0x%llX lr=0x%llX sp=0x%llX far=0x%llX esr=0x%X\n"
                              "x0=0x%llX x1=0x%llX x2=0x%llX x3=0x%llX\n"
                              "handler=0x%llX main=0x%llX\n",
                              ctx->error_desc,
                              (unsigned long long)ctx->pc.x,
                              (unsigned long long)ctx->lr.x,
                              (unsigned long long)ctx->sp.x,
                              (unsigned long long)ctx->far.x,
                              ctx->esr,
                              (unsigned long long)ctx->cpu_gprs[0].x,
                              (unsigned long long)ctx->cpu_gprs[1].x,
                              (unsigned long long)ctx->cpu_gprs[2].x,
                              (unsigned long long)ctx->cpu_gprs[3].x,
                              (unsigned long long)(uintptr_t)&__libnx_exception_handler,
                              (unsigned long long)(uintptr_t)&main );
            // NOTE: never printf()/write() to the nxlink socket in here — the
            // bsd service dispatch can svcBreak when re-entered from the
            // exception context (sessionmgrAttachClient -> mutexLock), which
            // loses the original crash. Raw fs only.
            if ( n > 0 ) fsFileWrite( &f, 0, buf, (u64)n, FsWriteOption_Flush );
            fsFileClose( &f );
        }
        fsFsClose( &sdfs );
    }
    fatalThrow( ctx->error_desc );
}

// Linker-wrapped abort/assert (see -Wl,--wrap=... in CMakeLists): "silent"
// aborts from libc/Mesa/etc. print the culprit on the nxlink stream.
void __real_abort( void ) __attribute__( ( noreturn ) );
void __wrap_abort( void ) {
    if ( g_nxlinkFd >= 0 ) {
        const char msg[] = "ABORT: abort() called (see log above)\n";
        write( g_nxlinkFd, msg, sizeof( msg ) - 1 );
    }
    __real_abort();
}

void __real___assert_func( const char *file, int line, const char *func,
                           const char *expr );
void __wrap___assert_func( const char *file, int line, const char *func,
                           const char *expr ) {
    char buf[512];
    int n = snprintf( buf, sizeof( buf ), "ASSERT FAILED: %s:%d (%s): %s\n",
                      file ? file : "?", line, func ? func : "?",
                      expr ? expr : "?" );
    if ( g_nxlinkFd >= 0 && n > 0 ) {
        size_t len = (size_t)n < sizeof( buf ) ? (size_t)n : sizeof( buf ) - 1;
        write( g_nxlinkFd, buf, len );
    }
    __real___assert_func( file, line, func, expr );
}

} // extern "C"
