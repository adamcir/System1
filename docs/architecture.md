# System/1 source layout

System/1 keeps platform-independent code separate from architecture and boot-media code.

```text
src/
  boot/                    early boot sources and custom floppy loader
  kernel/
    core/                  architecture-independent kernel services and driver ABIs
    arch/
      i386/                i386 entry, ISR and architecture wrappers
      i386-floppy/         i386 custom-floppy target
      x86_64/              x86-64 entry, ISR and architecture wrappers
  drivers/
    pc/                   PC VGA and PS/2 hardware driver implementations
  lib/
    user/                  userspace support library

include/
  system1/                 public System/1 userspace headers

rootfs/
  i386/                    i386 CD filesystem source
  i386-floppy/             FAT12 floppy filesystem source
  x86_64/                  x86-64 CD filesystem source

tools/
  linker/                  kernel linker scripts
  mkiso-i386.sh
  mkiso-x86_64.sh
  mkimg-32.sh

docs/                      design notes and historical plans
examples/                  example System/1 programs
```

## Early bootstrap

The kernel does not depend on a userspace `init` yet.

Current boot flow (schematic):

```text
bootloader
  -> architecture entry and minimal CPU/paging setup
  -> early SMOD loader
  -> memory, IRQ and boot-media initialization
  -> bootstrap VFS / RAMFS and physical root selection
  -> filesystem-stage SMOD loading and live /dev, /proc
  -> userspace services and scheduler
  -> PID 1 Logon supervisor
  -> independent syslogon.prg sessions -> configured MSh
```

RAMFS is the bootstrap/fallback filesystem. PID 1 supervises Logon and retries failures rather than automatically dropping to Kernel Shell. See [SMOD](SMOD.md), [scheduler](scheduler.md) and [Logon](logon.md).


## Floppy memory model

The i386 floppy target does not mirror the complete 1.44 MB disk in RAM.
The stage-2 loader keeps only the FAT12 boot sector, FAT and root-directory
metadata in low memory. File and subdirectory sectors are read through the
floppy controller on demand. This keeps RAMFS independent from the physical
disk image and avoids requiring memory at 0x00200000 on the historical low-memory profile. The current standard floppy QEMU target uses 4 MiB RAM.


## Live physical filesystem mode

RAMFS is only the bootstrap and fallback root. After FAT12 or ISO9660 media is
successfully detected, the physical filesystem becomes the active `/`.

For writable FAT12 floppy media, filesystem mutations are synchronous:

```text
mkdir /root/test
  -> FAT12 directory entry + cluster written to floppy immediately

write /root/file.txt ...
  -> FAT12 data/FAT/directory entry written to floppy immediately

rm /root/file.txt
  -> FAT12 directory entry deleted and cluster chain released immediately
```

There is no dirty-file queue and shutdown/reboot does not ask whether changes
should be saved. `/dev` and `/proc` are live virtual mounts rather than physical directory contents. The floppy image source currently
contains only the intended persistent top-level trees such as `/boot` and
`/root`.


## Floppy boot reservation

The custom FAT12 floppy reserves sectors 0..79 for the boot path:

```text
LBA 0       stage1 + FAT12 BPB
LBA 1..79   reserved stage2 area
LBA 80..    FAT12 tables, root directory and data
```

This is intentional. The live FAT12 allocator must never be able to reuse the
sectors containing stage2. Stage2 also keeps the FAT12 root directory and the
`/boot` directory in separate buffers; loading `/boot` must not overwrite
the root-directory cache exported to the kernel.

## ATA primary partitions

After filesystem-stage SMOD activation, bootstrap scans each registered ATA
whole disk for a valid MBR. The complete primary table is checked for its
signature, boot indicators, in-range sectors and overlapping extents before
any child devices are published. Protective/hybrid GPT tables are rejected;
extended partition containers are skipped. The physical block device remains
registered, and each primary partition uses a bounded offset view of it.

The partition suffix preserves the slot in the table (p1 through p4).
`/proc/partitions` lists the registered names and capacities in sectors.
Root can read ATA raw devices and partitions below 4 GiB in `/dev`; their
kernel sector interface can address the full LBA28 capacity. The raw device
nodes are read-only.

## Secondary mounts

The boot filesystem remains `/`. A VFS dispatcher routes path operations to
FAT12/FAT16/FAT32 volumes attached under `/mnt` and distinguishes their open node IDs from
root and pseudo-filesystem IDs. Each FAT volume has its own BPB, directory
state and open-file table. Scratch buffers are shared by serialized filesystem
operations. The kernel classifies FAT by data cluster count, validates its geometry against the partition size, and follows the selected FAT copy. FAT32 uses a cluster-chain root directory and 28-bit cluster numbers. File and directory traversal detects cycles and invalid or reserved clusters.

Root can mount existing directories under `/mnt` via `mount`/`umount`; the
current implementation exposes up to four root-only FAT12, FAT16 or FAT32 mounts.
They default to read-only; `mount -w` enables writes to primary ATA partitions.
Whole-disk aliases cannot be mounted alongside their partitions.
Unmount refuses volumes with open files (including executable image pins) or
active process working directories. `/proc/mounts` lists the active mounts.
Foreign volume permissions are derived from mount mode and are root-only, so
file creation and deletion never alter the boot filesystem's permission database.
The secondary FAT writer updates the active FAT or all mirrored copies,
changes directory entries after allocating and writing replacement chains,
and frees old clusters after publication. Failed space allocation leaves the old
file intact; ambiguous metadata I/O failures disable further writes on the
volume. FAT32 free-space hints are invalidated before allocation changes and
updated on sync/unmount. Directory chains can grow, except fixed FAT12/FAT16
roots. Creation and mutation use 8.3 names; existing long-name entries remain
readable. The implementation is synchronous and non-journaled.
