ENTRY(_start_floppy_i386)
__skrn_arch = 1;
__skrn_entry = _start_floppy_i386;
__skrn_flags = 0;

SECTIONS {
  . = 0x10000;
  __kernel_start = .;
  INCLUDE tools/linker/skrn-header.ld
  .text : { KEEP(*(.text.entry)) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) *(.got*) BYTE(0) }
  __skrn_file_end = .;
  .bss (NOLOAD) : {
    __bss_start = .;
    *(.bss*) *(COMMON)
    __bss_end = .;
  }
  /DISCARD/ : { *(.eh_frame*) *(.note*) *(.comment*) }
  . = ALIGN(4096);
  __kernel_end = .;
  ASSERT(__kernel_end <= 0x60000, "floppy kernel overlaps userspace")
  ASSERT(__skrn_entry >= __kernel_start + 32 && __skrn_entry < __skrn_file_end,
         "SKRN entry outside file image")
}
