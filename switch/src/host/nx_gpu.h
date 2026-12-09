#pragma once

// The Switch's GPU through deko3d: the device and queue, memory heaps
// sub-allocated from large blocks, and the image and sampler descriptor
// tables every texture handle indexes. The frontend makes one (nx_frontend.cpp)
// and the scene renderer draws through it (nx_scene_renderer.cpp).

#include <deko3d.h>

#include <cstdint>
#include <map>
#include <vector>

namespace gh2::nx
{
    // A piece of a heap's block. Empty (block null) when the heap ran out.
    struct Allocation
    {
        DkMemBlock block = nullptr;
        uint32_t offset = 0;
        uint32_t size = 0;

        explicit operator bool() const { return block != nullptr; }
        void *cpu() const { return static_cast<uint8_t *>(dkMemBlockGetCpuAddr(block)) + offset; }
        DkGpuAddr gpu() const { return dkMemBlockGetGpuAddr(block) + offset; }
    };

    // First fit over a list of blocks, each with its free ranges kept by
    // offset and joined when freed. A request larger than a block gets a
    // block of its own.
    class Heap
    {
    public:
        void init(DkDevice device, uint32_t flags, uint32_t chunk, const char *name);
        void destroy();
        Allocation alloc(uint32_t size, uint32_t align);
        void free(Allocation &allocation);
        uint64_t used() const { return m_used; }
        uint64_t reserved() const { return m_reserved; }

    private:
        struct Chunk
        {
            DkMemBlock block = nullptr;
            uint32_t size = 0;
            std::map<uint32_t, uint32_t> free; // offset to size
        };
        DkDevice m_device = nullptr;
        uint32_t m_flags = 0;
        uint32_t m_chunk = 0;
        const char *m_name = "";
        std::vector<Chunk> m_chunks;
        uint64_t m_used = 0;
        uint64_t m_reserved = 0;
    };

    // Ids into a descriptor table, handed out and taken back.
    class IdPool
    {
    public:
        void init(uint32_t count)
        {
            m_free.clear();
            for (uint32_t id = count; id-- > 0;)
                m_free.push_back(id);
        }
        bool take(uint32_t &id)
        {
            if (m_free.empty())
                return false;
            id = m_free.back();
            m_free.pop_back();
            return true;
        }
        void give(uint32_t id) { m_free.push_back(id); }
        size_t left() const { return m_free.size(); }

    private:
        std::vector<uint32_t> m_free;
    };

    // The samplers, in the sampler table's order.
    enum SamplerId : uint32_t
    {
        kSamplerClamp,       // bilinear, nearest mip, clamped (PsTex's TEX1)
        kSamplerWrap,        // the same, repeating
        kSamplerWrapSmooth,  // between two mips, repeating
        kSamplerClampSmooth, // between two mips, clamped
        kSamplerCount,
    };

    struct Gpu
    {
        DkDevice device = nullptr;
        DkQueue queue = nullptr;
        // Images (textures, targets): GPU cached, no CPU access.
        Heap images;
        // Buffers the CPU writes and the GPU reads: meshes, frame data,
        // staging. Write-combined on the CPU, cached on the GPU.
        Heap data;
        // The descriptor tables, which the CPU writes.
        static constexpr uint32_t kImageDescriptors = 8192;
        Allocation descriptors; // images, then samplers
        IdPool imageIds;

        bool create();
        void destroy();

        DkImageDescriptor *imageDescriptor(uint32_t id) const
        {
            return static_cast<DkImageDescriptor *>(descriptors.cpu()) + id;
        }
        // Binds the tables; a command list's first call, after which the
        // descriptor cache is invalidated so that what the CPU wrote since the
        // last list is read.
        void bindTables(DkCmdBuf cmd) const;
        // An image view into a new descriptor, its id.
        bool describe(const DkImageView &view, uint32_t &id);
    };

    // An image placed in a heap. `flags` are DkImageFlags.
    struct GpuImage
    {
        DkImage image{};
        Allocation memory;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t levels = 1;
        DkImageFormat format = DkImageFormat_None;
        explicit operator bool() const { return static_cast<bool>(memory); }
    };
    bool createImage(Gpu &gpu, GpuImage &out, DkImageFormat format, uint32_t width, uint32_t height, uint32_t levels,
                     uint32_t flags, uint32_t layers = 1, DkImageType type = DkImageType_2D);
    void destroyImage(Gpu &gpu, GpuImage &image);

    // deko3d's own error callback, to the log.
    void logDebug(void *, const char *context, DkResult result, const char *message);
}
