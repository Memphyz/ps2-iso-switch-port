#pragma once

// newlib has no dynamic loader, and the Switch cannot load code at run time.
// The runtime's background VU1 compiler (src/lib/vu/ps2_vu1_jit.inl, enabled
// by GOW_VU1N_JIT) builds a shared library and dlopens it; here loading always
// fails, so it never takes over and the VU1 runs its precompiled code.

#define RTLD_LAZY 0x1
#define RTLD_NOW 0x2
#define RTLD_LOCAL 0x0
#define RTLD_GLOBAL 0x100

#ifdef __cplusplus
extern "C" {
#endif

static inline void *dlopen(const char *, int) { return 0; }
static inline void *dlsym(void *, const char *) { return 0; }
static inline int dlclose(void *) { return 0; }
static inline char *dlerror(void) { return (char *)"dynamic loading is not available on the Switch"; }

#ifdef __cplusplus
}
#endif
