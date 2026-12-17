# System Init (SInit)

The kernel idle context is PID 0. Bootstrap reads init= from /etc/kernel.cfg
(default /sbin/init.prg). The first successfully launched SPRG is PID 1.
PID 1 is protected against kill; its exit or user fault panics the kernel.
SInit is built separately from SMU and installed under /sbin. /etc/inittab
contains terminal and absolute program path pairs, up to four entries.
SInit reaps waitable children and respawns configured login sessions every
second when the device and executable exist. The PID-1-only init_session
syscall creates a pre-authentication session leader with isolated stdio;
the kernel does not hardcode a login executable. Login capability is not
inherited by fork. Successful Logon execve replaces itself with the shell.

If init cannot start, the kernel remains operational; only an installation
with passwordless root enters KSh automatically. Otherwise it idles; use
offline recovery. Missing SMU does not cause PID 1 to exit.

## Process API

fork shares SPRG v2 pages with copy-on-write, copies the legacy v1
window and syscall return frame as appropriate, and clones open descriptors. Parent receives child PID, child receives zero.
execve replaces the current image and retains PID, cwd, credentials and
descriptors; failure leaves the old image intact. waitpid supports positive
PID or -1, blocking or WNOHANG; wait status encodes exit or fatal signal.
system1_run preserves the old synchronous SMU execution contract.
Detached task_spawn remains an extension and is automatically reaped.
Process groups, general signals and pipes are still pending.

Run make native-check and make all; test ps, logout, independent VGA/COM1,
fork/exec/wait and removing SMU on a test image. Full QEMU verification
is required for all three profiles; the architecture-specific syscall
frame and fixed memory window remain important constraints.

## Independent build profiles

- `make sinit` builds only init and its userspace library for i386 and x86_64.
- `make all WITH_SMU=0` packages the kernel, modules and SInit without SMU.
  SInit stays alive with no login executable.
- `make all WITH_SMU=0 WITH_INIT=0` packages no SMU or SInit; the passwordless
  root profile enters KSh, protected profiles stay in kernel-only idle.
- `make all WITH_TESTS=1` includes the optional process test. Log in and run
  `/sbin/proctest.prg`; expect PROC TEST PASS. It is not in ordinary images.
  The test checks fork return values, private stack data, exit/reap status,
  failure of exec, successful replacement and wait. Run on all profiles.

Back up the floppy image before changing profiles; rebuilding regenerates
the image and does not guarantee preservation of arbitrary user files.

CI builds fresh optional process-test images and exercises them through serial Logon. To test PID 1 termination manually, use a disposable image and select `init=/bin/true.prg` in kernel.cfg; its successful exit must panic the kernel. Normal kill rejects PID 1. Restore the configuration offline afterward.
