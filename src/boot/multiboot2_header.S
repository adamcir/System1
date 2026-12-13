.section .multiboot2, "a"
.balign 8
.set MB2_MAGIC, 0xE85250D6
.set MB2_ARCH, 0
mb2_start:
.long MB2_MAGIC
.long MB2_ARCH
.long mb2_end - mb2_start
.long -(MB2_MAGIC + MB2_ARCH + (mb2_end - mb2_start))

/* Address tag: GRUB loads the flat SKRN image, not ELF segments. */
.short 2
.short 0
.long 24
.long mb2_start
.long __kernel_start
.long __skrn_file_end
.long __kernel_end

/* Both x86 targets enter through their 32-bit bootstrap. */
.short 3
.short 0
.long 12
.long __skrn_entry
.balign 8, 0

.short 0
.short 0
.long 8
mb2_end:
