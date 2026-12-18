#pragma once
// Switch debug logging is disabled: logging (nxlink socket + SD log file) was
// a measurable stutter source (blocking write() per line). SwDbg and its
// throttled heap report are kept as no-ops so the call sites stay compilable.
#ifdef OTDU_SWITCH
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <malloc.h>
#include <switch.h>
extern int g_nxlinkFd;
#define SwDbg( ... ) ( (void)0 )
#else
#define SwDbg( ... ) ( (void)0 )
#endif
