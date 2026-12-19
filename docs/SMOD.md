# System/1 Native Modules — SMOD v1

SMOD is the System/1 native module container, **not ELF**. Source and object
files may be compiled with GCC/binutils, but the installed `.mod` binary
contains a System-defined header and executable bytes.

## Binary header (32 bytes, little endian)

| Offset | Field | Bytes |
|---|---|---|
| 0 | Magic = `SMOD` | 4 |
| 4 | Format version = 1 | 2 |
| 6 | System Module API version = 4 or 5 | 2 |
| 8 | CPU architecture: 1=i386, 2=x86_64 | 2 |
| 10 | Flags = 1 (executable) | 2 |
| 12 | Header/image offset = 32 | 4 |
| 16 | Image size, max 16384 | 4 |
| 20 | Memory size (including BSS), max 16384 | 4 |
| 24 | Entry offset, strictly within image | 4 |
| 28 | Reserved = 0 | 4 |

The current entrypoint uses `int entry(const smod_api_v3_t*)` and
provides kernel-managed registration of UART, RTC, display, input, IRQ
controller/timer, floppy controller and named block drivers. API revision 5
adds block registration at the end of the revision 4 interface. Older modules
receive the revision 4 callbacks. The on-disk format remains revision 1. The loader performs
strict header, file length and architecture checks, copies the program into
kernel-managed memory, clears BSS, calls the entry and retains successful
images. It loads files from `/boot/modules/*.mod` after the real filesystem
is mounted. Invalid/unsupported modules are skipped without preventing boot.

This **initial executable subset** is deliberately limited to
self-contained position-independent images with **no unresolved relocations**.
The compiler's ELF object files are only a build-time intermediate. General relocations, import/export resolution, dependency management and integrity policy remain future work. VGA and PS/2 already load as native modules; see the current device behavior below.

## Build

```sh
make smod-32 smod-64 smod-check
make iso-32 iso-64 img-32
```

The initial test module was replaced in boot images by real PC hardware
modules (`com1.mod` and `cmos.mod`). The loader is common code under
`src/kernel/core/module/`. On C64 or MULTIPLAN/1 use this same header
with a different CPU architecture ID and corresponding architecture-specific
code generator/entry calling convention, **not an x86 binary**.


## Historical development notes

The following sections record earlier bootstrap milestones, including superseded ABI revisions and memory profiles. For current device behavior see the final sections below.

### Driver isolation: PC interrupt controllers

System/1 generic interrupt dispatch now uses the `system_irq_chip_ops_t`
registry. Hardware-specific 8259 PIC / 8253 PIT I/O lives in
`src/kernel/drivers/pc/pic_pit.c`, not `interrupts_common.c`.
The current x86 boot path registers this driver before initializing
interrupts. TTY, POSIX, scheduling and generic IRQ dispatch remain kernel
services. Runtime replacement of the interrupt controller is **not**
supported yet; the initial driver is a built-in bootstrap driver.


## 1 MiB floppy bootstrap memory

The floppy boot profile has only 1 MiB of installed physical RAM. The
current MM fallback marks memory beginning at 1 MiB as available; it must
not be used to allocate executable boot modules on this profile. The SMOD
loader therefore uses a **bounded statically reserved resident
arena** for the first module and refuses additional resident modules rather
than allocating nonexistent physical memory. This is a compatibility measure
until the floppy physical-memory map is provided to the page allocator.
The full i386/x86_64 boot profiles continue to use `kmalloc`.

## First real dynamically loaded PC drivers (ABI revision 2)

Native modules are now compiled as freestanding position-independent code
and linked at image address zero with `tools/linker/linker.smod.ld` (a
temporary **build-time** ELF; installed `.mod` files are fully native).

- `com1.mod`: probes and initializes the 16550 COM1 UART at 0x3F8
  (38400 baud, 8N1) and registers the independent COM1 UART endpoint. Kernel boot messages are not mirrored to COM1.
  On machines without a working compatible UART the module is skipped.
- `cmos.mod`: reads PC AT CMOS RTC with BCD/binary and 12/24-hour handling,
  registers a clock callback and logs the actual clock value at boot.

The System Module API has been extended from revision 1 to **revision 2**,
retaining the 32-byte container header (format revision 1). The callbacks
are installed only after a successful module entrypoint. Boot includes
`/boot/modules/com1.mod` and `/boot/modules/cmos.mod`. The 1 MiB floppy
uses a bounded 16 KiB **shared resident arena** so both modules fit if their
combined aligned images fit.

The kernel TTY uses device operations registered by the display and input
modules. The boot stages below describe when the drivers become available.

## Packaging

`SMOD_DRIVERS` in the Makefile specifies the system's default native driver
modules. ISO and floppy packaging copy only the selected module files,
so stale artifacts such as the earlier demo `hello.mod` are never silently
included by a wildcard. System Module API v1 objects are rejected by the
new ABI v2 loader.

## Platform isolation: floppy disk controller

The PC floppy disk controller (FDC), channel-2 ISA DMA programming,
seek/recalibration and sector commands now live in
`src/kernel/drivers/pc/floppy_fdc.c`. The hardware-neutral
`floppy_controller.h` interface lives in `src/kernel/core/fs/`.
The common filesystem layer retains cached FAT/boot sector handling,
VFS and generic block device logic, and **does not use x86 I/O ports**.

