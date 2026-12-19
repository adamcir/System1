# System/1 priority scheduler

The x86-64 and both i386 profiles schedule independent Ring 3 SPRG processes on one CPU.

## Policy and context

- PIT: 100 Hz, two-tick nominal user-mode quantum (20 ms).
- Smooth weighted round-robin: priorities 0..31, default 15, weight priority+1.
  Equal-priority tasks rotate and lower-priority runnable tasks still get CPU time.
- The ISO process table has 64 entries and the floppy table has 8 entries, including PID 0 (kernel idle context) and PID 1 (SInit). The actual number of processes is limited by available contiguous physical pages.
- Each ISO user task allocates its own 252 KiB physical backing on demand for the existing
  SPRG v1 virtual window 0x60000..0x9efff, 16 KiB kernel stack, register context
  and floating-point state (FXSAVE on x86-64, legacy x87 save on i386). Allocated physical pages are released when the task is reaped, or when creation fails. The active low pages are remapped on each task switch.
  The kernel identity mappings stay supervisor-only.
- Preemption happens on timer return from Ring 3. Kernel operations are not
  arbitrarily preempted; terminal input and nanosleep explicitly yield.
  A sleeping task is reconsidered on the next timer tick.
- `execve` replaces the current image; `fork` and `waitpid` provide child lifecycle, `task_spawn` is detached and asynchronous.
  Detached tasks are reaped after switching away, and orphaned children are
  reparented to PID 1. User faults end the task rather than freezing every task.
- SPRG v1 remains a low-address, 64 KiB-file format. This is not a full
  demand-paged virtual-memory system. No SMP, general catchable Unix signals, or POSIX job control yet. Accounts and groups are implemented separately; see [Logon](logon.md).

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

Ctrl+C aborts the foreground synchronous command (status 130, signal 2
in wait status) and its forked job members on that terminal, including
CPU-only loops and sleeping calls. It does not kill the login shell or
an independent terminal. Interactive applications may disable automatic
interrupt delivery via TIOCSINTR to handle Ctrl+C as an ordinary key
(e.g. AdaText dialogs); this is per-process and resets on exec.

top samples PIT ticks per process over an interval and sorts by measured CPU
share. It exits on q or Ctrl-C. This is tick-based CPU accounting, not an
instruction counter. ps includes ready, running, waiting and zombie states.

## Independent terminals

Userspace SInit (PID 1) supervises separate Ring 3 `/bin/syslogon.prg` sessions on VGA tty1 and COM1 ttyS0 when available. Each login session has its own process, identity, memory, cwd and standard descriptors. Logon is restarted after exit or fault, with retry throttling. Boot diagnostics are local to VGA tty1; UART reception remains polled. ttyS0 starts with its independent Logon. See [Logon](logon.md).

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

## Floppy boot and independent terminals

The standard command is `make run-img-32`. QEMU defaults to 8 MiB RAM. VGA runs the local Logon; use `make run-img-32 QEMUFLP="qemu-system-i386 -m 8M -serial stdio"` for an interactive COM1 Logon in the host terminal. There is no separate serial boot target or console-selection setting.

The image remains a 1.44 MB FAT12 floppy. The kernel still links below 0x60000 and its paging tables cover the first 16 MiB. The BIOS extended-memory size is passed by stage2 and the allocator uses only reported memory above 1 MiB. The floppy profile has eight process slots (including PID 1); a 1 MiB-only machine no longer has enough memory to start userspace with this scheduler and falls back to KSh. The previous single-shell 1 MiB profile is not retained in this build. The same scheduler and 32-bit context switch as the ISO profile are used. Cached root reads do not access the FDC; writes and streaming-mode I/O remain synchronous and can briefly delay both terminals. Boot messages stay on tty1; shell I/O is not mirrored.

Run `make clean && make run-img-32` after pulling. Check `ps` from both terminals, then change their working directories independently and run a command on each. Test `spawn sleep 60`, `top` and `killall sleep`. QEMU integration requires runtime testing.
