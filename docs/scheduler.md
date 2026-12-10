# System/1 priority scheduler

The native x86-64 and normal i386 ISO kernels schedule independent Ring 3 SPRG processes on one CPU. The 1 MiB i386-floppy profile retains synchronous execution and four process-table entries; process listing and tick accounting are available there, but asynchronous scheduling, kill and priority changes return ENOSYS.

## Policy and context

- PIT: 100 Hz, two-tick nominal user-mode quantum (20 ms).
- Smooth weighted round-robin: priorities 0..31, default 15, weight priority+1.
  Equal-priority tasks rotate and lower-priority runnable tasks still get CPU time.
- The ISO process table has 64 entries, including PID 1 (protected kernel context). The actual number of processes is limited by available contiguous physical pages.
- Each ISO user task allocates its own 252 KiB physical backing on demand for the existing
  SPRG v1 virtual window 0x60000..0x9efff, 16 KiB kernel stack, register context
  and floating-point state (FXSAVE on x86-64, legacy x87 save on i386). Allocated physical pages are released when the task is reaped, or when creation fails. The active low pages are remapped on each task switch.
  The kernel identity mappings stay supervisor-only.
- Preemption happens on timer return from Ring 3. Kernel operations are not
  arbitrarily preempted; terminal input and nanosleep explicitly yield.
  A sleeping task is reconsidered on the next timer tick.
- Existing execve remains synchronous (parent waits); task_spawn is asynchronous.
  Detached tasks are reaped after switching away, and orphaned children are
  reparented to PID 1. User faults end the task rather than freezing every task.
- SPRG v1 remains a low-address, 64 KiB-file format. This is not a full
  demand-paged virtual-memory system. No SMP, general Unix signals, users/groups,
  job-control groups or POSIX waitpid yet.

## SMU commands

    ps
    top
    top -n 1
    spawn sleep 60
    renice 25 4
    kill 4
    killall sleep

Higher numbers mean higher scheduling weight, unlike Unix nice. kill (with or
without -9) and killall currently force termination; they do not deliver a
catchable SIGTERM. PID 1 cannot be killed or reprioritized.

top samples PIT ticks per process over an interval and sorts by measured CPU
share. It exits on q or Ctrl-C. This is tick-based CPU accounting, not an
instruction counter. ps includes ready, running, waiting and zombie states.

## Independent terminals

When COM1 RX and the local VGA terminal are available, both ISO kernels' bootstrap launches
a separate instance of the configured shell bound to /dev/ttyS0, and a local
instance using the normal VGA/PS2 standard streams. Each has its own process,
memory, cwd and input/output descriptors. Boot messages still appear on both
outputs until the shell startup boundary. The serial MSh uses a separate history
path. UART reception remains polled; automatic shell respawn is not implemented.

    make scheduler-check
    make clean
    make iso-64
    make run-64 QEMU64="qemu-system-x86_64 -m 64M -serial stdio"

Smoke test: type different cd commands in VGA and serial, inspect ps in both,
start spawn sleep 60, change its priority using renice, and kill it from the
other terminal. Run top in one terminal and verify the other remains responsive.
Exit top with q. Verify a missing serial port does not prevent local startup.

The host scheduler-check tests the policy (weighted ratios, equal-priority
rotation, exclusion of blocked tasks and empty run queue); a QEMU boot is still
needed to validate context switching, paging, UART and syscall integration.

## Low-memory floppy profile

The linker guard at 0x60000 is retained: kernel sections must not overwrite the fixed Ring 3 program and stack windows. Floppy objects are compiled with size optimization and section garbage collection; the unused ISO9660 driver is not referenced. The floppy page tables cover only the first 4 MiB, and the 1 MiB memory profile does not advertise nonexistent extended RAM as allocatable. The boot entry clears BSS explicitly and the filesystem copies the boot information record before the shell stack can overwrite its original address. The kernel still uses FAT12 and the embedded early SMOD modules. Rebuild all objects after these changes.

```sh
make clean
make run-img-32
make run-32 QEMU32="qemu-system-i386 -m 32M -serial stdio"
make run-64 QEMU64="qemu-system-x86_64 -m 64M -serial stdio"
```

On the two ISO builds test multiple background jobs with spawn, inspect with ps/top and change priorities or kill from the other terminal. The floppy profile is intentionally not an asynchronous multitasking build.

### Serial console on the 1 MiB floppy image

The low-memory build has one synchronous shell, not two simultaneous MSh processes. Run `make run-img-32-serial` to select COM1 and attach it to the host terminal (default QEMUFLP now includes `-serial stdio`). Normal `make run-img-32` selects VGA/PS2 by default; `console=ttyS0` in the floppy kernel configuration selects serial instead. The serial shell's standard descriptors target COM1, and its children inherit them. Boot diagnostics are still mirrored; on exit or failure the VGA recovery shell is restored. ISO builds retain their separate concurrent sessions.

Floppy sector I/O now uses a 512-byte aligned DMA bounce buffer and bounded FDC sense retries. This avoids DMA boundary failures caused by changed kernel layout and prevents a missing sense result from triggering an enormous nested polling loop.
