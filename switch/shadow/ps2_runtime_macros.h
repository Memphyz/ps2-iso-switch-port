#pragma once

// Shadows upstream's ps2_runtime_macros.h (this folder comes first on the
// include path of the runtime and the game) and changes two things in it.
//
// 1. The GPR writes. Upstream writes a register's low 64 bits with
//    _mm_move_sd on the value _mm_cvtsi64_si128 made. sse2neon builds
//    _mm_move_sd out of 32-bit float halves (vcombine_f32), and GCC 16.1 for
//    AArch64, folding the halves, drops the sign extension of SET_GPR_S32:
//    after `addiu $s1, $s1, -1` from 0, $s1 reads 0x00000000ffffffff, not -1.
//    64-bit compares (bne, beq, slt) then go wrong; GH2's first static
//    constructor counts past -1 for ever, writing over RAM
//    (docs/guia/06-runtime.md). Here the 64-bit lane is set as one, with NEON.
//
// 2. The guest's loads and stores. Upstream asks Ps2IsSpecialAddress of
//    every address first: KSEG2/3, then BIOS, scratchpad, IO, GS and VU
//    ranges, about 20 instructions and six branches before the RAM access
//    itself, and then masks and bounds-checks the offset. Every special
//    range starts at 0x10000000 or above, past the EE's RAM (PS2_RAM_SIZE,
//    128 MB here), so an address below PS2_RAM_SIZE - size is plain RAM, as
//    it is for nearly every access the game makes: one compare, then the
//    load or store. Anything else takes upstream's path unchanged.
//    (docs/guia/09-desempenho.md, "Acesso à memória do guest")

#include_next "ps2_runtime_macros.h"

#if defined(USE_SSE2NEON)

static inline void Ps2NxSetGprLow64(R5900Context *ctx, int reg, int64_t value)
{
    if (reg != 0)
        ctx->r[reg] = vreinterpretq_m128i_s64(vsetq_lane_s64(value, vreinterpretq_s64_m128i(ctx->r[reg]), 0));
}

#undef SET_GPR_U32
#undef SET_GPR_ZE32
#undef SET_GPR_S32
#undef SET_GPR_U64

#define SET_GPR_U32(ctx_ptr, reg_idx, val) Ps2NxSetGprLow64((ctx_ptr), (reg_idx), (int64_t)(int32_t)(val))
#define SET_GPR_ZE32(ctx_ptr, reg_idx, val) Ps2NxSetGprLow64((ctx_ptr), (reg_idx), (int64_t)(uint32_t)(val))
#define SET_GPR_S32(ctx_ptr, reg_idx, val) Ps2NxSetGprLow64((ctx_ptr), (reg_idx), (int64_t)(int32_t)(val))
#define SET_GPR_U64(ctx_ptr, reg_idx, val) Ps2NxSetGprLow64((ctx_ptr), (reg_idx), (int64_t)(val))

#endif

static_assert(PS2_RAM_SIZE <= PS2_IO_BASE && PS2_IO_BASE <= PS2_VU0_DATA_BASE && PS2_IO_BASE <= PS2_BIOS_BASE &&
                  PS2_IO_BASE <= PS2_SCRATCHPAD_BASE && PS2_IO_BASE <= PS2_GS_PRIV_REG_BASE,
              "the fast path takes everything below PS2_RAM_SIZE for plain RAM");

// True when `bytes` at `addr` are all inside the EE's RAM, unmirrored.
#define PS2NX_PLAIN_RAM(addr, bytes) __builtin_expect((addr) <= PS2_RAM_SIZE - (bytes), 1)

#undef READ8
#undef READ16
#undef READ32
#undef READ64
#undef READ128
#undef WRITE8
#undef WRITE16
#undef WRITE32
#undef WRITE64
#undef WRITE128

#define PS2NX_READ(type, bytes, load, fast, addr) ([&]() -> type {      \
    const uint32_t _addr = (uint32_t)(addr);                             \
    if (PS2NX_PLAIN_RAM(_addr, bytes))                                   \
    {                                                                    \
        type _value;                                                     \
        std::memcpy(&_value, rdram + _addr, sizeof(_value));             \
        return _value;                                                   \
    }                                                                    \
    return PS2Runtime::isSpecialAddress(_addr)                           \
        ? runtime->load(rdram, ctx, _addr)                               \
        : fast(_addr); }())

#define READ8(addr) PS2NX_READ(uint8_t, 1u, Load8, FAST_READ8, addr)
#define READ16(addr) PS2NX_READ(uint16_t, 2u, Load16, FAST_READ16, addr)
#define READ32(addr) PS2NX_READ(uint32_t, 4u, Load32, FAST_READ32, addr)
#define READ64(addr) PS2NX_READ(uint64_t, 8u, Load64, FAST_READ64, addr)
#define READ128(addr) PS2NX_READ(__m128i, 16u, Load128, FAST_READ128, addr)

#define PS2NX_WRITE(type, bytes, store, fast, addr, val)                 \
    do                                                                   \
    {                                                                    \
        const uint32_t _addr = (uint32_t)(addr);                         \
        const type _value = (type)(val);                                 \
        if (PS2NX_PLAIN_RAM(_addr, bytes))                               \
            std::memcpy(rdram + _addr, &_value, sizeof(_value));         \
        else if (PS2Runtime::isSpecialAddress(_addr))                    \
            runtime->store(rdram, ctx, _addr, _value);                   \
        else                                                             \
            fast(_addr, _value);                                         \
    } while (0)

#define WRITE8(addr, val) PS2NX_WRITE(uint8_t, 1u, Store8, FAST_WRITE8, addr, val)
#define WRITE16(addr, val) PS2NX_WRITE(uint16_t, 2u, Store16, FAST_WRITE16, addr, val)
#define WRITE32(addr, val) PS2NX_WRITE(uint32_t, 4u, Store32, FAST_WRITE32, addr, val)
#define WRITE64(addr, val) PS2NX_WRITE(uint64_t, 8u, Store64, FAST_WRITE64, addr, val)
#define WRITE128(addr, val) PS2NX_WRITE(__m128i, 16u, Store128, FAST_WRITE128, addr, val)
