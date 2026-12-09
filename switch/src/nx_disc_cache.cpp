// The disc image, read ahead. Upstream reads the ISO a 2 KB sector at a
// time, a seekg and a read each (ps2_disc_image.cpp's readFrame), and a seek
// drops the stream's buffer, so every sector was its own request to the SD:
// in a song the game's thread streamed its audio as 32 of them a frame,
// 6 to 24 ms of a 33 ms frame, up to 8 ms each (the [diag] lines and
// [hitch] game ones, docs/guia/09-desempenho.md).
//
// Here a descriptor opened on a .iso or .bin (each disc of the three games) is served from 256 KB blocks, read through a
// descriptor of its own (the SD's or a complete edition's romfs), kept in a small LRU, and the block after the
// one read is fetched ahead by a thread of its own: a stream reads its next
// sectors from memory. Its position is kept here (lseek never reaches the
// file), and the real descriptor stays open only to be closed.
//
// Called from the _read_r and _open_r wraps in nx_diag.cpp; linked with
// -Wl,--wrap=_lseek_r -Wl,--wrap=_close_r.

#include "nx_disc_cache.h"

#include <switch.h>

#include <sys/reent.h>
#include <sys/types.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <strings.h>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

extern "C"
{
    _off_t __real__lseek_r(struct _reent *r, int fd, _off_t offset, int whence);
    int __real__close_r(struct _reent *r, int fd);
    _ssize_t __real__read_r(struct _reent *r, int fd, void *buf, size_t n);
    int __real__open_r(struct _reent *r, const char *path, int flags, int mode);
}

namespace
{
    constexpr uint64_t kBlock = 256u * 1024u;
    constexpr size_t kBlocks = 32; // 8 MB

    struct Block
    {
        uint64_t index = 0;
        std::vector<uint8_t> bytes;
        uint64_t size = 0; // short at the end of the file
    };

    // One image: the file, its blocks, the fetch-ahead queue.
    struct Image
    {
        int fd = -1;    // its own descriptor, under `io`: an lseek and a read each block
        std::mutex io;
        uint64_t size = 0;
        std::mutex mutex;
        std::condition_variable fetched;
        std::list<std::shared_ptr<Block>> blocks; // most recent first
        std::vector<uint64_t> inFlight;
        std::deque<uint64_t> ahead;
        std::condition_variable wake;
        uint64_t hits = 0, misses = 0, prefetched = 0;
    };

    std::mutex s_mutex; // s_images and s_fds
    std::unordered_map<std::string, std::shared_ptr<Image>> s_images;
    struct Open
    {
        std::shared_ptr<Image> image;
        uint64_t position = 0;
    };
    std::unordered_map<int, Open> s_fds;

    // Reads block `index` off the card. Called without the image's lock.
    std::shared_ptr<Block> load(Image &image, uint64_t index)
    {
        auto block = std::make_shared<Block>();
        block->index = index;
        const uint64_t at = index * kBlock;
        const uint64_t want = at < image.size ? std::min(kBlock, image.size - at) : 0;
        block->bytes.resize(want);
        uint64_t got = 0;
        if (want)
        {
            std::lock_guard lock(image.io);
            if (__real__lseek_r(_REENT, image.fd, static_cast<_off_t>(at), SEEK_SET) == static_cast<_off_t>(at))
                while (got < want)
                {
                    const _ssize_t n = __real__read_r(_REENT, image.fd, block->bytes.data() + got, want - got);
                    if (n <= 0)
                        break;
                    got += static_cast<uint64_t>(n);
                }
        }
        block->size = got;
        return block;
    }

    // Under the image's lock: a held block, moved to the front.
    std::shared_ptr<Block> held(Image &image, uint64_t index)
    {
        for (auto it = image.blocks.begin(); it != image.blocks.end(); ++it)
            if ((*it)->index == index)
            {
                auto block = *it;
                image.blocks.erase(it);
                image.blocks.push_front(block);
                return block;
            }
        return nullptr;
    }

    void keep(Image &image, std::shared_ptr<Block> block)
    {
        image.blocks.push_front(std::move(block));
        while (image.blocks.size() > kBlocks)
            image.blocks.pop_back();
    }

    bool inFlight(Image &image, uint64_t index)
    {
        return std::find(image.inFlight.begin(), image.inFlight.end(), index) != image.inFlight.end();
    }

    void fetcher(std::shared_ptr<Image> image)
    {
        for (;;)
        {
            uint64_t index;
            {
                std::unique_lock lock(image->mutex);
                image->wake.wait(lock, [&] { return !image->ahead.empty(); });
                index = image->ahead.front();
                image->ahead.pop_front();
                bool have = false;
                for (const auto &b : image->blocks)
                    have = have || b->index == index;
                if (have || inFlight(*image, index))
                    continue;
                image->inFlight.push_back(index);
            }
            auto block = load(*image, index);
            {
                std::lock_guard lock(image->mutex);
                std::erase(image->inFlight, index);
                keep(*image, std::move(block));
                ++image->prefetched;
            }
            image->fetched.notify_all();
        }
    }

    // A block for a read, waiting on one being fetched, reading it if none.
    std::shared_ptr<Block> blockFor(Image &image, uint64_t index)
    {
        {
            std::unique_lock lock(image.mutex);
            if (auto block = held(image, index))
            {
                ++image.hits;
                return block;
            }
            if (inFlight(image, index))
            {
                image.fetched.wait(lock, [&] { return !inFlight(image, index); });
                if (auto block = held(image, index))
                {
                    ++image.hits;
                    return block;
                }
            }
            image.inFlight.push_back(index);
            ++image.misses;
        }
        auto block = load(image, index);
        {
            std::lock_guard lock(image.mutex);
            std::erase(image.inFlight, index);
            keep(image, block);
        }
        image.fetched.notify_all();
        return block;
    }

