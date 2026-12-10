ENTRY(_start_floppy_i386)

SECTIONS {
  . = 0x00010000;
  __kernel_start = .;

  .text : {
    KEEP(*(.text.entry))
    *(.text*)
  }

  .rodata : {
    *(.rodata*)
  }

  .data : {
    *(.data*)
  }

  .bss (NOLOAD) : {
    __bss_start = .;
    *(.bss*)
    *(COMMON)
    __bss_end = .;
  }
  /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
  . = ALIGN(4096);
  __kernel_end = .;

  ASSERT(__kernel_end <= 0x00060000,
         "floppy kernel overlaps reserved i386 userspace at 0x60000")
}
