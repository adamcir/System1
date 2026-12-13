# System Kernel (SKRN v1)

All three SLB profiles distribute /boot/kernel.skr (KERNEL.SKR on FAT12).
The file starts with SKRN, followed by a contiguous, fixed-address load image.
The header is part of the loaded memory image. There are no ELF program or
section headers, relocations or symbol tables in the distributed kernel.

## Header (32 bytes, little endian)

| Offset | Width | Field |
| --- | --- | --- |
| 0 | 4 | ASCII SKRN |
| 4 | 2 | Version = 1 |
| 6 | 2 | Architecture: 1 = i386, 2 = x86_64 |
| 8 | 4 | Header size = 32 |
| 12 | 4 | File size including header |
| 16 | 4 | Total reserved memory size including BSS |
| 20 | 4 | Physical load address |
| 24 | 4 | Physical entry address |
| 28 | 4 | Flags: bit 0 = Multiboot2 adapter; all other bits zero |

The loader must validate the profile, file length, load and memory bounds,
and entry address. It copies the complete image and zeroes the remaining
memory region before transferring control (the floppy entry clears its BSS).
This is a fixed-address boot format, not a relocatable image or secure boot.

| Profile | Load address | Entry mode | Flags |
| --- | --- | --- | --- |
| i386 ISO | 0x100000 | 32-bit protected mode | 1 |
| x86_64 ISO | 0x100000 | 32-bit trampoline to long mode | 1 |
| i386 floppy | 0x10000 | 32-bit protected mode | 0 |

## GRUB compatibility

A Multiboot2 header immediately follows the SKRN header for ISO profiles.
Its address and entry tags tell GRUB where to load the raw file, which range
to zero, and where to enter; no ELF parser is needed. The native SLB ISO loader implements this same Multiboot2 handoff; GRUB remains format-compatible but is not used by default. The System Load&Boot i386 floppy stage2 reads
the FAT12 file, bounds its cluster count, validates SKRN, and jumps to the
declared entry. Its linked kernel must end at or below 0x60000.

## Build and verification

GNU compiler object files and temporary linker output may be ELF internally.
The build deletes the temporary link output and publishes only SKRN, SMOD
and SPRG as System/1 binaries. No ELF loader is required at runtime.
Use make clean before migration to remove old artifacts (back up the floppy
image first because make clean deletes it). Run make native-check and make all.
The native check validates all three SKRN headers, checks the Multiboot2
adapter with grub-file, validates SMOD and checks both SPRG architectures.
Actual booting with the SLB BIOS ISO and floppy backends must be tested in QEMU and on target hardware.

The portable bootloader roadmap is documented in [System Load&Boot](SLB.md). SKRN v1 and the existing handoff ABIs remain unchanged during this initial migration.
