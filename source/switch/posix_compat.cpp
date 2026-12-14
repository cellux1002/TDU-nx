// readv/writev for Horizon, implemented over libnx's recvmsg/sendmsg.
// Only valid for socket descriptors (asio's only use case).
#include <sys/uio.h>
#include <sys/socket.h>
#include <net/if.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <sys/signal.h>
#include <sys/types.h>
#include <sys/iosupport.h>
#include <sys/reent.h>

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

int pipe( int fildes[2] ) {
    (void)fildes;
    errno = ENOSYS;
    return -1;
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

// newlib for devkitA64 omits the user-facing chdir() even though the devoptab
// chdir_r hook exists (libnx's fsdev registers one for the sdmc: device). Wire
// chdir() to that hook so chdir("sdmc:/...") sets the fsdev default path, making
// subsequent relative fopen()/std::filesystem paths resolve on the SD card.
int chdir( const char *path ) {
    const devoptab_t *devops = GetDeviceOpTab( path );
    if ( devops && devops->chdir_r ) {
        return devops->chdir_r( _REENT, path );
    }
    errno = ENOSYS;
    return -1;
}

} // extern "C"
