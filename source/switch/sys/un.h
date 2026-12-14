// Minimal <sys/un.h> for Horizon. libnx's socket stack has no AF_UNIX (Unix
// domain sockets), but asio's socket_types.hpp includes this header
// unconditionally. Provide the sockaddr_un type so asio compiles; AF_UNIX is
// defined but never used by the online code (TCP/UDP only).
#ifndef _SYS_UN_H
#define _SYS_UN_H

#include <sys/types.h>

#define AF_UNIX 1
#define AF_LOCAL 1
#define PF_UNIX AF_UNIX
#define PF_LOCAL AF_LOCAL

struct sockaddr_un {
    sa_family_t sun_family; /* AF_UNIX */
    char        sun_path[108];
};

#endif /* _SYS_UN_H */
