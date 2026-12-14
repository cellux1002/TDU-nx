// net/if.h shim for Horizon. libnx's <net/if.h> declares struct if_nameindex but
// comments out if_indextoname()/if_nametoindex() (Horizon has no interface
// name<->index mapping). asio uses these for IPv6 scope_id resolution. Pull in
// the real header, then declare the two functions (stubs implemented in
// posix_compat.cpp).
#ifndef _SWITCH_NET_IF_H
#define _SWITCH_NET_IF_H

#include_next <net/if.h>

#ifdef __cplusplus
extern "C" {
#endif
char *if_indextoname(unsigned int ifindex, char *ifname);
unsigned int if_nametoindex(const char *ifname);
#ifdef __cplusplus
}
#endif

#endif /* _SWITCH_NET_IF_H */
