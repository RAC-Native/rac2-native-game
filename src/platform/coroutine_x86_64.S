// The game frame's coroutine and the fibers on x86-64 (Linux, macOS; System V calling convention): a hand-written
// context switch, as coroutine_aarch64.S. Saves the callee-saved registers (rbx, rbp, r12-r15), MXCSR and the x87
// control word (the EE's rounding mode, ADR 0011, is kept per context) on the current stack, stores rsp, then loads
// the other context. Host code: no game decision here.
#if defined(__x86_64__) && !defined(_WIN32)
#if defined(__APPLE__)
#define SYM(x) _##x
#else
#define SYM(x) x
#endif
    .text
    .p2align 4
    .globl SYM(rac2_ctx_switch)
// void rac2_ctx_switch(void** save_sp, void* load_sp)
// The frame, from rsp: MXCSR (4 bytes), the x87 control word (2), padding, r15, r14, r13, r12, rbx, rbp, the return address.
SYM(rac2_ctx_switch):
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq  $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq  %rsp, (%rdi)
    movq  %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq  $8, %rsp
    popq  %r15
    popq  %r14
    popq  %r13
    popq  %r12
    popq  %rbx
    popq  %rbp
    ret

    .p2align 4
    .globl SYM(rac2_ctx_trampoline)
// The first "return" of a new context lands here: rbx holds the C++ entry, which never returns.
SYM(rac2_ctx_trampoline):
    xorl  %ebp, %ebp
    callq *%rbx
    ud2
#endif
#if defined(__linux__) && defined(__ELF__)
    .section .note.GNU-stack, "", @progbits
#endif
