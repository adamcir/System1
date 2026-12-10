# System/1 Logon and MSh scripts

All boot profiles start /bin/syslogon.prg as a Ring 3 session leader under
PID 1. The kernel supervises VGA tty1 and COM1 ttyS0 independently. On exit,
Ctrl-C at the login prompt, or a fault, the supervisor starts a new logon on
that terminal (retry at most once per second). There is no automatic Kernel
Shell fallback. If the executable is missing the supervisor logs an error
and retries. Booting with a damaged root filesystem requires offline repair.

Default development accounts: root (UID 0, /root) and guest (UID 1000,
/home/guest). The kernel stores the selected UID and session ID in the process
table; child processes inherit both. Logon can select an account only once,
and only a supervisor-created session leader has the login capability.
Logging out also terminates remaining background jobs in that session.
Non-root task management is limited to the caller's own UID and session;
useradd and reboot/shutdown syscalls require UID 0.

**This is passwordless development account selection, NOT authentication or
a security boundary.** Anyone with console access can choose root. FAT12 and
the existing VFS have no complete ownership, ACL or terminal access control.
Do not expose a serial console to untrusted clients or store secrets on this OS.
Password verification, protected credential storage and complete access
control are future work.

Commands:
    whoami
    id
    users
    useradd adam
    logout

useradd is root-only and allows 15-character lowercase account names
(letters, numbers, hyphens, underscores; first character a letter). At most
16 accounts including root and guest. Additional account names are read
from /etc/users, one per line; lines beginning with # are ignored. IDs are
assigned in file order. Do not reorder existing accounts. On writable FAT12
useradd appends to the file and attempts to create /home/name. ISO filesystems
are read-only; useradd creates a volatile account for the current boot.
For persistent ISO users, edit rootfs/<architecture>/etc/users and create
their home directories before building. If a home cannot be opened, login
starts in /. History is per account and terminal (history or histser).

The kernel.cfg shell setting now selects the **post-login** program. It
cannot bypass syslogon; kconfig still selects a shell for the next login.
MSh is the default.

## Scripts

    msh /root/test.msh
    ./test.msh
    msh -c "echo Hello; pwd"

Example test.msh:

    # MultiShell script
    echo Starting
    cd /bin
    pwd
    ls
    true && echo OK
    false || echo Fallback
    exit 0

Scripts run with the existing MSh parser: sequential lines, comments,
quotes, wildcard matching, redirection, semicolons, && and ||.
A script invoked as a command runs in a child MSh; its cd does not change
the parent shell. Exit status is propagated. Login scripts execute within
the login MSh, first /etc/profile.msh, then the account's home/login.msh.
Missing optional login scripts are ignored. Batch mode does not write
interactive history. Limits: 191 characters per line, existing token limits;
positional arguments, variables, functions, loops and pipelines are not
implemented by this change.

## Smoke test

    git pull origin main
    make clean
    make all
    make run-img-32

Log in as guest, check whoami/id, logout, log in as root, add an account.
Press Ctrl-C at the login prompt and verify Logon returns.
Log in and run the test script above. If COM1 is connected, log in as a
different account there, confirm independent sessions, then exit one.
The QEMU default is unchanged (no -serial stdio); an explicit QEMU serial
backend is needed to interact with COM1 on the host.

On ISO builds run make run-32 and make run-64. This is a source-level
implementation; the smoke tests require actual builds and QEMU.

## Console appearance

Logon appends to the existing KLOG output rather than clearing the screen,
including when restarted after logout or Ctrl-C. MSh prints the welcome message
after login, displays /etc/motd directly, runs the login scripts, then displays
the prompt. The device name defaults to system1 and is configured in
/etc/hostname. Set prompt_device=tty in /etc/msh.cfg to display tty1 or ttyS0
instead. With the default cwd prompt mode, home is ~/ and home subdirectories
are ~/name, while other directories retain their absolute paths.

    root@system1: ~/ >
    root@system1: /bin >
    guest@system1: ~/ >
