// Minimal <sys/uio.h> for Horizon (libnx has struct iovec in <sys/_iovec.h> but
// no <sys/uio.h> and no readv/writev). asio includes this for scatter/gather
// socket I/O. We provide the type via libnx and implement readv/writev on top of
// recvmsg/sendmsg (socket-only, which is all asio uses them for).
#ifndef _SYS_UIO_H
#define _SYS_UIO_H

#include <sys/_iovec.h> // struct iovec (libnx)
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

ssize_t readv(int fd, const struct iovec *iov, int iovcnt);
ssize_t writev(int fd, const struct iovec *iov, int iovcnt);

#ifdef __cplusplus
}
#endif

#endif /* _SYS_UIO_H */
