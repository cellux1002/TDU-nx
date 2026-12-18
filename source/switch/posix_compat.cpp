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
#include <switch/kernel/svc.h>
#include <switch/kernel/thread.h>
#include <switch/services/fatal.h>
#include <switch/services/fs.h>
#ifdef __cplusplus
}
#endif
#include <stdio.h>
#include <stdlib.h>
#include "thread_affinity.h"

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
// faulting PC/LR/FAR (plus a frame-pointer backtrace) to the SD card (raw fs,
// best effort) before the fatal screen, so crashes are localizable without
// Atmosphère's context reports.
//
// The report contains runtime addresses; resolve them with the unstripped
// build/bin/tdu-nx.elf:
//     addr2line -e tdu-nx.elf -f -C 0x<pc>-0x<base>
//     base = <main runtime address> - <main symbol value in tdu-nx.elf>
// The report prints main and __libnx_exception_handler runtime addresses as
// anchors.
extern int g_nxlinkFd;

// Bigger stack for the handler: the default 0x400 from libnx is too small for
// snprintf/backtrace work (frame-pointer walk + formatting).
extern "C" {
alignas( 16 ) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof( __nx_exception_stack );
}

// Walk the AArch64 frame-pointer chain starting at the faulting frame.
// [x29] = previous fp, [x29+8] = return address (the instruction after bl).
// Returns the number of frames written to out (including the faulting pc/lr).
static int walkBacktrace( u64 fp, u64 sp, u64 lr, u64 pc, u64 *out,
                          int maxFrames ) {
    int count = 0;
    if ( maxFrames <= 0 ) {
        return 0;
    }
    out[count++] = pc;
    if ( lr != 0 && ( lr & 0xff00000000000000ULL ) == 0 ) {
        if ( count < maxFrames ) {
            out[count++] = lr;
        }
    }
    // Frame-pointer walk. Guard the read: reading an unmapped page inside
    // this handler would fault again and loop. Keep the walk conservative.
    // [fp] = previous frame pointer, [fp + 8] = return address.
    u64 cur = fp;
    u64 stackHi = ( sp & ~0xFFFULL ) + 0x1000000ULL; // 16 MB window heuristic
    while ( cur >= sp && cur < stackHi && ( cur & 7 ) == 0 ) {
        u32 pageInfo = 0;
        MemoryInfo mi = {};
        // Only read inside a mapped, readable region.
        if ( R_FAILED( svcQueryMemory( &mi, &pageInfo, cur ) ) ||
             ( mi.perm & Perm_R ) == 0 || cur < mi.addr ||
             cur > mi.addr + mi.size - sizeof( u64 ) * 2 ) {
            break;
        }
        const volatile u64 *pFrame =
            reinterpret_cast<const volatile u64 *>( cur );
        const u64 nextFp = pFrame[0];
        const u64 retAddr = pFrame[1];
        if ( retAddr == 0 || ( retAddr & 0xff00000000000000ULL ) != 0 ||
             nextFp <= cur ) {
            break;
        }
        if ( count >= maxFrames ) {
            break;
        }
        out[count++] = retAddr;
        cur = nextFp;
    }
    return count;
}

