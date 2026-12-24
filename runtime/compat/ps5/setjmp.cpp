// SPDX-License-Identifier: GPL-3.0-or-later
// _setjmp and _longjmp for the PlayStation 5, whose modules give a title only setjmp and longjmp. As FreeBSD's: the signal mask is left alone.
// jmp_buf: return address, rbx, rsp, rbp, r12 to r15, the x87 control word and MXCSR.
#ifdef __PROSPERO__
__asm__(R"(
.text
.globl _setjmp
.hidden _setjmp
.type _setjmp, @function
.p2align 4
_setjmp:
    movq (%rsp), %rdx
    movq %rdx, 0(%rdi)
    movq %rbx, 8(%rdi)
    movq %rsp, 16(%rdi)
    movq %rbp, 24(%rdi)
    movq %r12, 32(%rdi)
    movq %r13, 40(%rdi)
    movq %r14, 48(%rdi)
    movq %r15, 56(%rdi)
    fnstcw 64(%rdi)
    stmxcsr 68(%rdi)
    xorl %eax, %eax
    ret
.size _setjmp, . - _setjmp

.globl _longjmp
.hidden _longjmp
.type _longjmp, @function
.p2align 4
_longjmp:
    movl %esi, %eax
    testl %eax, %eax
    jne 1f
    incl %eax
1:  movq 0(%rdi), %rdx
    movq 8(%rdi), %rbx
    movq 16(%rdi), %rsp
    movq 24(%rdi), %rbp
    movq 32(%rdi), %r12
    movq 40(%rdi), %r13
    movq 48(%rdi), %r14
    movq 56(%rdi), %r15
    fldcw 64(%rdi)
    ldmxcsr 68(%rdi)
    movq %rdx, (%rsp)
    ret
.size _longjmp, . - _longjmp
)");
#endif
