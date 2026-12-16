/* Put before every file of lifted code (cmake/extra.cmake). */
#ifndef NX_LIFTED_H
#define NX_LIFTED_H

#include "hot_functions.h"

/* The x86 registers are thread-local, so almost every lifted function asks for
 * the thread pointer, and the compiler only knows how to call libnx for it:
 * 5% of the game's thread. The assembler puts libnx's two instructions there
 * instead (__aarch64_read_tp; x0 is all it changes, as the call's contract
 * says). Every other bl is the instruction it was. */
__asm__(
    ".macro bl target:req\n"
    ".ifc \\target,__aarch64_read_tp\n"
    "mrs x0, tpidrro_el0\n"
    "ldr x0, [x0, #0x1f8]\n"
    ".else\n"
    ".reloc ., R_AARCH64_CALL26, \\target\n"
    ".inst 0x94000000\n"
    ".endif\n"
    ".endm\n");

#endif
