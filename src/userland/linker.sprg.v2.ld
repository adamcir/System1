ENTRY(_start)
SECTIONS {
    .sprg_header 0 : {
        BYTE(0x53) BYTE(0x50) BYTE(0x52) BYTE(0x47)
        LONG(2)
        LONG(__sprg_arch)
        LONG(0)
        QUAD(_start)
        QUAD(__sprg_phdr)
        LONG(__program_end == __data_base ? 1 : 2)
        LONG(0)

        __sprg_phdr = ABSOLUTE(.);
        LONG(1)
        LONG(0x5)
        QUAD(LOADADDR(.text))
        QUAD(ADDR(.text))
        QUAD(SIZEOF(.text))
        QUAD(SIZEOF(.text))
        QUAD(0x1000)

        LONG(1)
        LONG(0x3)
        QUAD(LOADADDR(.data))
        QUAD(__data_base)
        QUAD(SIZEOF(.data))
        QUAD(__program_end - __data_base)
        QUAD(0x1000)
    }

    /* LMAs pack the file. VMAs place RX and RW contents on distinct pages. */
    .text 0x40000000 : AT(SIZEOF(.sprg_header)) {
        *(.text*) *(.rodata*)
    }
    . = ALIGN(0x1000);
    __data_base = .;
    .data : AT(LOADADDR(.text) + SIZEOF(.text)) {
        *(.data*)
    }
    .bss (NOLOAD) : {
        *(.bss*) *(COMMON)
    }
    __program_end = .;
    /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
}
