#pragma once

// switch/src/nx_disc_cache.cpp: the disc image read in 256 KB blocks, ahead.

#include <cstddef>
#include <string>

namespace nx_disc_cache
{
    // A descriptor just opened on `path` with open's `flags`: served from
    // here if it is a disc image (.iso, .bin of 32 MB or more) opened to read.
    void opened(int fd, const char *path, int flags);
    // A read of a served descriptor, true with `got` set; false otherwise.
    bool read(int fd, void *buf, size_t n, long &got);
    // Since the last call, for the [diag] line.
    std::string stats();
}
