// byteswap.h shim for Horizon (newlib has no <byteswap.h>; glibc/Linux only).
// city.cc uses bswap_16/32/64 in its hash core. GCC provides the builtins.
#ifndef _SWITCH_BYTESWAP_H
#define _SWITCH_BYTESWAP_H

#define bswap_16(x) __builtin_bswap16(x)
#define bswap_32(x) __builtin_bswap32(x)
#define bswap_64(x) __builtin_bswap64(x)

#endif /* _SWITCH_BYTESWAP_H */
