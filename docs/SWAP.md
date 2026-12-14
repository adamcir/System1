# System/1 swap

Swap is opt-in and controlled live by root. SPRG v2 uses private page
tables, demand paging, and copy-on-write. Its pager attempts to reclaim
pages before user frame allocation: reconstructible pages are dropped,
modified pages go to an enabled swap area. Each frame owns at most one
slot even when shared by fork. All aliases are unmapped before freeing
RAM. Kernel pages and validated syscall buffers stay resident. The first
replacement policy is FIFO with software touches, not full hardware LRU.

## Runtime commands

    swapon /dev/fd0
    swapon /dev/ata0
    swapstat
    cat /proc/swaps
    swapmove /dev/fd0 /dev/ata0
    swapoff /dev/ata0

Names may omit /dev/; they are logical block names (not necessarily
published devfs nodes). floppy, fd0 and /dev/fd0 are aliases. Commands
control prepared block areas rather than arbitrary raw writes. Swapmove
activates the destination if necessary, moves the source's live pages
specifically there, and disables the source on success. Swapoff moves
pages to other enabled areas or restores them to RAM. If a target is
full or I/O fails, the source remains active; successful partial moves
remain valid. Nothing is freed before its contents are safely preserved.
Do not remove or exchange active removable media. There is no hot-unplug
or media identity tracking yet.

## Preparing media

Use a disposable image. Build v2 userspace and reserve a floppy tail:

    make img-32 SPRG_VERSION=2 FLOPPY_SWAP_KIB=256

This shrinks the FAT12 volume and reserves a separate swap area beyond
it. The disk's raw devfs view excludes the swap tail. To prepare a new
standalone swap device image on the host:

    python3 tools/mkswap.py device swap.img 8192

Attach it to QEMU as an IDE drive. The tool refuses to overwrite an
existing file. The same S1SWAP1 format works for any registered writable
512-byte logical-sector block device. Currently ATA PIO and the first
floppy drive are the concrete drivers. A floppy boot volume must use a
reserved tail; an unmounted standalone floppy can use a sector-zero swap
header. Write-protected, read-only and unprepared devices are rejected
or fail I/O. There is no arbitrary swap-file support or USB/AHCI/NVMe
driver yet, and no support for non-512-byte logical sectors.

SPRG v1 remains supported, but its fixed RAM windows cannot be swapped.
Only SPRG v2 user frames are reclaimable; kernel allocations can still
fail from exhaustion or fragmentation. Runtime swap is not hibernation.
The on-disk contents are not encrypted; use trusted disposable media.
The current kernel is single-CPU and performs synchronous block I/O;
floppy paging is slow.

Run `make swap-check` for host tests of the real portable pager with
mock RAM and block devices, storage bounds, slot migration and failures.
Validate boot, memory pressure, COW and live migration in QEMU and on
hardware before treating this as production storage.
