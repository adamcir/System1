# System Load&Boot (SLB)

System Load&Boot is a portable bootloader family. Its name is independent
of the operating system being loaded. It shares a format, boot policy and
a versioned handoff contract across targets; it is not one machine-code
binary that runs on every CPU.

## Status

- i386 FAT12 floppy backend: src/boot/slb/platform/x86/bios/floppy.
- i386 and x86_64 BIOS ISO backend: shared El Torito no-emulation loader,
  src/boot/slb/platform/x86/bios/iso.asm, selected SKRN architecture at assembly.
- Both use the same VGA frontend and bounded configuration parser.
- Native ISO packaging uses xorriso and NASM, not GRUB. Multiboot2 remains
  the kernel handoff for both ISO profiles. Runtime validation is required.
- UEFI, hard disk installation, other platforms and SLBI are future work.

## Proposed architecture

Keep platform-specific firmware entry, storage and CPU handoff separate
from portable format validation and loading policy. Keep file parsing
read-only in the bootloader, with kernel-owned filesystem writes. Small
targets can implement equivalent bounded logic in assembly instead of
compiling the full C core.

Architecture roadmap (core/config.inc, ui/vga16.inc and x86/bios are implemented):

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
information ABI. The native ISO backend emits the existing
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
2. Validate BIOS i386 and x86_64 CD boot (El Torito, ISO9660, native SKRN and Multiboot2 handoff).
3. BIOS disk/USB, FAT volumes, partition handling, boot selection.
4. x86_64 UEFI, FAT ESP, firmware memory map and ExitBootServices.
5. C64/6510 minimal loader and test kernel using KERNAL file services.
6. Native SLBI handoff and additional architectures (e.g. ARM, RISC-V).

Test each backend in an appropriate emulator and on real hardware before
declaring support. Validate malformed headers, arithmetic overflow,
truncated files, overlapping ranges and wrong CPU IDs. Do not advertise
secure boot or cryptographic verification until actually implemented.

## Configuration and graphical identity

Both backends read /boot/slb/slb.cfg, separate from kernel.cfg.
It accepts one entry, uppercase FAT 8.3 kernel filename in /boot and a
single-digit automatic boot delay in seconds (0-9, Enter boots early).
Lines beginning with # are comments, no leading/trailing whitespace.
If the file is absent, KERNEL.SKR and 3 seconds are defaults. Invalid
configuration stops with an error. The floppy implementation reads only the first directory sector at each level. The ISO implementation traverses directory sectors. Both limit config to 511 bytes.

    kernel=KERNEL.SKR
    timeout=3

The richer GRUB-like grammar below is proposed for subsequent ISO and floppy upgrades; it is not parsed yet:

    timeout=3
    default=system1
    entry system1 "System/1" {
        kernel /boot/kernel.skr
        rootfs /boot/rootfs.iso
        modules /boot/modules
    }

The VGA theme follows the AdavaLinux ncurses installer: white on green,
black on light gray dialogs, white on blue selection, and white on VGA
brown (the default VGA approximation of an orange title/footer).
The logo is white, the separator light green. The platform description
is omitted and the hardware cursor hidden until kernel handoff.
The small text-mode graphics frontend is not a framebuffer compositor.

## CPU versus platform

Keep SKRN selected by CPU ISA, ABI and memory layout, not machine name.
SMOD profiles select hardware: graphics, keyboard, storage, timer and
interrupts. A compatible future C64/MULTIPLAN/1 pair could share a kernel
if those constraints agree, but platform-specific interrupt and memory
initialization may need adaptation. The existing floppy embedded early
modules are a transitional limitation, not the desired final architecture.

## Installer (planned)

A native /sbin/slb-install.prg should validate target and source, detect
firmware and disk layout, preview changes, preserve partition tables/BPB
and existing files, back up boot sectors, install stage files, verify
readback, and provide recovery. The current devfs exposes mounted raw
boot media read-only, so a native sector-writing installer must wait
for a controlled writable block API and safe unmount/sync semantics.
Do not implement it by bypassing filesystem safety. Image creation on
the build host remains the supported installation path.

## BIOS ISO backend constraints

The 16 KiB El Torito no-emulation image uses BIOS EDD (2048-byte CD
sectors), reads the primary ISO9660 directory tree and loads the selected
SKRN, present early SMODs, and rootfs.iso. The loader validates physical
load bounds against BIOS E820 and the current 64 MiB kernel identity map;
it enables A20, copies through a low-memory bounce buffer, zeroes the
kernel BSS and builds the Multiboot2 module and memory-map tags. ISO9660
level-1 names are used; multi-extent and interleaved files are rejected.
The x86_64 kernel performs its own long-mode transition. This is a BIOS
CD backend, not yet a UEFI or USB/HDD boot path. GRUB configuration
sources and Multiboot2 header remain available as compatibility references.

Build: make run-32, make run-64, make run-img-32.


## Boot diagnostics and failure dialog

The BIOS floppy and ISO stage-two loaders show a scrolling 15-line boot
log, the current boot phase, and a live disk-request status line. The
status line uses hexadecimal **LBA**, BIOS drive number, attempt number
(1–3), and BIOS INT 13h **AH** error/status. It is updated before calling
firmware so that even a BIOS that never returns leaves its last request
visible. Failed reads are reset/retried up to three total attempts.
Malformed configuration, missing boot files, invalid SKRN, unsupported
media/memory and exhausted read retries display a red-titled fatal dialog
above the log. The floppy motor is switched off after a fatal stage-two
error. Stage one has a small text-only failure report (LBA and AH) because
the complete VGA frontend has not been loaded yet.

The log reports actual loading phases, not simulated progress. An early
firmware hang cannot display a new error dialog until control returns to
SLB. Kernel diagnostics continue on the configured boot console after
handoff, including memory setup, VFS mounting, IRQ setup, PID 0/1,
SPRG validation and process creation. A floppy controller error includes
the failing LBA and filesystem status. SPRG file read failure is reported
as I/O error rather than invalid argument; the kernel logs the underlying
SPRG reason and process launch phase for kernel-originated executions.

For hardware troubleshooting, photograph the complete screen, especially
the last boot phase and bottom disk-request row.

Run the corrupt-kernel popup regression after building a floppy image:

    python3 tools/tests/qemu_slb_diagnostics.py


## Floppy prefetch, indexing and motor control

After validating SKRN, the floppy loader checks BIOS E820 (with AH=88h
fallback when E820 is absent) for contiguous usable extended memory.
With at least 6 MiB above 1 MiB it verifies A20 and prefetches the FAT
volume at 0x00100000 in track-bounded BIOS reads. A failing multi-sector
request is retried and then reduced to one sector. Partial images never
become active caches. The kernel reserves the complete maximum cache
range, uses decoded FAT cluster indexing and a bounded positive directory
lookup cache, and updates cache sectors only after successful physical
writes. If the cached sector differs from the physical sector, writes to
the cached volume are blocked for the rest of the boot. This detects
external changes; do not exchange the mounted boot floppy. Swap is not
prefetched. On smaller systems or failed prefetch, the FAT/root metadata
cache and streaming path remain available.

The default floppy entry uses timeout=0 to avoid depending on a BIOS
timer/menu countdown. The runtime floppy controller has bounded retries,
PIT-counter-based spin-up and seek delays (even before IRQ setup),
DMA-address checks, cylinder tracking, and a 2-second motor idle timeout.
On failure it resets state and stops the motor immediately. FAT volume
writes are synchronous; there is no deferred dirty cache to flush.
