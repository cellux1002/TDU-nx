// signal.h shim for Horizon. newlib on devkitA64 ships no sigaction()/SA_* flags,
// but asio's signal_set_base.hpp references SA_RESTART / SA_NOCLDSTOP /
// SA_NOCLDWAIT for its flags enum unconditionally. Pull in the real header, then
// add the missing flags (values are arbitrary — they are only carried in asio's
// enum, never passed to a sigaction() that Horizon doesn't have).
#ifndef _SWITCH_SIGNAL_H
#define _SWITCH_SIGNAL_H

#include_next <signal.h>

#ifndef SA_NOCLDSTOP
#define SA_NOCLDSTOP 1
#endif
#ifndef SA_NOCLDWAIT
#define SA_NOCLDWAIT 2
#endif
#ifndef SA_RESTART
#define SA_RESTART 4
#endif

#endif /* _SWITCH_SIGNAL_H */
