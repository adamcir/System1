.section .text
.code32

.extern interrupts_dispatch
.extern usermode_timer_tick
.extern usermode_fault
.extern usermode_page_fault

.macro ISR_NOERR n
.global isr\n
isr\n:
    pushl $0
    pushl $\n
    jmp isr_common
.endm

.macro ISR_ERR n
.global isr\n
isr\n:
    pushl $\n
    jmp isr_common
.endm

isr_common:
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
    movl 48(%esp),%eax
    cmpl $32,%eax
    jae 1f
    testb $3,60(%esp)
    jz 1f
    cmpl $14,%eax
    jne 3f
    pushl 52(%esp)
    call usermode_page_fault
    addl $4,%esp
    testl %eax,%eax
    jnz 2f
    movl 48(%esp),%eax
3:
    pushl %eax
    call usermode_fault
1:
    pushl %eax
    call interrupts_dispatch
    addl $4,%esp
    cmpl $32,48(%esp)
    jne 2f
    testb $3,60(%esp)
    jz 2f
    call usermode_timer_tick
2:
    popa
    pop %gs
    pop %fs
    pop %es
    pop %ds
    addl $8, %esp
    iret

ISR_NOERR 0
ISR_NOERR 1
ISR_NOERR 2
ISR_NOERR 3
ISR_NOERR 4
ISR_NOERR 5
ISR_NOERR 6
ISR_NOERR 7
ISR_ERR   8
ISR_NOERR 9
ISR_ERR   10
ISR_ERR   11
ISR_ERR   12
ISR_ERR   13
ISR_ERR   14
ISR_NOERR 15
ISR_NOERR 16
ISR_ERR   17
ISR_NOERR 18
ISR_NOERR 19
ISR_NOERR 20
ISR_NOERR 21
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_NOERR 29
ISR_ERR   30
ISR_NOERR 31
ISR_NOERR 32
ISR_NOERR 33
ISR_NOERR 34
ISR_NOERR 35
ISR_NOERR 36
ISR_NOERR 37
ISR_NOERR 38
ISR_NOERR 39
ISR_NOERR 40
ISR_NOERR 41
ISR_NOERR 42
ISR_NOERR 43
ISR_NOERR 44
ISR_NOERR 45
ISR_NOERR 46
ISR_NOERR 47
