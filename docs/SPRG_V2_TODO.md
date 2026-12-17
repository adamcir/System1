# SPRG v2 and swap follow-up

SPRG v2 is the default. Use `make all SPRG_VERSION=1` to build legacy
programs. Add `WITH_TESTS=1` for process and v2 VM tests, and
`FLOPPY_SWAP_KIB=256` for an optional swap area on a 1.44 MB floppy image.

SPRG v2 processes use private x86 page tables. The kernel reads executable
pages on first access, zero-fills BSS and stack pages as needed, and shares
resident pages across `fork` until a write. The virtual layout provides
roughly 2 GiB for user programs, with a separate stack and guard page. Current
filesystems still use 32-bit file sizes and offsets, and each boot medium has
its own capacity. Non-PAE i386 has no hardware execute disable.

The storage layer can identify prepared swap areas on the floppy and ATA.
The swap manager can allocate, read, free and migrate slots when called by
the kernel. The process pager now reclaims reconstructible pages and swaps modified pages under allocation pressure. See [Swap](SWAP.md) for runtime control, limits and tests.

## Automated regression

Run `make all WITH_TESTS=1` followed by
`python3 tools/tests/qemu_process_smoke.py --mode vm`. The test uses an
executable larger than 64 KiB, sparse BSS, actual RAM pressure, live ATA
swap migration, fork isolation, cross-page syscall buffers, swapoff and
executable pin release on writable FAT12. It runs on all three profiles
with temporary disks and a copy of the floppy image.

## Remaining work

- Verify swap and page replacement on physical media, including floppy-backed swap.
- Add boot configuration for opt-in activation if desired.
- Add a filesystem mount for a secondary ATA device and test running a large
  SPRG from it. Check floppy reads, writes and swap bounds on physical hardware.
