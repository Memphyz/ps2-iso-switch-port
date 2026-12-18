// The disc image's reads (the romfs, through fsStorageRead), linked with
// -Wl,--wrap.
//
// The game streams its music and ambience from the disc, 32 KB at a time, and
// the runtime reads them on the thread that runs the game. The SD card usually
// answers in a few ms, but now and then takes 100 to 200, and every thread of
// the game waited: a late frame each 15 s or so. Here a read that continues an
// earlier one makes a thread of its own load the next 256 KB blocks, so that
// the card's slow answers are over long before the game asks. A read nobody
// foresaw goes to the card as before, and its block is kept for the next time. GOW_IO_READAHEAD=0 turns it off.
//
// Reads that did go to the card on the caller's thread, and those of the SD
// (fsFileRead), are timed for the hitch trap of gow_nx_profile.cpp.

#include "gow_nx_io.h"

#include "side_thread.h"

#include <switch.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

GowIoTotals g_gowIo;

extern "C"
{
    Result __real_fsStorageRead(FsStorage *storage, s64 offset, void *buffer, u64 size);
    Result __real_fsFileRead(FsFile *file, s64 offset, void *buffer, u64 size, u32 option, u64 *done);
}

namespace
{
    struct Timed
    {
        uint64_t start = armGetSystemTick();
        uint64_t size;
        explicit Timed(uint64_t bytes) : size(bytes) {}
        ~Timed()
        {
            const uint64_t ns = armTicksToNs(armGetSystemTick() - start);
            g_gowIo.reads.fetch_add(1, std::memory_order_relaxed);
            g_gowIo.bytes.fetch_add(size, std::memory_order_relaxed);
            g_gowIo.ns.fetch_add(ns, std::memory_order_relaxed);
            uint64_t worst = g_gowIo.worstNs.load(std::memory_order_relaxed);
            while (ns > worst && !g_gowIo.worstNs.compare_exchange_weak(worst, ns, std::memory_order_relaxed))
            {
            }
        }
    };

    constexpr s64 kBlock = 256 * 1024;
    constexpr int kBlocks = 128; // 32 MB, fixed
    constexpr int kAhead = 3;    // blocks loaded from where a stream is
    constexpr int kStreams = 16; // streams followed at once
    constexpr s64 kSkip = 64 * 1024; // a stream may skip this much and still be one

    enum class State : uint8_t
    {
        Empty,
        Wanted,
        Loading,
        Ready,
    };
    struct Block
    {
        s64 index = -1;
        uint64_t used = 0;
        State state = State::Empty;
    };

    Mutex s_lock;
    CondVar s_wanted, s_loaded;
    Block s_blocks[kBlocks];
    uint8_t *s_memory = nullptr;
    FsStorage *s_storage = nullptr; // the game's romfs: the first one read
    s64 s_storageSize = 0;
    struct Stream
    {
        s64 next = -1;
        uint64_t used = 0;
    } s_streams[kStreams];
    uint64_t s_clock = 0;
    bool s_started = false, s_off = false;

    Block *find(s64 index)
    {
        for (Block &block : s_blocks)
            if (block.index == index && block.state != State::Empty)
                return &block;
        return nullptr;
    }

    void loader(void *)
    {
        mutexLock(&s_lock);
        for (;;)
        {
            Block *next = nullptr;
            for (Block &block : s_blocks)
                if (block.state == State::Wanted && (!next || block.used < next->used))
                    next = &block;
            if (!next)
            {
                condvarWait(&s_wanted, &s_lock);
                continue;
            }
            next->state = State::Loading;
            const s64 at = next->index * kBlock;
            const u64 size = static_cast<u64>(std::min<s64>(kBlock, s_storageSize - at));
            mutexUnlock(&s_lock);
            const Result rc = __real_fsStorageRead(s_storage, at, s_memory + (next - s_blocks) * kBlock, size);
            mutexLock(&s_lock);
            next->state = R_SUCCEEDED(rc) ? State::Ready : State::Empty;
            condvarWakeAll(&s_loaded);
        }
    }

    // Asks for a block, in the place of the one unused for longest.
    void want(s64 index)
    {
        if (index * kBlock >= s_storageSize)
            return;
        if (Block *block = find(index))
        {
            block->used = ++s_clock;
            return;
        }
        Block *oldest = nullptr;
        for (Block &block : s_blocks)
            if ((block.state == State::Empty || block.state == State::Ready) && (!oldest || block.used < oldest->used))
                oldest = &block;
        if (!oldest)
            return;
        *oldest = {index, ++s_clock, State::Wanted};
        condvarWakeOne(&s_wanted);
    }

    // Follows the streams; true when this read continues one.
    bool continues(s64 offset, s64 end)
    {
        Stream *oldest = &s_streams[0];
        for (Stream &stream : s_streams)
        {
            if (stream.next >= 0 && offset >= stream.next && offset <= stream.next + kSkip)
            {
                stream = {end, ++s_clock};
                return true;
            }
            if (stream.used < oldest->used)
                oldest = &stream;
        }
        *oldest = {end, ++s_clock};
        return false;
    }

    // Copies the read out of loaded blocks; false when one of them is missing.
    bool fromBlocks(s64 offset, uint8_t *out, s64 size)
    {
        for (s64 i = offset / kBlock; i <= (offset + size - 1) / kBlock; ++i)
        {
            Block *block = find(i);
            if (!block || block->state == State::Wanted)
                return false;
            // in flight: what is left of that read is less than a new one
            while (block->index == i && block->state == State::Loading)
                condvarWait(&s_loaded, &s_lock);
            if (block->index != i || block->state != State::Ready)
                return false;
        }
        while (size > 0)
        {
            Block *block = find(offset / kBlock);
            if (!block || block->state != State::Ready)
                return false;
            const s64 inside = offset % kBlock, part = std::min(size, kBlock - inside);
            std::memcpy(out, s_memory + (block - s_blocks) * kBlock + inside, static_cast<size_t>(part));
            block->used = ++s_clock;
            offset += part, out += part, size -= part;
        }
        return true;
    }

    bool readAhead(FsStorage *storage, s64 offset, void *buffer, u64 size)
    {
        if (size == 0 || size > static_cast<u64>(kBlock) || offset < 0)
            return false;
        mutexLock(&s_lock);
        if (!s_started)
        {
            s_started = true;
            const char *value = std::getenv("GOW_IO_READAHEAD");
            s_off = (value && value[0] == '0') || R_FAILED(fsStorageGetSize(storage, &s_storageSize));
            if (!s_off)
                s_memory = static_cast<uint8_t *>(std::malloc(kBlocks * kBlock));
            if (s_memory)
            {
                s_storage = storage;
                static Thread thread;
                startSideThread(thread, loader);
            }
        }
        bool served = false;
        if (s_memory && storage == s_storage)
        {
            const s64 end = offset + static_cast<s64>(size);
            const bool stream = continues(offset, end);
            served = fromBlocks(offset, static_cast<uint8_t *>(buffer), static_cast<s64>(size));
            // a first read brings its own block too: ambience loops and repeated
            // sounds start again from the same place
            if (!stream)
                want(offset / kBlock);
            else
                for (int i = 0; i < kAhead; ++i)
                    want(end / kBlock + i);
        }
        mutexUnlock(&s_lock);
        if (served)
            g_gowIo.ahead.fetch_add(1, std::memory_order_relaxed);
        return served;
    }
}

extern "C"
{
    Result __wrap_fsStorageRead(FsStorage *storage, s64 offset, void *buffer, u64 size)
    {
        Timed timed(size);
        if (readAhead(storage, offset, buffer, size))
            return 0;
        return __real_fsStorageRead(storage, offset, buffer, size);
    }

    Result __wrap_fsFileRead(FsFile *file, s64 offset, void *buffer, u64 size, u32 option, u64 *done)
    {
        Timed timed(size);
        return __real_fsFileRead(file, offset, buffer, size, option, done);
    }
}
