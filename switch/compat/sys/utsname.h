#pragma once

// POSIX uname(), which newlib on the Switch lacks. Upstream's log
// (src/host/log.cpp) names the kernel with it; here it names Horizon and the
// firmware the console runs.

#include <cstdio>
#include <cstring>

#include <switch.h>

struct utsname
{
    char sysname[65];
    char nodename[65];
    char release[65];
    char version[65];
    char machine[65];
};

static inline int uname(utsname *out)
{
    std::memset(out, 0, sizeof *out);
    std::strcpy(out->sysname, "Horizon");
    std::strcpy(out->nodename, "switch");
    std::strcpy(out->machine, "aarch64");
    const u32 version = hosversionGet();
    std::snprintf(out->release, sizeof out->release, "%u.%u.%u%s", HOSVER_MAJOR(version), HOSVER_MINOR(version),
                  HOSVER_MICRO(version), hosversionIsAtmosphere() ? " (Atmosphere)" : "");
    return 0;
}
