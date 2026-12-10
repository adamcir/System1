.section .text
.code64
.global _start
.extern main
.extern _exit
_start:
    xorq %rbp, %rbp
    movq (%rsp), %rdi
    leaq 8(%rsp), %rsi
    leaq 8(%rsi,%rdi,8), %rdx
    andq $-16, %rsp
    call main
    movl %eax, %edi
    call _exit
1:  jmp 1b
.section .note.GNU-stack,"",@progbits
