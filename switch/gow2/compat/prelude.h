#pragma once

// Forced into every runtime and game source of the God of War build (-include):
// what newlib lacks and the runtime's headers use.

#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// newlib has no timegm (include/runtime/native_save_slots.h). Defined in
// switch/gow/src/nx_compat.c.
time_t timegm(struct tm *tm);

#ifdef __cplusplus
}
#endif
