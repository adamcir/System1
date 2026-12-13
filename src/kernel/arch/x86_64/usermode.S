.section .text
.code64
.extern syscall_dispatch

/* Native SPRG v1 int 0x80: low-address arguments. */
.global syscall_entry
.type syscall_entry,@function
syscall_entry:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    sti
    movl 112(%rsp), %edi
    movl 104(%rsp), %esi
    movl 96(%rsp), %edx
    movl 88(%rsp), %ecx
    movl 80(%rsp), %r8d
    call syscall_dispatch
    cli
    cltq
    movq %rax, 112(%rsp)
.global usermode_fork_return
usermode_fork_return:
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    iretq

.global usermode_context_switch
.type usermode_context_switch,@function
/* old stack pointer, new stack pointer, old FXSAVE area, new area */
usermode_context_switch:
    pushq %rbx
    pushq %rbp
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    fxsave64 (%rdx)
    movq %rsp,(%rdi)
    movq %rsi,%rsp
    fxrstor64 (%rcx)
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbp
    popq %rbx
    ret

.global usermode_x64_enter
.type usermode_x64_enter,@function
usermode_x64_enter:
    movw $0x23,%ax
    movw %ax,%ds
    movw %ax,%es
    movw %ax,%fs
    movw %ax,%gs
    pushq $0x23
    pushq %rsi
    pushq $0x202
    pushq $0x1b
    pushq %rdi
    xorq %rax,%rax
    xorq %rbx,%rbx
    xorq %rcx,%rcx
    xorq %rdx,%rdx
    xorq %rsi,%rsi
    xorq %rdi,%rdi
    xorq %rbp,%rbp
    xorq %r8,%r8
    xorq %r9,%r9
    xorq %r10,%r10
    xorq %r11,%r11
    xorq %r12,%r12
    xorq %r13,%r13
    xorq %r14,%r14
    xorq %r15,%r15
    iretq
.section .note.GNU-stack,"",@progbits
