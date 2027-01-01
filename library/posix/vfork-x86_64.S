/* vfork and its jump, for x86-64. What is saved, in this order: rbx, rbp, r12-r15, rsp, and
 * where to return, since the next call writes over its place. library/posix/vfork.c has the rest. */
.text
.hidden vfork_begin, vfork_jump
.globl vfork, vfork_jump
.type vfork, @function
vfork:
    movq (%rsp), %rdx
    leaq 8(%rsp), %rax
    subq $72, %rsp /* 8 more than needed, to align it for the call */
    movq %rbx, (%rsp)
    movq %rbp, 8(%rsp)
    movq %r12, 16(%rsp)
    movq %r13, 24(%rsp)
    movq %r14, 32(%rsp)
    movq %r15, 40(%rsp)
    movq %rax, 48(%rsp)
    movq %rdx, 56(%rsp)
    movq %rsp, %rdi
    call vfork_begin
    addq $72, %rsp
    ret
.size vfork, . - vfork

.type vfork_jump, @function
vfork_jump:
    movl %esi, %eax
    movq (%rdi), %rbx
    movq 8(%rdi), %rbp
    movq 16(%rdi), %r12
    movq 24(%rdi), %r13
    movq 32(%rdi), %r14
    movq 40(%rdi), %r15
    movq 56(%rdi), %rdx
    movq 48(%rdi), %rsp /* last: what is read may be below it, where a function of process_on_signal writes */
    jmp *%rdx
.size vfork_jump, . - vfork_jump

.section .note.GNU-stack,"",%progbits
