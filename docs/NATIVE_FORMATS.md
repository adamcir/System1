# System Native Binaries and Module Migration

The following phase notes describe historical development. Current module behavior is documented in [SMOD](SMOD.md).

## Native formats

- **SKRN**: System Kernel, `kernel.skr` (implemented native flat image; see [SKRN](SKRN.md)).
- **SMOD**: loadable kernel module, `.mod` (implemented self-contained executable format; general relocation support remains planned).
- **SPRG**: userspace program, `.prg`. The loader accepts v1 and v2 headers.

System/1 does not load ELF executables. GCC/binutils may use ELF objects and temporary link output on the build host; distributed kernels, modules and programs use only native formats.

## SPRG v2 executable layout

The 40-byte little-endian header contains the four-byte `SPRG` magic, the
32-bit version (2), architecture (1 for i386 or 2 for x86-64) and flags (zero),
the 64-bit entry address and segment table offset, then the 32-bit segment
count and reserved field (zero).

A 48-byte segment record contains a 32-bit type (1 for loadable) and
32-bit permissions (read = 1, write = 2, execute = 4), followed by five
64-bit fields in this order: file offset, virtual address, file size,
memory size and virtual alignment. Virtual addresses align to at least
4 KiB. File data can be packed immediately after the headers. The linker
emits separate executable and writable segments and the loader zeroes
bytes between a segment's file size and memory size.

The v2 format has no 64 KiB file-size limit. Current filesystem backends
expose 32-bit file sizes and offsets, and process address limits are
independent of the format fields. Use `make -C src/userland SPRG_VERSION=2`
to build v2 user programs. See [SPRG v2 and swap follow-up](SPRG_V2_TODO.md)
for the current runtime behavior and remaining work.

## Historical module boundary, phase 1

`src/kernel/core/tty/display.h` defines architecture-neutral
`system_display_ops_t`. TTY uses this interface and does not include
`vga.h`. The VGA adapter registers its operations in
`display_platform_init()` **before** `tty_init()` on current x86 targets.
The registered functions are called through a driver table.

**Important:** This is currently a built-in **bootstrap driver**.
It is still linked into the kernel: no on-disk `.mod` file is loaded yet.
It stays built-in until an early-boot module loader can read boot media safely.
Do not delete VGA sources or disable the VGA build module yet.

`tty.h` and TTY line editing stay in the kernel. Only the hardware-specific
display implementation is a driver. The future loader may register a
replacement display driver with the same ABI.

## Historical driver separation, phase 2

Hardware-specific PC VGA and PS/2 code is now located in
`src/kernel/drivers/pc/`, not `src/kernel/core/`.
The core TTY and POSIX descriptor layer use the generic `input.h` event
interface instead of `keyboard.h`. PC input and display drivers register
their operations before the TTY and IRQ paths start. The three x86 boot
targets include the PC drivers explicitly in the Makefile.

These drivers are still **statically linked for bootstrap**. This step
separates source and APIs; genuine runtime-loaded SMOD requires its own
format reader, symbol/relocation linker and boot media support.

## SMOD on-disk format design constraints

Implement this as an independent binary format (not renamed ELF):

- Four-byte ASCII magic `SMOD`, format revision and target CPU identifier.
- Explicit fixed-width little-endian fields; do not memcpy host C structs.
- Bounded sections for code/data/BSS, imports, exports, dependencies,
  relocations and entrypoints; validate bounds and integer overflow.
- Versioned **System Module ABI** independent of file format revision.
- Architecture-specific relocation definitions with a common container.
- Kernel-checked symbol allowlist; reject unknown symbols, wrong ABI and CPU.
- Reserve early-boot minimum drivers before mounting the real filesystem.
- Treat on-disk modules as trusted kernel code only after integrity checks;
  a malformed or untrusted module must never be executed.

The loader should first load a simple self-contained test module (no hardware),
then move a non-essential driver, and only then make VGA disk-loadable.

## Cross-machine portability

For machines with the same CPU ISA, the identical SKRN *may* be reused
if boot, memory-map and ABI conditions are compatible. A MOS 6510 C64
cannot execute i386 kernel machine code. It can share System/1 kernel
source/interfaces but needs a separately compiled image and a compact loader.

For FAT12 targets, `.mod` and `.bin` fit 8.3 names.


## Essential platform CPU/power abstraction

A separate `system_platform_ops_t` registry holds the basic idle,
halt/panic, reset, and poweroff operations. The native PC implementation
is in `src/kernel/drivers/pc/platform_pc.c`, and each current x86
kernel entry registers it before calling into the TTY.

Generic services (`klog`, TTY, POSIX, signals) do not execute PC-specific
`hlt`, `cli`, `inb` or `outb` instructions directly anymore. This
is an essential **built-in boot platform ABI**; it cannot be replaced by a
late SMOD module for early panic and reset operations. Hardware/device
drivers continue to use `.mod` once the disk is mounted.


## CPU architecture: x86 memory management

The machine-specific paging implementation (`CR0`, `CR2`,
`CR3`, `invlpg`, and the x86 page-table layouts) is now in
`src/kernel/arch/x86/paging_x86.c`, shared by i386, i386-floppy
and x86_64 target builds. Generic paging callers stay behind the
`paging.h` and `paging_core.h` interfaces in `src/kernel/core/paging/`.

A non-x86 System/1 port can supply a separate paging/MPU implementation
without inheriting x86 privileged instructions. Paging and the basic CPU
bootstrap **cannot be late-loaded from .mod**, since both are required
before module files can be read into usable kernel memory.
