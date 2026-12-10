.section .text.entry,"ax"
.code32
.global _start_floppy_i386
.type _start_floppy_i386, @function
.extern kmain_floppy_i386
.extern __bss_start
.extern __bss_end

_start_floppy_i386:
    cli
    /* BIOS loads only file bytes. Clear the NOBITS area before using it. */
    cld
    mov %eax,%edx
    mov $__bss_start,%edi
    mov $__bss_end,%ecx
    sub %edi,%ecx
    xor %eax,%eax
    rep stosb
    mov %edx,%eax
    mov $stack_top_floppy, %esp

    /* stage2 contract: eax=magic, ebx=boot_info_ptr */
    push %ebx
    push %eax
    call kmain_floppy_i386

1:
    hlt
    jmp 1b

.section .bss
.align 16
stack_floppy:
    .skip 16384
stack_top_floppy:
