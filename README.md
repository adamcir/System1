# System/1

System/1 is a small educational operating system written mainly in C and assembly. It uses a custom kernel, its own SPRG executable format, and the System Multi Utils userspace with MultiShell (MSh) and AdaText.

System/1 supports i386 and native x86-64 Ring 3 userspace, including a compact i386 floppy profile (8 MiB RAM by default, streaming fallback at 4 MiB). FAT12 provides writable floppy storage; ISO9660 is read-only. QEMU is the recommended test environment.

## Current features

- Single-CPU preemptive weighted scheduler, independent task memory backing, replacement `execve` and asynchronous `spawn`; `ps`, `top`, `renice`, `kill`, `killall`.
- Early and filesystem-stage SMOD loading: COM1, CMOS RTC, PIC/PIT, VGA, PS/2 and floppy controller; live VFS device and process files under `/dev` and `/proc`.
- Independent VGA and COM1 login sessions supervised by PID 1; automatic Logon restart, per-session identity and working directory.
- Root and guest accounts, optional passwords, PBKDF2-HMAC-SHA-256 authentication, groups and owner/group/other file permissions; `admdo` requires admdoers membership and the root password for non-root callers.
- MSh history, editing, path completion, globbing, conditional commands, stream redirection and `.msh` scripts; colored `ls`, symbolic links and recursive removal.
- WORLD / WARE profile: explicit passwordless root-only configuration for a trusted host.

## Native binary formats

- **SKRN** (`kernel.skr`): System Kernel, native header and flat load image for all three profiles.
- **SMOD** (`.mod`): System Module, native driver container.
- **SPRG** (`.prg`): System Program, native userspace executable.

SLB loads SKRN directly on ISO and floppy media; the ISO loader provides a Multiboot2-compatible handoff. GNU toolchain ELF objects and temporary linker output are build internals only, not System/1 executable formats. See [SKRN](docs/SKRN.md).

## System Init

SInit (`/sbin/init.prg`) is the userspace PID 1. Its exit or crash triggers kernel panic. `/etc/inittab` configures supervised login terminals; `fork`, replacement `execve`, `wait` and `waitpid` are available in the native API. Build without SMU using `make all WITH_SMU=0`, or without either userspace component using `make all WITH_SMU=0 WITH_INIT=0`. See [SInit](docs/SINIT.md) for limitations and the optional process test.

## Kernel diagnostics

SMU includes `bomb.prg`, a bounded userspace fault-injection and stability test utility. Run `bomb help` or `bomb all` on a disposable image. For a deliberate kernel panic screen test, run `make run-32 PANIC_TEST=1` (also `run-64` and `run-img-32`). See [BOMB](docs/BOMB.md).

Kernel boot logs are displayed only on the local console (`tty1`); COM1 (`ttyS0`) starts with its own Logon. Serial program I/O remains independent.

## System Load&Boot (SLB)

System Load&Boot is the native BIOS bootloader family for System/1 and other systems. The existing i386 FAT12 floppy loader is its first platform backend, with an AdavaLinux-inspired VGA interface with a white SL&B logo and `/boot/slb/slb.cfg` configuration. Current backends are i386 and x86_64 BIOS El Torito ISO plus i386 FAT12 floppy. Native ISO builds no longer require GRUB at runtime. The ISO backend retains the Multiboot2 handoff; other platforms and the native installer remain planned. Full boot verification is required. See [System Load&Boot](docs/SLB.md).

## Documentation

- [Architecture and boot](docs/architecture.md)
- [Userspace and shell](docs/userspace.md)
- [Scheduler](docs/scheduler.md)
- [Logon, accounts, groups and permissions](docs/logon.md)
- [Native modules](docs/SMOD.md) and [native formats](docs/NATIVE_FORMATS.md)
- [System Multi Utils](src/userland/smu/README.md)

## Current limitations

SPRG v2 is the default and uses private demand-paged mappings, COW and opt-in swap. Build legacy SPRG v1 programs with `SPRG_VERSION=1`; v1 uses bounded low-address slots. Live swap controls: `swapon`, `swapoff`, `swapmove`, `swapstat`, `/proc/swaps`. See [Swap](docs/SWAP.md). The scheduler is single-CPU; general POSIX signals and pipelines are not supported. ISO account changes are volatile. FAT12 permissions are path-based with bounded metadata; access control is not a hardened sandbox. Passwordless default accounts are for trusted development. General HDD/SSD installation, networking and broad PC hardware support are not claimed here.

## Custom data media

Place files and subdirectories in `media/disk/`, `media/cd/` and
`media/floppy/`. These local source files are ignored by Git. Run
`make media` to package them, or `make run` to build and boot the i386 ISO
with all three data devices attached. `make run-64` and `make run-img-32`
also attach the media.

| Source | Image (under `build/artifacts/media/`) | System/1 device |
| --- | --- | --- |
| `media/disk/` | `disk.img` (32 MiB MBR/FAT16) | `/dev/ata0p1` |
| `media/cd/` | `cd.iso` (ISO9660/Rock Ridge) | `/dev/cdr3` |
| `media/floppy/` | `floppy.img` (1.44 MiB FAT12) | `/dev/fd0` |

With the floppy boot target, the custom floppy is `/dev/fd1` and the
boot floppy is `/dev/fd0`. After logging in as root:

```sh
ls /dev
mount -w /dev/ata0p1 /mnt/disk
mount /dev/cdr3 /mnt/cd
mount /dev/fd0 /mnt/floppy
ls /mnt/disk
ls /mnt/cd
ls /mnt/floppy
```

The CD and secondary floppy mounts are read-only. The HDD is writable
with `mount -w`. Each `make media`, `make all` or run target regenerates
the data images from the local source directories, so guest changes to
the generated images are discarded at the next packaging step.
Use `make media MEDIA_DISK_MIB=64` for a larger HDD image.
The directories themselves are never modified by the packaging tool.

## Disk devices

The ATA SMOD detects up to four legacy IDE devices, including read-only ATAPI CD-ROMs as `cdr0` through `cdr3`. The kernel scans their
MBR tables at boot and registers primary partitions as `ata0p1`, `ata0p2`,
etc., preserving the original partition numbers. `cat /proc/partitions`
lists registered sector devices and their capacity in 512-byte sectors.
Raw ATA disks and partitions below 4 GiB are available for read-only access
under `/dev`. Larger devices remain available to the kernel sector interface.
Extended/logical partitions, GPT and HDD boot are pending. Prepared swap areas
can use the registered sector devices.

Root can attach up to four FAT volumes or ISO9660 CDs from ATA, ATAPI or secondary floppy devices, at
existing directories under `/mnt`. Secondary mounts are root-only and read-only by default. `mount -w` enables
writes on FAT12/FAT16/FAT32 primary ATA partitions.
The boot images include `/mnt/disk` and `/mnt/disk2`. Open files, working
directories and demand-paged executables keep their mounts busy until released.

```sh
mount /dev/ata0p1 /mnt/disk
mount /dev/ata0p3 /mnt/disk2
cat /mnt/disk/text.txt
mount
umount /mnt/disk2
umount /mnt/disk
```

Writable mounts support creating, replacing, appending, truncating and deleting
8.3 files, creating/removing directories, and sparse writes. Long names can be
read; creating or modifying long-name entries is pending. Replacing a file
allocates a new chain before publishing it, so it requires free space for the
new contents. The existing floppy writer retains its 4 KiB write limit.
Open files and running SPRG images are protected from incompatible mutations.

```sh
mount -w /dev/ata0p1 /mnt/disk
mkdir /mnt/disk/notes
write /mnt/disk/notes/hello.txt "Hello System/1"
sync
umount /mnt/disk
```

FAT16 and FAT32 retain read-only support for fragmented files, long names
within the existing name limits, and running SPRG programs.

Run `make partition-check` for host MBR tests and
`python3 tools/tests/qemu_process_smoke.py --mode disk` after `make all`
for the QEMU partition discovery and read-boundary test.
Use `make all WITH_TESTS=1` and `python3 tools/tests/qemu_process_smoke.py --mode mount`
for simultaneous mounts, busy unmounts and executing a SPRG from an ATA partition.
Use `--mode fat` to exercise a mixed FAT16/FAT32 disk with fragmented files, high FAT32 clusters and an active non-default FAT copy. Use `--mode write` and `--mode fat-write` for writable operations, disk-full rollback and host-side `fsck.fat` validation.

## Requirements on x86_64 Hosts

Install the tools required for building the kernel, System Multi Utils, floppy images, and SLB-based ISO outputs (GRUB tools are retained for independent Multiboot2 validation):

