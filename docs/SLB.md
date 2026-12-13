# System Load&Boot (SLB)

System Load&Boot is a portable bootloader family. Its name is independent
of the operating system being loaded. It shares a format, boot policy and
a versioned handoff contract across targets; it is not one machine-code
binary that runs on every CPU.

## Status

- Initial backend: existing i386 BIOS FAT12 floppy stage1/stage2 under
  src/boot/simple32, now branded System Load&Boot. Existing SKRN validation
  and floppy handoff are unchanged.
- i386 and x86_64 ISO still use GRUB and Multiboot2.
- All other backends, generic boot core, native handoff and configuration
  described below are design proposals, not implemented functionality.

## Proposed architecture

Keep platform-specific firmware entry, storage and CPU handoff separate
from portable format validation and loading policy. Keep file parsing
read-only in the bootloader, with kernel-owned filesystem writes. Small
targets can implement equivalent bounded logic in assembly instead of
compiling the full C core.

Proposed layout (not a rename in this initial change):

    src/boot/slb/
      core/                 load policy, bounds, format validation
      formats/              SKRN parser, optional foreign boot adapters
      protocol/             boot information encoder
      fs/                   FAT12/16/32, ISO9660 readers
      ui/                   optional boot selection, diagnostics
      platform/
        c64/                6510, KERNAL, IEC/D64 or cartridge
        x86/bios/           floppy, HDD, CD-ROM
        x86/uefi/           IA32 and x64 EFI entry and memory map
        arm/                board-specific firmware adapters
        riscv/              platform-specific firmware adapters

Use different binaries for each CPU, firmware and medium. The loader
must not depend on SMU, SInit, the kernel syscall ABI, or a full libc.

## SKRN compatibility

SKRN v1 already has a 32-byte little-endian header with architecture,
file size, memory size, physical load and entry addresses. IDs 1 (i386)
and 2 (x86_64) are assigned. Do not silently change these IDs. New CPU IDs
and any extended address fields require a versioned format specification.
For C64, check 16-bit address bounds and exclude the loader, zero page,
stack, I/O and any necessary firmware areas. A C64 System/1 kernel does
not exist yet; use a minimal test payload first.

UEFI requires its own firmware-loadable PE/COFF executable; C64 KERNAL
LOAD uses its own PRG transport header. Neither changes the native SKRN
payload format. On C64, do not confuse Commodore PRG with System SPRG.

## Boot protocol migration

Initially, the BIOS floppy backend keeps the existing floppy boot
information ABI. The first replacement for GRUB should emit the existing
Multiboot2 handoff, including the rootfs image and SMOD module descriptors,
so that current SKRN images need no immediate kernel rewrite.

Later define a native System Load&Boot Information (SLBI) protocol:
version, total size, architecture, firmware kind, boot device, usable and
reserved memory ranges, loaded modules, rootfs location, optional command
line, display and firmware-specific records. Specify integer widths,
alignment, address semantics, lifetimes and register-level entry
conventions for each CPU. Use compact records or a minimal subset on
8-bit machines. Do not use raw native C pointers in on-disk records.
Keep Multiboot2 as a compatibility adapter until native boot is verified.

## Suggested development order

1. Preserve and test the existing floppy backend.
2. BIOS i386 and x86_64 CD boot (El Torito, ISO9660, native SKRN and
   Multiboot2 handoff). Keep GRUB images as a recovery/reference path.
3. BIOS disk/USB, FAT volumes, partition handling, boot selection.
4. x86_64 UEFI, FAT ESP, firmware memory map and ExitBootServices.
5. C64/6510 minimal loader and test kernel using KERNAL file services.
6. Native SLBI handoff and additional architectures (e.g. ARM, RISC-V).

Test each backend in an appropriate emulator and on real hardware before
declaring support. Validate malformed headers, arithmetic overflow,
truncated files, overlapping ranges and wrong CPU IDs. Do not advertise
secure boot or cryptographic verification until actually implemented.
