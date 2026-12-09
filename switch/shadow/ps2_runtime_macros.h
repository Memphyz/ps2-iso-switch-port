#pragma once

// Shadows upstream's ps2_runtime_macros.h (this folder comes first on the
// include path of the runtime and the game) and writes the GPRs another way.
//
// Upstream writes a register's low 64 bits with _mm_move_sd on the value
// _mm_cvtsi64_si128 made. sse2neon builds _mm_move_sd out of 32-bit float
// halves (vcombine_f32), and GCC 16.1 for AArch64, folding the halves, drops
// the sign extension of SET_GPR_S32: after `addiu $s1, $s1, -1` from 0, $s1
// reads 0x00000000ffffffff, not -1. 64-bit compares (bne, beq, slt) then go
// wrong; GH2's first static constructor counts past -1 for ever, writing over
// RAM (docs/guia/06-runtime.md). Here the 64-bit lane is set as one, with NEON.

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
