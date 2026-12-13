ENTRY(_start_x86_64)
__skrn_arch = 2;
__skrn_entry = _start_x86_64;
__skrn_flags = 1;

SECTIONS {
  . = 1M;
  __kernel_start = .;
  INCLUDE tools/linker/skrn-header.ld
  .multiboot2 ALIGN(8) : { KEEP(*(.multiboot2)) }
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
  ASSERT(__skrn_entry >= __kernel_start + 32 && __skrn_entry < __skrn_file_end,
         "SKRN entry outside file image")
}
