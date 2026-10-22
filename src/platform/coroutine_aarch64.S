// The game frame's coroutine on AArch64 (macOS, and Linux arm64): a hand-written context switch.
// Saves the callee-saved registers (x19-x30, d8-d15) and FPCR (the EE's rounding mode, ADR 0011,
// is kept per context) on the current stack, stores sp, then loads the other context.
// Host code: no game decision here.
#if defined(__aarch64__) || defined(__arm64__)
#if defined(__APPLE__)
#define SYM(x) _##x
#else
#define SYM(x) x
#endif
    .text
    .p2align 2
    .globl SYM(rac2_ctx_switch)
// void rac2_ctx_switch(void** save_sp, void* load_sp)
SYM(rac2_ctx_switch):
    sub  sp, sp, #176
    stp  x19, x20, [sp, #0]
    stp  x21, x22, [sp, #16]
    stp  x23, x24, [sp, #32]
    stp  x25, x26, [sp, #48]
    stp  x27, x28, [sp, #64]
    stp  x29, x30, [sp, #80]
    stp  d8,  d9,  [sp, #96]
    stp  d10, d11, [sp, #112]
    stp  d12, d13, [sp, #128]
    stp  d14, d15, [sp, #144]
    mrs  x9, fpcr
    str  x9, [sp, #160]
    mov  x9, sp
    str  x9, [x0]
    mov  sp, x1
    ldp  x19, x20, [sp, #0]
    ldp  x21, x22, [sp, #16]
    ldp  x23, x24, [sp, #32]
    ldp  x25, x26, [sp, #48]
    ldp  x27, x28, [sp, #64]
    ldp  x29, x30, [sp, #80]
    ldp  d8,  d9,  [sp, #96]
    ldp  d10, d11, [sp, #112]
    ldp  d12, d13, [sp, #128]
    ldp  d14, d15, [sp, #144]
    ldr  x9, [sp, #160]
    msr  fpcr, x9
    add  sp, sp, #176
    ret

    .p2align 2
    .globl SYM(rac2_ctx_trampoline)
// The first "return" of a new context lands here: x19 holds the C++ entry, which never returns.
SYM(rac2_ctx_trampoline):
    mov  x29, #0
    blr  x19
    brk  #0
#endif
#if defined(__linux__) && defined(__ELF__)
    .section .note.GNU-stack, "", @progbits
#endif
