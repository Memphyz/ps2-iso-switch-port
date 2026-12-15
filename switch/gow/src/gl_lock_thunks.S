// One OpenGL call at a time across threads (switch/gow/src/gl_lock.cpp says
// why). Each thunk below stands for one GL function: it puts the address of
// its slot in gow_gl_real[] in x16 and goes to gow_gl_common, which takes the
// lock, calls the real function with the caller's arguments untouched and
// gives the lock back.
//
// Arguments (AAPCS64): x0-x7 and d0-d7 are saved and restored around the
// lock call; arguments past those are on the caller's stack, so 64 bytes
// from there (8 slots, enough for glCopyImageSubData's 15 arguments) are
// copied to the bottom of this frame, where the real function looks for
// them. The return value is x0 or d0; both are kept across the unlock.

    .set GOW_GL_THUNKS, 1024
    .set FRAME, 224

    .text
    .p2align 4
    .global gow_gl_common
    .type gow_gl_common, %function
gow_gl_common:
    sub     sp, sp, #FRAME
    stp     x29, x30, [sp, #208]
    add     x29, sp, #208
    stp     x0, x1, [sp, #64]
    stp     x2, x3, [sp, #80]
    stp     x4, x5, [sp, #96]
    stp     x6, x7, [sp, #112]
    stp     d0, d1, [sp, #128]
    stp     d2, d3, [sp, #144]
    stp     d4, d5, [sp, #160]
    stp     d6, d7, [sp, #176]
    ldr     x16, [x16]
    stp     x16, x8, [sp, #192]
    // The caller's stack arguments, now at sp + FRAME, to the bottom.
    ldp     x9, x10, [sp, #FRAME]
    stp     x9, x10, [sp, #0]
    ldp     x9, x10, [sp, #FRAME + 16]
    stp     x9, x10, [sp, #16]
    ldp     x9, x10, [sp, #FRAME + 32]
    stp     x9, x10, [sp, #32]
    ldp     x9, x10, [sp, #FRAME + 48]
    stp     x9, x10, [sp, #48]
    bl      gow_gl_lock
    ldp     x0, x1, [sp, #64]
    ldp     x2, x3, [sp, #80]
    ldp     x4, x5, [sp, #96]
    ldp     x6, x7, [sp, #112]
    ldp     d0, d1, [sp, #128]
    ldp     d2, d3, [sp, #144]
    ldp     d4, d5, [sp, #160]
    ldp     d6, d7, [sp, #176]
    ldp     x16, x8, [sp, #192]
    blr     x16
    str     x0, [sp, #64]
    str     d0, [sp, #128]
    bl      gow_gl_unlock
    ldr     x0, [sp, #64]
    ldr     d0, [sp, #128]
    ldp     x29, x30, [sp, #208]
    add     sp, sp, #FRAME
    ret
    .size gow_gl_common, . - gow_gl_common

    .p2align 3
    .global gow_gl_thunks
gow_gl_thunks:
    .set i, 0
    .rept GOW_GL_THUNKS
    adrp    x16, gow_gl_real + i * 8
    add     x16, x16, :lo12:gow_gl_real + i * 8
    b       gow_gl_common
    nop
    .set i, i + 1
    .endr

    .bss
    .p2align 3
    .global gow_gl_real
gow_gl_real:
    .zero GOW_GL_THUNKS * 8
