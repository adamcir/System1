# SPRG v2 and swap follow-up

Build an image with `make all SPRG_VERSION=2`. Add `WITH_TESTS=1` for the
process smoke test and `FLOPPY_SWAP_KIB=256` for an optional swap area on a
1.44 MB floppy image. The default build still uses SPRG v1.

SPRG v2 processes use private x86 page tables. The kernel reads executable
pages on first access, zero-fills BSS and stack pages as needed, and shares
resident pages across `fork` until a write. The virtual layout provides
roughly 2 GiB for user programs, with a separate stack and guard page. Current
filesystems still use 32-bit file sizes and offsets, and each boot medium has
its own capacity. Non-PAE i386 has no hardware execute disable.

The storage layer can identify prepared swap areas on the floppy and ATA.
The swap manager can allocate, read, free and migrate slots when called by
the kernel. The process pager currently keeps loaded pages in RAM until the
process is reaped.

## Remaining work

- Add page replacement under memory pressure. Track dirty pages, discard
  clean pages that can be reconstructed, and save modified pages in swap.
  Coordinate page eviction with copy-on-write and pin user buffers while
  syscalls, filesystem operations, or device drivers access them.
- Expose privileged `swapon`, `swapoff`, and swap usage reporting. Connect
  `swapoff` to VM page restoration and migration. Add boot configuration for
  opt-in activation and test failure handling when RAM or another area is full.
- Add a bootable regression with a real SPRG larger than 64 KiB. Read data
  from widely separated file pages and use a large sparse BSS. Verify reload
  under memory pressure, parent/child isolation after swap, and teardown of
  executable pins and slots. Run on i386, x86-64, and i386 floppy.
- Add a filesystem mount for a secondary ATA device and test running a large
  SPRG from it. Check floppy reads, writes and swap bounds on physical hardware.
- Make SPRG v2 the default after the larger program and memory pressure tests
  pass. Keep the v1 loader for existing programs.