The i386 floppy platform explicitly registers the PC FDC at boot, before
the physical filesystem is mounted. This driver must currently be built
into the **bootstrap kernel**: a module stored on the disk cannot be
used to read the disk that contains it. Future platforms can register
different controller ops and still reuse the FAT12 and VFS code.


## Early SMOD boot stage (before the filesystem)

SMOD now has two stages. The first is called directly from the architecture
boot entry, **after the minimal paging map is ready** (x86_64 starts with only
2 MiB mapped), but **before the heap allocator, IRQ controller, filesystem or
userspace**. The validated module images are copied into a dedicated, bounded
16 KiB resident arena in the kernel and activated through the same SMOD ABI.
They cannot allocate with `kmalloc` or rely on POSIX at this stage.

- **GRUB / Multiboot2**: the loader accepts only module tags whose
  command line starts with `smod:`. Their code ranges and tag bounds
  must be within the active identity mapping. `rootfs.iso` is excluded.
  The SLB ISO loader passes these tags for the modules present on the image.
- **i386 floppy**: `com1.mod`, `cmos.mod`, `picpit.mod`, `ps2.mod` and
  `fdc.mod` are embedded by `early_smod.S` and activated by the early loader.
  The FDC is needed to read the physical drive. The i386 floppy kernel loads
  VGA from `/boot/modules/vga.mod` after mounting FAT12.

After the real filesystem is mounted, the ordinary second-stage loader
scans `/boot/modules`. Names of already activated early modules are
remembered and skipped; only additional modules are loaded.

The boot stub, page mapping, generic TTY and module loader are kernel
services. To distribute the boot-device driver independently of the floppy
kernel, SLB would need to read the driver before handing control to the kernel.

## PC native hardware module set

Boot media now distributes seven native drivers:
`com1.mod` (UART), `cmos.mod` (RTC), `picpit.mod` (8259 PIC and
8253 PIT), `vga.mod` (VGA console with cursor/line editing and display ABI 2 frame rendering),
`ps2.mod` (PS/2 keyboard and scancode translation), `fdc.mod`
(82077 floppy controller with 8237 DMA programming and two 1.44 MiB drives) and `ata.mod`
(512-byte logical sectors, legacy ATA PIO and ATAPI CD-ROM reads). ATA devices are named
`ata0` and `ata1` for the first channel, then `ata2` and `ata3` for the
second channel. ATAPI optical devices use the corresponding `cdr0`–`cdr3` names.
The lower number on each channel represents the master. Optical devices
translate 2048-byte CD blocks to 512-byte logical sectors. FDC ABI 2 adds
drive-indexed callbacks and drive discovery, while ABI 1 remains supported.

The SMOD API registers typed device operation tables. The
kernel **copies the operation tables** and activates a new driver only
after a successful entrypoint; callbacks remain in resident module code.
The entire module image including zero-initialized state must fit the
native SMOD memory limit. The floppy image retains built-in FDC and PIC/PIT
fallbacks for boot. The generic TTY, VFS, POSIX, CPU paging and usermode
services are part of the kernel.

Removing all built-in boot backends safely also requires a real
pre-kernel device discovery/driver manager and a memory map compatible
with the floppy's 1 MiB constraint.

## Historical boot validation

Earlier CI validation targeted the historical 1 MiB floppy
image and the i386/x86_64 GRUB ISO images in QEMU. It verifies that
every configured native driver has registered, the physical filesystem
mounts, and boot continues to the configured user shell. This tests
module activation, not every individual hardware operation (such as
keyboard input or editing a text line); interactive device behavior
must also be tested on the target hardware.

## Current VFS, /dev and /proc and optional display

The kernel provides live `devfs` and `procfs` virtual mounts at
`/dev` and `/proc` across FAT12, ISO9660 and RAMFS. Their entries are
not stored on the physical volume. Special device file handles are
dispatched through the VFS; `/dev/null`, `/dev/zero`, `/dev/tty`,
`/dev/console`, `/proc/version`, `/proc/uptime`,
`/proc/meminfo` and `/proc/modules` provide actual generated data.

On the floppy profile, VGA becomes available when the kernel loads
`/boot/modules/vga.mod` from FAT12. With that file absent at boot,
`/dev/vga0` is absent and COM1 still presents its serial Logon. The SLB
menu uses its own firmware console. The floppy profile still activates
PS/2 from its early boot payload. Reboot after changing a module file.

## Device files

The kernel exposes active virtual character devices through VFS:
`/dev/null`, `/dev/zero`, `/dev/tty`, `/dev/console`,
`/dev/ttyS0` (COM1 output via the native SMOD) and `/dev/kmsg`
(kernel logger output). `write()`, `read()` and `isatty()` operate
on actual device callbacks; these nodes are never stored on physical
disk. COM1 supports transmit and polled receive through ABI revision 4. VGA and COM1 have independent supervised Logon sessions; see [Logon](logon.md).


## Current validation and limits

The standard floppy run target uses 8 MiB RAM; 4 MiB streaming boot remains supported. Rebuild all modules when changing the module ABI (`make smod-check`). Runtime removal, arbitrary relocation and dependency resolution are not documented as supported. A module is trusted kernel code, not a sandboxed application. Host validation does not establish hardware or QEMU runtime correctness.
