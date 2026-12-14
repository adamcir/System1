OUTPUT_FORMAT(elf64-x86-64)
ENTRY(_start)
SECTIONS {
    . = 0x00060000;
    __sprg_base = .;
    .sprg_header : {
        BYTE(0x53) BYTE(0x50) BYTE(0x52) BYTE(0x47)
        LONG(1)
        LONG(2)
        LONG(_start)
        LONG(__sprg_phdr - __sprg_base)
        LONG(1)
        LONG(0)
        __sprg_phdr = .;
        LONG(1)
        LONG(__program_start - __sprg_base)
        LONG(__program_start)
        LONG(__program_filesz)
        LONG(__program_memsz)
        LONG(0x7)
        LONG(0x1000)
        LONG(0)
    }
    __program_start = .;
    .text : { *(.text*) *(.rodata*) }
    .data : { *(.data*) }
    __program_file_end = .;
    .bss : { __bss_start = .; *(.bss*) *(COMMON) }
    __program_end = .;
    /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
    __program_filesz = __program_file_end - __program_start;
    __program_memsz = __program_end - __program_start;
}