    // The smallest disc image there is is hundreds of MB; a save, a few KB.
    constexpr _off_t kSmallestImage = 32 << 20;

    bool isImage(const char *path)
    {
        const size_t n = std::strlen(path);
        // .iso and .bin are read a sector at a time; a .chd is read by hunks,
        // decompressed and kept by libchdr, and is left alone.
        return n > 4 && (strcasecmp(path + n - 4, ".iso") == 0 || strcasecmp(path + n - 4, ".bin") == 0);
    }

    std::shared_ptr<Image> openImage(const char *path)
    {
        std::string key = path;
        if (const auto found = s_images.find(key); found != s_images.end())
            return found->second;
        // A descriptor of its own, through the device it is on: the SD, or the
        // romfs of a complete edition (docs/guia/08-nsp.md).
        auto image = std::make_shared<Image>();
        image->fd = __real__open_r(_REENT, path, O_RDONLY, 0);
        const _off_t size = image->fd >= 0 ? __real__lseek_r(_REENT, image->fd, 0, SEEK_END) : -1;
        if (size < kSmallestImage)
        {
            if (image->fd >= 0)
                __real__close_r(_REENT, image->fd);
            if (size <= 0)
                std::fprintf(stderr, "[disc] read-ahead off for %s: could not open it\n", path);
            return nullptr;
        }
        image->size = static_cast<uint64_t>(size);
        s_images[key] = image;
        std::thread(fetcher, image).detach();
        std::fprintf(stderr, "[disc] read-ahead on for %s (%llu MB), %llu KB blocks\n", path,
                     static_cast<unsigned long long>(image->size >> 20), static_cast<unsigned long long>(kBlock / 1024));
        return image;
    }
}

namespace nx_disc_cache
{
    void opened(int fd, const char *path, int flags)
    {
        // Only an image opened to be read: a save or a settings file that
        // happens to end in .bin is written through its own descriptor, and
        // serving it from here lost every write (GH's save.bin, could not
        // write). openImage leaves out what is too small to be a disc.
        if (fd < 0 || !path || (flags & O_ACCMODE) != O_RDONLY || !isImage(path))
            return;
        std::lock_guard lock(s_mutex);
        if (auto image = openImage(path))
            s_fds[fd] = {image, 0};
    }

    bool read(int fd, void *buf, size_t n, long &got)
    {
        std::shared_ptr<Image> image;
        uint64_t position;
        {
            std::lock_guard lock(s_mutex);
            const auto found = s_fds.find(fd);
            if (found == s_fds.end())
                return false;
            image = found->second.image;
            position = found->second.position;
        }
        uint8_t *out = static_cast<uint8_t *>(buf);
        size_t done = 0;
        while (done < n && position + done < image->size)
        {
            const uint64_t at = position + done;
            const uint64_t index = at / kBlock;
            const auto block = blockFor(*image, index);
            const uint64_t within = at - index * kBlock;
            if (within >= block->size)
                break;
            const size_t take = static_cast<size_t>(std::min<uint64_t>(n - done, block->size - within));
            std::memcpy(out + done, block->bytes.data() + within, take);
            done += take;
            // The next block on its way before this one runs out.
            bool queued = false;
            {
                std::lock_guard lock(image->mutex);
                if ((index + 1) * kBlock < image->size &&
                    std::find(image->ahead.begin(), image->ahead.end(), index + 1) == image->ahead.end())
                {
                    image->ahead.push_back(index + 1);
                    queued = true;
                }
            }
            if (queued)
                image->wake.notify_one();
        }
        {
            std::lock_guard lock(s_mutex);
            if (const auto found = s_fds.find(fd); found != s_fds.end())
                found->second.position = position + done;
        }
        got = static_cast<long>(done);
        return true;
    }

    std::string stats()
    {
        std::lock_guard lock(s_mutex);
        std::string out;
        for (auto &[path, image] : s_images)
        {
            std::lock_guard imageLock(image->mutex);
            char line[128];
            std::snprintf(line, sizeof line, " disc blocks: %llu hits, %llu read on demand, %llu ahead |",
                          static_cast<unsigned long long>(image->hits), static_cast<unsigned long long>(image->misses),
                          static_cast<unsigned long long>(image->prefetched));
            out += line;
            image->hits = image->misses = image->prefetched = 0;
        }
        return out;
    }
}

extern "C" _off_t __wrap__lseek_r(struct _reent *r, int fd, _off_t offset, int whence)
{
    {
        std::lock_guard lock(s_mutex);
        const auto found = s_fds.find(fd);
        if (found != s_fds.end())
        {
            Open &open = found->second;
            int64_t to = offset;
            if (whence == SEEK_CUR)
                to += static_cast<int64_t>(open.position);
            else if (whence == SEEK_END)
                to += static_cast<int64_t>(open.image->size);
            if (to < 0)
            {
                r->_errno = EINVAL;
                return -1;
            }
            open.position = static_cast<uint64_t>(to);
            return static_cast<_off_t>(to);
        }
    }
    return __real__lseek_r(r, fd, offset, whence);
}

extern "C" int __wrap__close_r(struct _reent *r, int fd)
{
    {
        std::lock_guard lock(s_mutex);
        s_fds.erase(fd);
    }
    return __real__close_r(r, fd);
}
