# System/1 priority scheduler

The native x86-64 kernel schedules independent Ring 3 SPRG processes on one CPU.
The i386 and i386-floppy kernels retain synchronous execution; process listing
and tick accounting are available there but asynchronous scheduling, kill and
priority changes return ENOSYS.

## Policy and context

- PIT: 100 Hz, two-tick nominal user-mode quantum (20 ms).
- Smooth weighted round-robin: priorities 0..31, default 15, weight priority+1.
  Equal-priority tasks rotate and lower-priority runnable tasks still get CPU time.
- The process table has 16 entries, including PID 1 (protected kernel context).
- Each x86-64 user task has its own 252 KiB physical backing for the existing
  SPRG v1 virtual window 0x60000..0x9efff, 16 KiB kernel stack, register context
  and FXSAVE state. The active low pages are remapped on each task switch.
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

When COM1 RX and the local VGA terminal are available, x86-64 bootstrap launches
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
