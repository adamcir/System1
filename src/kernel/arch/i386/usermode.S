.section .text
.code32

.extern syscall_dispatch

.global syscall_entry
.type syscall_entry, @function
syscall_entry:
    cld
    push %ds
    push %es
    push %fs
    push %gs
    pusha
    movw $0x10,%ax
    movw %ax,%ds
    movw %ax,%es
    movw %ax,%fs
    movw %ax,%gs

    /*
     * int 0x80 enters through an interrupt gate, so IF is cleared by the CPU.
     * Re-enable IRQs after the register frame is safe. This is required for
     * blocking TTY read(): tty_readline() sleeps with HLT and must be woken by
     * the keyboard IRQ.
     */
    sti

    movl 28(%esp), %eax
    movl 16(%esp), %ebx
    movl 24(%esp), %ecx
    movl 20(%esp), %edx
    movl 4(%esp), %esi

    pushl %esi
    pushl %edx
    pushl %ecx
    pushl %ebx
    pushl %eax
    call syscall_dispatch
    addl $20, %esp

    cli
    movl %eax, 28(%esp)
.global usermode_fork_return
usermode_fork_return:
    popa
    pop %gs
    pop %fs
    pop %es
    pop %ds
    iret

.global usermode_i386_load_gdt
.type usermode_i386_load_gdt, @function
usermode_i386_load_gdt:
    movl 4(%esp), %eax
    lgdt (%eax)
    ljmp $0x08, $1f
1:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %fs
    movw %ax, %gs
    movw %ax, %ss
    ret

.global usermode_i386_load_tss
.type usermode_i386_load_tss, @function
usermode_i386_load_tss:
    movw 4(%esp), %ax
    ltr %ax
    ret

.global usermode_context_switch
.type usermode_context_switch,@function
usermode_context_switch:
    pushl %ebp
    pushl %ebx
    pushl %esi
    pushl %edi
    movl 20(%esp),%eax
    movl 24(%esp),%ecx
    movl 28(%esp),%edx
    fnsave (%edx)
    fwait
    movl 32(%esp),%edx
    movl %esp,(%eax)
    movl %ecx,%esp
    frstor (%edx)
    popl %edi
    popl %esi
    popl %ebx
    popl %ebp
    ret

.global usermode_i386_enter
.type usermode_i386_enter,@function
usermode_i386_enter:
    movl 4(%esp),%eax
    movl 8(%esp),%edx
    movw $0x23,%cx
    movw %cx,%ds
    movw %cx,%es
    movw %cx,%fs
    movw %cx,%gs
    pushl $0x23
    pushl %edx
    pushl $0x202
    pushl $0x1b
    pushl %eax
    xorl %eax,%eax
    xorl %ebx,%ebx
    xorl %ecx,%ecx
    xorl %edx,%edx
    xorl %esi,%esi
    xorl %edi,%edi
    xorl %ebp,%ebp
    iret
.section .note.GNU-stack,"",@progbits
