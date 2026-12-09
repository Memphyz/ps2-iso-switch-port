#include "host/nx_gpu.h"

#include <algorithm>
#include <cstring>
#include <iostream>

namespace gh2::nx
{
    namespace
    {
        uint32_t alignUp(uint32_t value, uint32_t align) { return (value + align - 1u) & ~(align - 1u); }
    }

    void logDebug(void *, const char *context, DkResult result, const char *message)
    {
        std::cerr << "[gpu] deko3d " << (context ? context : "?") << ": result " << static_cast<int>(result) << " "
                  << (message ? message : "") << std::endl;
    }

    void Heap::init(DkDevice device, uint32_t flags, uint32_t chunk, const char *name)
    {
        m_device = device;
        m_flags = flags;
        m_chunk = chunk;
        m_name = name;
    }

    void Heap::destroy()
    {
        for (Chunk &chunk : m_chunks)
            dkMemBlockDestroy(chunk.block);
        m_chunks.clear();
        m_used = m_reserved = 0;
    }

    Allocation Heap::alloc(uint32_t size, uint32_t align)
    {
        size = std::max<uint32_t>(alignUp(size, 64u), 64u);
        align = std::max<uint32_t>(align, 64u);
        for (int pass = 0; pass < 2; ++pass)
        {
            for (Chunk &chunk : m_chunks)
                for (auto it = chunk.free.begin(); it != chunk.free.end(); ++it)
                {
                    const uint32_t start = alignUp(it->first, align);
                    const uint32_t end = it->first + it->second;
                    if (start < it->first || start + size > end || start + size < start)
                        continue;
                    const uint32_t before = start - it->first;
                    const uint32_t after = end - (start + size);
                    const uint32_t at = it->first;
                    chunk.free.erase(it);
                    if (before)
                        chunk.free.emplace(at, before);
                    if (after)
                        chunk.free.emplace(start + size, after);
                    m_used += size;
                    return Allocation{chunk.block, start, size};
                }
            if (pass == 1)
                break;
            // None fits: a new block, of the heap's size or the request's.
            const uint32_t bytes = alignUp(std::max(m_chunk, size + align), DK_MEMBLOCK_ALIGNMENT);
            DkMemBlockMaker maker;
            dkMemBlockMakerDefaults(&maker, m_device, bytes);
            maker.flags = m_flags;
            DkMemBlock block = dkMemBlockCreate(&maker);
            if (!block)
            {
                std::cerr << "[gpu] heap " << m_name << ": no block of " << bytes << " bytes (" << m_reserved
                          << " reserved, " << m_used << " used)" << std::endl;
                return {};
            }
            Chunk chunk;
            chunk.block = block;
            chunk.size = bytes;
            chunk.free.emplace(0u, bytes);
            m_chunks.push_back(std::move(chunk));
            m_reserved += bytes;
        }
        std::cerr << "[gpu] heap " << m_name << ": " << size << " bytes do not fit" << std::endl;
        return {};
    }

    void Heap::free(Allocation &allocation)
    {
        if (!allocation)
            return;
        for (Chunk &chunk : m_chunks)
        {
            if (chunk.block != allocation.block)
                continue;
            uint32_t at = allocation.offset;
            uint32_t size = allocation.size;
            auto next = chunk.free.lower_bound(at);
            if (next != chunk.free.end() && at + size == next->first)
            {
                size += next->second;
                next = chunk.free.erase(next);
            }
            if (next != chunk.free.begin())
            {
                auto prev = std::prev(next);
                if (prev->first + prev->second == at)
                {
                    at = prev->first;
                    size += prev->second;
                    chunk.free.erase(prev);
                }
            }
            chunk.free.emplace(at, size);
            m_used -= allocation.size;
            break;
        }
        allocation = {};
    }