void __libnx_exception_handler( ThreadExceptionDump *ctx ) {
    // NOTE: never printf()/write() to the nxlink socket in here — the bsd
    // service dispatch can svcBreak when re-entered from the exception
    // context (sessionmgrAttachClient -> mutexLock), which loses the original
    // crash. Raw fs only.
    fsInitialize(); // best effort (no-op/error if already up)
    FsFileSystem sdfs;
    if ( R_SUCCEEDED( fsOpenSdCardFileSystem( &sdfs ) ) ) {
        fsFsCreateDirectory( &sdfs, "/switch" );
        fsFsCreateDirectory( &sdfs, "/switch/tdu-nx" );
        fsFsCreateFile( &sdfs, "/switch/tdu-nx/crash.log", 0, 0 ); // ignore result
        FsFile f;
        if ( R_SUCCEEDED( fsFsOpenFile( &sdfs, "/switch/tdu-nx/crash.log",
                                        FsOpenMode_Write | FsOpenMode_Append, &f ) ) ) {
            u64 crashTid = 0;
            svcGetThreadId( &crashTid, CUR_THREAD_HANDLE );
            // Build the whole report in one buffer and write it in a single
            // call: with FsOpenMode_Append the write lands at the end of the
            // file regardless of the offset argument. Keeping it to one write
            // also avoids relying on per-write ordering.
            char report[4096];
            int n = snprintf( report, sizeof( report ),
                              "==== TDU-nx CRASH ====\n"
                              "tid=0x%llX\n"
                              "desc=0x%X pc=0x%llX lr=0x%llX fp=0x%llX sp=0x%llX far=0x%llX esr=0x%X pstate=0x%X\n"
                              "x0=0x%llX x1=0x%llX x2=0x%llX x3=0x%llX x4=0x%llX x5=0x%llX x6=0x%llX x7=0x%llX\n"
                              "x8=0x%llX x9=0x%llX x10=0x%llX x11=0x%llX x12=0x%llX x13=0x%llX\n"
                              "x14=0x%llX x15=0x%llX x16=0x%llX x17=0x%llX x18=0x%llX x19=0x%llX\n"
                              "x20=0x%llX x21=0x%llX x22=0x%llX x23=0x%llX x24=0x%llX x25=0x%llX\n"
                              "x26=0x%llX x27=0x%llX x28=0x%llX\n"
                              "handler=0x%llX main=0x%llX\n",
                              (unsigned long long)crashTid,
                              ctx->error_desc,
                              (unsigned long long)ctx->pc.x,
                              (unsigned long long)ctx->lr.x,
                              (unsigned long long)ctx->fp.x,
                              (unsigned long long)ctx->sp.x,
                              (unsigned long long)ctx->far.x,
                              ctx->esr,
                              ctx->pstate,
                              (unsigned long long)ctx->cpu_gprs[0].x,
                              (unsigned long long)ctx->cpu_gprs[1].x,
                              (unsigned long long)ctx->cpu_gprs[2].x,
                              (unsigned long long)ctx->cpu_gprs[3].x,
                              (unsigned long long)ctx->cpu_gprs[4].x,
                              (unsigned long long)ctx->cpu_gprs[5].x,
                              (unsigned long long)ctx->cpu_gprs[6].x,
                              (unsigned long long)ctx->cpu_gprs[7].x,
                              (unsigned long long)ctx->cpu_gprs[8].x,
                              (unsigned long long)ctx->cpu_gprs[9].x,
                              (unsigned long long)ctx->cpu_gprs[10].x,
                              (unsigned long long)ctx->cpu_gprs[11].x,
                              (unsigned long long)ctx->cpu_gprs[12].x,
                              (unsigned long long)ctx->cpu_gprs[13].x,
                              (unsigned long long)ctx->cpu_gprs[14].x,
                              (unsigned long long)ctx->cpu_gprs[15].x,
                              (unsigned long long)ctx->cpu_gprs[16].x,
                              (unsigned long long)ctx->cpu_gprs[17].x,
                              (unsigned long long)ctx->cpu_gprs[18].x,
                              (unsigned long long)ctx->cpu_gprs[19].x,
                              (unsigned long long)ctx->cpu_gprs[20].x,
                              (unsigned long long)ctx->cpu_gprs[21].x,
                              (unsigned long long)ctx->cpu_gprs[22].x,
                              (unsigned long long)ctx->cpu_gprs[23].x,
                              (unsigned long long)ctx->cpu_gprs[24].x,
                              (unsigned long long)ctx->cpu_gprs[25].x,
                              (unsigned long long)ctx->cpu_gprs[26].x,
                              (unsigned long long)ctx->cpu_gprs[27].x,
                              (unsigned long long)ctx->cpu_gprs[28].x,
                              (unsigned long long)(uintptr_t)&__libnx_exception_handler,
                              (unsigned long long)(uintptr_t)&main );
            if ( n < 0 ) {
                n = 0;
            } else if ( (size_t)n >= sizeof( report ) ) {
                n = static_cast<int>( sizeof( report ) - 1 );
            }

            u64 frames[32];
            const int frameCount = walkBacktrace(
                ctx->fp.x, ctx->sp.x, ctx->lr.x, ctx->pc.x, frames, 32 );
            for ( int i = 0; i < frameCount; i++ ) {
                const int m = snprintf( report + n,
                                        sizeof( report ) - (size_t)n,
                                        "bt[%d]=0x%llX\n", i,
                                        (unsigned long long)frames[i] );
                if ( m <= 0 || (size_t)m >= sizeof( report ) - (size_t)n ) {
                    break;
                }
                n += m;
            }
            if ( n > 0 ) {
                fsFileWrite( &f, 0, report, (u64)n, FsWriteOption_Flush );
            }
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

// Default thread stack on Switch is only 128 KB (libnx's __syscall_thread_create
// uses 128*1024 when no stack size is requested, which is what every std::thread
// gets since libstdc++ passes a default-constructed pthread_attr_t). Jolt's
// collision path (EPAPenetrationDepth alone has a 34 KB frame) overflows that on
// its JobSystemThreadPool workers and faults on the stack push (data abort,
// far == sp). Give every default-sized std::thread 1 MB instead — same reserve
// we use for TestDriveThread (kPosixStackReserve in core/thread.cpp).
static constexpr size_t kSwitchDefaultThreadStackSize = 1024u * 1024u;

// Per-creating-thread affinity hint for new threads (see thread_affinity.h).
// Default: pin new threads to core 0 (off the main thread's core 2; core 1 is
// reserved for physics/Jolt).
static thread_local int gSwitchNewThreadCore = 0;
static thread_local int gSwitchNewThreadPriority = -1;

using SwitchThreadFunc = void *( * )( void * );
struct SwitchThreadStartInfo {
    SwitchThreadFunc pFunc;
    void *pArg;
    int core;
    int priority;
};

static void *SwitchThreadTrampoline( void *pParam ) {
    SwitchThreadStartInfo *pStart = static_cast<SwitchThreadStartInfo *>( pParam );
    const SwitchThreadFunc pFunc = pStart->pFunc;
    void *pArg = pStart->pArg;
    const int core = pStart->core;
    const int priority = pStart->priority;
    free( pStart );

    const Handle self = threadGetCurHandle();
    if ( core >= 0 && core <= 2 ) {
        svcSetThreadCoreMask( self, core, 1u << core );
    }
    if ( priority >= 0 ) {
        svcSetThreadPriority( self, static_cast<u32>( priority ) );
    }
    return pFunc( pArg );
}

void SwitchPinCurrentThread( int core, int priority ) {
    if ( core < 0 || core > 2 ) {
        return;
    }
    const Handle self = threadGetCurHandle();
    svcSetThreadCoreMask( self, core, 1u << core );
    if ( priority >= 0 ) {
        svcSetThreadPriority( self, static_cast<u32>( priority ) );
    }
}

void SwitchSetNewThreadAffinity( int core, int priority ) {
    // -1 = back to the default policy (core 0)
    gSwitchNewThreadCore = ( core >= 0 ) ? core : 0;
    gSwitchNewThreadPriority = priority;
}

int __real___syscall_thread_create( void **ppThread, void *(*pFunc)( void * ),
                                     void *pArg, void *pStackAddr,
                                     size_t stackSize );
int __wrap___syscall_thread_create( void **ppThread, void *(*pFunc)( void * ),
                                     void *pArg, void *pStackAddr,
                                     size_t stackSize ) {
    if ( stackSize == 0 ) {
        stackSize = kSwitchDefaultThreadStackSize;
    }
    if ( gSwitchNewThreadCore >= 0 || gSwitchNewThreadPriority >= 0 ) {
        SwitchThreadStartInfo *pStart = static_cast<SwitchThreadStartInfo *>(
            malloc( sizeof( SwitchThreadStartInfo ) ) );
        if ( pStart != nullptr ) {
            pStart->pFunc = pFunc;
            pStart->pArg = pArg;
            pStart->core = gSwitchNewThreadCore;
            pStart->priority = gSwitchNewThreadPriority;
            return __real___syscall_thread_create(
                ppThread, &SwitchThreadTrampoline, pStart, pStackAddr,
                stackSize );
        }
    }
    return __real___syscall_thread_create( ppThread, pFunc, pArg, pStackAddr,
                                           stackSize );
}

} // extern "C"
