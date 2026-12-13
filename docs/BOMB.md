# BOMB — System/1 kernel stability diagnostics

BOMB is an independent SMU SPRG executable installed at /bin/bomb.prg
for i386, x86_64 and i386-floppy. It uses existing system calls and CPU
exceptions. No kernel panic hook or additional kernel syscall is required.

Use disposable QEMU images and back up writable floppy images. A healthy
kernel rejects invalid requests and terminates only the faulting process.
A kernel panic, hang, or unexpected return is a regression, not success.

Run `bomb` to select a test interactively or `bomb help` for the list.
`bomb all` runs each test once. Individual tests:

| Test | Expected behavior |
| --- | --- |
| syscalls | Invalid syscall, pointer and length rejected |
| ud2 | Child terminates on invalid instruction |
| pagefault | Protected memory access terminates child |
| privilege | Privileged instruction terminates child |
| divide | Division by zero terminates child |
| fds | Bounded descriptor allocation, close and reuse |
| fork | Up to six children; independent memory, wait and reuse |
| scheduler | Two tasks yield repeatedly, then exit cleanly |
| exec | Failed exec preserves process; successful exec replaces it |
| pid1 | Normal kill of PID 1 is rejected |

Output is green OK, red FAIL or yellow SKIP. Exit status: 0 pass,
1 failure, 2 skipped/usage. Low memory may prevent child creation and
produce SKIP; this is not a successful test. All tests are bounded,
do not modify persistent files, and use only the current System/1 ABI.
The program cannot report a kernel hang or panic after it occurs;
observe the VM externally.

To check the deliberate PID 1 panic policy, use the separate boot test
described in SINIT.md on a disposable image. BOMB does not attempt to
bypass PID 1 protection or force a panic via privileged kernel code.