    bool Gpu::create()
    {
        DkDeviceMaker deviceMaker;
        dkDeviceMakerDefaults(&deviceMaker);
        deviceMaker.cbDebug = logDebug;
        // Vulkan's conventions, which the game's matrices are made for:
        // depth 0 to 1, the first row at the top.
        deviceMaker.flags = DkDeviceFlags_DepthZeroToOne | DkDeviceFlags_OriginUpperLeft;
        device = dkDeviceCreate(&deviceMaker);
        if (!device)
            return false;
        DkQueueMaker queueMaker;
        dkQueueMakerDefaults(&queueMaker, device);
        queueMaker.flags = DkQueueFlags_Graphics;
        queue = dkQueueCreate(&queueMaker);
        if (!queue)
            return false;

        images.init(device, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image, 64u << 20, "images");
        data.init(device, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached, 32u << 20, "data");

        const uint32_t bytes = (kImageDescriptors + kSamplerCount) * 32u;
        descriptors = data.alloc(bytes, DK_IMAGE_DESCRIPTOR_ALIGNMENT);
        if (!descriptors)
            return false;
        std::memset(descriptors.cpu(), 0, bytes);
        imageIds.init(kImageDescriptors);

        auto *samplers = reinterpret_cast<DkSamplerDescriptor *>(imageDescriptor(kImageDescriptors));
        for (uint32_t id = 0; id < kSamplerCount; ++id)
        {
            DkSampler sampler;
            dkSamplerDefaults(&sampler);
            sampler.minFilter = DkFilter_Linear;
            sampler.magFilter = DkFilter_Linear;
            const bool smooth = id == kSamplerWrapSmooth || id == kSamplerClampSmooth;
            sampler.mipFilter = smooth ? DkMipFilter_Linear : DkMipFilter_Nearest;
            const bool wrap = id == kSamplerWrap || id == kSamplerWrapSmooth;
            const DkWrapMode mode = wrap ? DkWrapMode_Repeat : DkWrapMode_ClampToEdge;
            sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = mode;
            dkSamplerDescriptorInitialize(&samplers[id], &sampler);
        }
        return true;
    }

    void Gpu::destroy()
    {
        if (queue)
            dkQueueWaitIdle(queue);
        data.free(descriptors);
        images.destroy();
        data.destroy();
        if (queue)
            dkQueueDestroy(queue);
        if (device)
            dkDeviceDestroy(device);
        queue = nullptr;
        device = nullptr;
    }

    void Gpu::bindTables(DkCmdBuf cmd) const
    {
        dkCmdBufBindImageDescriptorSet(cmd, descriptors.gpu(), kImageDescriptors);
        dkCmdBufBindSamplerDescriptorSet(cmd, descriptors.gpu() + kImageDescriptors * 32u, kSamplerCount);
        dkCmdBufBarrier(cmd, DkBarrier_None, DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
    }

    bool Gpu::describe(const DkImageView &view, uint32_t &id)
    {
        if (!imageIds.take(id))
        {
            std::cerr << "[gpu] image descriptors exhausted" << std::endl;
            return false;
        }
        dkImageDescriptorInitialize(imageDescriptor(id), &view, false, false);
        return true;
    }

    bool createImage(Gpu &gpu, GpuImage &out, DkImageFormat format, uint32_t width, uint32_t height, uint32_t levels,
                     uint32_t flags, uint32_t layers, DkImageType type)
    {
        DkImageLayoutMaker maker;
        dkImageLayoutMakerDefaults(&maker, gpu.device);
        maker.type = type;
        maker.flags = flags;
        maker.format = format;
        maker.dimensions[0] = width;
        maker.dimensions[1] = height;
        maker.dimensions[2] = layers;
        maker.mipLevels = levels;
        DkImageLayout layout;
        dkImageLayoutInitialize(&layout, &maker);
        const uint64_t size = dkImageLayoutGetSize(&layout);
        const uint32_t align = dkImageLayoutGetAlignment(&layout);
        if (size >= (1ull << 31))
            return false;
        out.memory = gpu.images.alloc(static_cast<uint32_t>(size), align);
        if (!out.memory)
            return false;
        dkImageInitialize(&out.image, &layout, out.memory.block, out.memory.offset);
        out.width = width;
        out.height = height;
        out.levels = levels;
        out.format = format;
        return true;
    }

    void destroyImage(Gpu &gpu, GpuImage &image)
    {
        gpu.images.free(image.memory);
        image = GpuImage{};
    }
}