```sh
sudo apt update
sudo apt install -y \
  build-essential gcc-multilib nasm xorriso mtools dosfstools perl \
  grub-pc-bin grub-common qemu-system-x86 python3
```

## Download the Sources

Clone this repository:

```sh
git clone https://github.com/adamcir/System1
cd System1
```

## Build

Build all current System/1 images:

```sh
make all
```

The build can also be run step by step:

```sh
make modules-32
make modules-64
make modules-img-32
make user-programs
make iso-32
make iso-64
make img-32
```

`make user-programs` builds the standard System Multi Utils programs. Example and test programs under `examples/` are not built automatically.

## System Multi Utils

System Multi Utils (SMU) is the standard userspace utility set for System/1. It is not a multicall binary: every utility is compiled as its own SPRG executable in `/bin`.

The standard set includes MultiShell (MSh), filesystem utilities, system administration commands, and AdaText.

Examples:

```text
/bin/msh.prg
/bin/ls.prg
/bin/cat.prg
/bin/echo.prg
/bin/clear.prg
/bin/write.prg
/bin/stat.prg
/bin/sleep.prg
/bin/adatext.prg
/bin/kconfig.prg
/bin/reboot.prg
/bin/shutdown.prg
```

Useful SMU examples:

```sh
clear
write /root/notes.txt "Hello System/1"
write -a /root/notes.txt "Another line"
stat /root/notes.txt
sleep 1
sync
```

AdaText is a fullscreen editor with line numbers, scrolling, search, CP437 symbols and save dialogs. Open a file or start a new one:

```sh
adatext /root/notes.txt
```

Use Ctrl-S to save, Ctrl-O to save as, Ctrl-W to search, Ctrl-T for symbols and Ctrl-X to exit. The `scurses` library is available for other native text UI programs.

## Output Files

After a successful build, the main artifacts are written to `build/artifacts/`:

- `build/artifacts/images/system1-iso-32.iso`
- `build/artifacts/images/system1-iso-x86_64.iso`
- `build/artifacts/images/system1-img-32.img`
- `build/artifacts/i386/kernel.skr`
- `build/artifacts/x86_64/kernel.skr`
- `build/artifacts/i386-floppy/kernel.skr`

## Run in QEMU

### i386 ISO

```sh
make run-32
```

### x86-64 ISO

```sh
make run-64
```

The x86-64 target builds native 64-bit SMU and runs SPRG v2 and legacy v1 programs in long-mode ring 3. Replacement exec and asynchronous task spawning coexist; low-address program slots remain.

### i386 Floppy

```sh
make run-img-32
```

The floppy target uses a writable FAT12 root filesystem. The normal `make run-img-32` command uses 8 MiB RAM by default, prefetches the FAT12 volume into RAM, and starts independent VGA and COM1 Logon sessions when the devices are available. To interact with COM1 on the host, configure a serial backend, e.g. `make run-img-32 QEMUFLP="qemu-system-i386 -m 8M -serial stdio"`. The older 1 MiB single-shell configuration is no longer supported for userspace.

---
*System/1 - by Adam Cir (Adava), Adava Software / Adava Development in 2026. The OS is under license GPLv3.*


## Recovery and validation

The built-in Kernel Shell provides filesystem and diagnostic operations. Normal Logon exit or failure is supervised by PID 1 and does not automatically enter Kernel Shell; a damaged root filesystem may require offline repair.

```sh
make native-check
make smod-check
make scheduler-check
make password-check
```

These host checks do not replace interactive QEMU or physical hardware testing.

### Floppy RAM cache and hardware compatibility

SLB loads SKRN first, then uses BIOS track reads to prefetch the FAT12
volume into reserved RAM when at least 6 MiB of contiguous extended
memory is available (typically an 8 MiB machine). Lower-memory systems
retain streaming reads. The kernel builds a FAT chain index and a bounded
directory lookup cache; reads from cached files never require the FDC.
Writes are synchronous and compared against the cached sector before
being committed to disk. A detected mismatch disables cached writes
until reboot. The mounted boot floppy must not be removed/replaced.
Swap-tail sectors are always physical I/O. The FDC motor stops after
two seconds of inactivity or immediately after a failed transfer.

On the floppy profile MSh keeps command history in RAM by default; set
`history_persist=1` in `/etc/msh.cfg` to restore history writes to disk.
