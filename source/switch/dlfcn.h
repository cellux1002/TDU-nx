// dlfcn.h shim for Horizon. There is no dynamic loader (no .so loading), but
// volk.c includes <dlfcn.h> unconditionally on non-Windows. volk's dlopen-based
// loader is never used on Switch (we call volkInitializeCustom), so these
// declarations only need to compile; the stubs live in posix_compat.cpp.
#ifndef _SWITCH_DLFCN_H
#define _SWITCH_DLFCN_H

#define RTLD_NOW   2
#define RTLD_LOCAL 0
#define RTLD_LAZY  1
#define RTLD_GLOBAL 4

#ifdef __cplusplus
extern "C" {
#endif

void *dlopen(const char *filename, int flag);
void *dlsym(void *handle, const char *symbol);
int   dlclose(void *handle);
char *dlerror(void);

#ifdef __cplusplus
}
#endif

#endif /* _SWITCH_DLFCN_H */
