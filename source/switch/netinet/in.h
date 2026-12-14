// netinet/in.h shim for Horizon. libnx's <netinet/in.h> provides struct in6_addr
// but is missing struct ipv6_mreq (the IPv6 multicast request struct) that
// asio's multicast_request socket option needs. Pull in the real header, then
// add the one missing type.
#ifndef _SWITCH_NETINET_IN_H
#define _SWITCH_NETINET_IN_H

#include_next <netinet/in.h>

#if !defined(_NETINET_IN_H_IPV6_MREQ_DONE_)
#define _NETINET_IN_H_IPV6_MREQ_DONE_
struct ipv6_mreq {
    struct in6_addr ipv6mr_multiaddr;
    unsigned int    ipv6mr_interface;
};
#endif /* _NETINET_IN_H_IPV6_MREQ_DONE_ */

#endif /* _SWITCH_NETINET_IN_H */
