// What was read from the disc image and the SD card so far (gow_nx_io.cpp).
#pragma once

#include <atomic>
#include <cstdint>

struct GowIoTotals
{
    std::atomic<uint64_t> reads{0}, bytes{0}, ns{0}, worstNs{0};
    std::atomic<uint64_t> ahead{0}; // reads served from blocks loaded ahead
};
extern GowIoTotals g_gowIo;
