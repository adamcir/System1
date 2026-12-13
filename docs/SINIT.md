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

fork copies the current private SPRG window and syscall return frame, and
clones open descriptors. Parent receives child PID, child receives zero.
execve replaces the current image and retains PID, cwd, credentials and
descriptors; failure leaves the old image intact. waitpid supports positive
PID or -1, blocking or WNOHANG; wait status encodes exit or fatal signal.
system1_run preserves the old synchronous SMU execution contract.
Detached task_spawn remains an extension and is automatically reaped.
No copy-on-write, process groups, general signals or pipes yet.

Run make native-check and make all; test ps, logout, independent VGA/COM1,
fork/exec/wait and removing SMU on a test image. Full QEMU verification
is required for all three profiles; the architecture-specific syscall
frame and fixed memory window remain important constraints.
