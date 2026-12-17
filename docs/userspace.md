# System/1 userspace

System/1 follows UNIX/POSIX concepts where they are useful, while keeping its
own executable format and ABI.

## Filesystem layout

The current system images use:

```text
/
├── bin/        executable user programs
├── boot/       kernel and boot files
└── root/       persistent root-user files
```

The standard installed userspace comes from System Multi Utils (SMU).
Programs under `examples/` are optional examples and are not part of the
normal build or boot images.

## Process model

All three boot profiles execute architecture-native SPRG programs in Ring 3. The scheduler preempts user tasks, with independent physical memory backing and task contexts. `execve` remains synchronous; `task_spawn` and SMU `spawn` start asynchronous tasks. See [scheduler](scheduler.md) and [Logon](logon.md) for session supervision, identities and permissions.

## i386 userspace memory

```text
0x00060000 .. 0x0006FFFF   program image
0x00070000 .. 0x0007FFFF   user stack
```

This is the historical SPRG image/stack layout; the current scheduler uses a larger remapped task window. The standard floppy profile requires more than 1 MiB for userspace. See [scheduler](scheduler.md).
Only those pages are user-accessible; kernel pages stay supervisor-only.

## i386 syscall ABI

Userspace enters the kernel with `int 0x80`:

```text
EAX = syscall number
EBX = argument 0
ECX = argument 1
EDX = argument 2
ESI = argument 3
EAX = return value
```

Current System/1 syscall numbers:

```text
0   read
1   write
2   open
3   close
8   lseek
9   stat
10  getcwd
11  chdir
12  mkdir
13  unlink
16  ioctl
59  execve
88  reboot
60  _exit
```

These resemble common UNIX/Linux numbering where practical, but they are
System/1 ABI values rather than a Linux binary-compatibility promise.

## Running userspace

On i386 CD or floppy, normal SMU programs run from MultiShell:

```text
/ > echo Hello from System/1
Hello from System/1

/ > adatext /root/notes.txt
[AdaText fullscreen editor]
```

These programs execute in ring 3, use the System/1 syscall ABI, and return
through POSIX `_exit()`.

## x86-64

The x86-64 target uses native long-mode ring 3 with 64-bit argc/argv/envp stack entries and a 16-byte aligned initial stack. SPRG v1 retains its low-address slots and 64 KiB file limit. The int 0x80 syscall ABI uses EAX/EBX/ECX/EDX/ESI, so pointers must remain below 4 GiB. SMU is built separately for each architecture; the native x86-64 loader rejects i386 images.


## Shell configuration

System/1 uses `/etc/kernel.cfg` to select the post-login shell. PID 1 starts Logon first; normal session failure does not automatically enter Kernel Shell.

```text
/etc/kernel.cfg   kernel boot/userspace-shell selection
/etc/shells       valid userspace shells
/etc/msh.cfg      MultiShell behavior
```

Default `/etc/kernel.cfg`:

```text
version=1
shell=/bin/sh.prg
shells=/etc/shells
fallback=kernel
```

Default `/etc/shells`:

```text
/bin/sh.prg
/bin/msh.prg
```

`/bin/sh.prg` is a System/1 VFS symlink to `/bin/msh.prg`.

Default MultiShell configuration:

```text
version=1
path=/bin
prompt_mode=cwd
prompt_text=msh
prompt_suffix= > 
banner=1
```

With `prompt_mode=cwd`, MultiShell displays the current directory, for
example `/ > ` and `/bin > `. Set `prompt_mode=name` to use
`prompt_text` instead.

Running `kconfig` without arguments opens a small interactive kernel
configurator. `kconfig shell` opens the shell selector based on
`/etc/shells`; `kconfig shell /bin/name.prg` selects a shell directly.

The i386 syscall entry deliberately re-enables hardware interrupts after the
syscall register frame is saved. This is required for blocking TTY reads:
canonical stdin sleeps until keyboard IRQs provide a completed line.


## MultiShell MOTD and history

MultiShell reads its runtime settings from `/etc/msh.cfg`. The default
configuration includes:

```text
motd=/etc/motd
history_file=/root/history
history_max_bytes=3072
```

At startup MSh displays the MOTD by executing the normal userspace command
`/bin/cat.prg /etc/motd`. The System/1 ASCII logo therefore belongs to the
filesystem rather than the kernel image.

Every non-empty interactive command is appended to the configured history
file. `history.prg` reads the same `history_file` setting; `history -c`
truncates it. The default filename deliberately remains FAT12 8.3 compatible.
The history size is bounded below the current FAT12 4 KiB file-write limit.

## TTY ioctl

Userspace may control terminal presentation through `ioctl()`. The first
System/1-specific TTY request is `TIOCSCOLOR`.

For the standard terminal convention, the kernel FD layer automatically
renders writes to `STDERR_FILENO` (fd 2) in red when fd 2 is a TTY. Normal
TTY output is white, and the terminal is restored to white after every stderr
write. If stderr is redirected to a regular file, no color handling occurs.

## Kernel log timestamps

Kernel log records use a monotonic timestamp derived from the 100 Hz PIT,
formatted as elapsed seconds and centiseconds from boot. This intentionally
does not depend on an RTC and is suitable for all current System/1 targets.
The normal log form is:

```text
[0.42] INFO  bootstrap: Physical filesystem mounted as root
```

The System/1 logo is no longer compiled into klog; it lives in
`/etc/motd`.


## MultiShell interactive editor and syntax

MSh owns its interactive line editor in userspace. The kernel exposes raw TTY
key events and line redraw primitives through TTY ioctl requests while normal
`read(STDIN_FILENO, ...)` remains canonical for ordinary programs.

Interactive editing includes:

- Up/Down persistent history navigation.
- Left/Right cursor movement.
- Insert/Delete and Backspace editing.
- Tab completion for commands in `/bin`, builtins, and filesystem paths.

The parser currently supports:

```text
*       wildcard matching zero or more characters
?       wildcard matching one character
'...'   literal quoted text
"..."   quoted text
\       escape next character
#       comment when starting a token
;       unconditional command separator
&&      run next command only after success
||      run next command only after failure
```

Globbing expands the final path component against directory entries. Hidden
names are not matched by `*` or `?` unless the pattern itself begins with
a dot.

File-descriptor redirection is implemented with `open`, `dup` and `dup2`: `<`, `>`, `>>`, `2>` and `2>>`. Pipelines remain unsupported. MSh supports `.msh` scripts and `msh -c`; see [Logon and scripts](logon.md).

## Reboot and shutdown

`/bin/reboot.prg` and `/bin/shutdown.prg` are normal userspace programs.
They use the System/1 reboot syscall rather than depending on Kernel Shell
builtins.


Raw interactive MSh editing uses these System/1 TTY ioctl requests:

```text
TIOCSCOLOR      set VGA/TTY foreground color
TIOCGETKEY      block for one raw keyboard event
TIOCLINEBEGIN   mark the start position of an editable line
TIOCLINEREDRAW  redraw an editable userspace line and place its cursor
```


## Streaming SPRG loader

SPRG validation/loading no longer copies the complete program file into a
fixed kernel buffer. The loader reads the 28-byte header and program headers
by offset, then streams loadable segment data in 512-byte chunks directly
from the active filesystem into the target userspace range.

The file-size ceiling is now 64 KiB without reserving a 64 KiB kernel BSS
buffer. The architecture-specific userspace memory slot remains the final
authority for whether an image actually fits in memory.


## Additional POSIX compatibility

The userspace wrappers now follow the conventional POSIX error contract:
public functions such as `open()`, `read()`, `write()`, `stat()` and
`dup2()` return `-1` on failure and set the process-local userspace
`errno`. The low-level `system1_syscall()` interface still exposes raw
negative kernel error codes.

The common userspace library provides:

```text
errno
strerror()
perror()
fstat()
dup()
dup2()
isatty()
access()
getpid()
getppid()
nanosleep()
sleep()
usleep()
```

File descriptors now refer to shared open-file descriptions. Duplicated
descriptors therefore share the same file offset, and spawned userspace
programs inherit the parent's open descriptors. This is required for future
shell redirection and pipe support.

`STDERR_FILENO` is descriptor 2 and is independent from stdout. It can be
closed or redirected with `dup2()`. When fd 2 targets a TTY, the kernel
prints it in red and immediately restores white afterwards. When fd 2 targets
a regular file, the bytes are written normally without terminal coloring.

TTY descriptors report `S_IFCHR` through `fstat()`.

System/1 now implements restricted owner/group/other rwx permissions and account-based access checks. Metadata is path-based and bounded; see [Logon and permissions](logon.md) for the exact policy and limitations.

The additional syscall numbers are currently:

```text
5    fstat
21   access
32   dup
33   dup2
35   nanosleep
39   getpid
89   isatty
110  getppid
```


## System Multi Utils (SMU)

The standard System/1 userland utilities are maintained as **System Multi
Utils (SMU)**.

SMU is a source/package identity, not a BusyBox-style multicall executable.
Each command stays an independent SPRG program in `/bin`. The source tree is
organized by responsibility:

```text
src/userland/smu/
├── common/
├── shell/      MultiShell (MSh)
├── fs/
├── core/
└── system/
```

This preserves the UNIX-style one-program-per-executable model while keeping
the base shell and utilities as one maintained System/1 component.


## AdaText

AdaText 0.2 is the standard fullscreen editor in System Multi Utils, installed
as `/bin/adatext.prg`. Run `adatext [file]` to edit directly in an 80-by-25
window. It supports the VGA console and the independent ANSI/UTF-8 COM1 login.
The viewport follows the cursor vertically and horizontally. The editor keeps
line numbers, a modified indicator, byte count and insert/overwrite mode visible.

| Key | Action |
| --- | --- |
| Arrows, Home, End, PgUp, PgDn | Move and scroll |
| Backspace, Delete, Insert | Delete or toggle overwrite |
| Ctrl-S / F2 | Save |
| Ctrl-O | Write file under another name |
| Ctrl-W / Ctrl-F, F3 | Find text, find next |
| Ctrl-T / F4 | Insert a CP437 symbol from a graphical palette |
| Ctrl-G / F1 | Help |
| Ctrl-L | Redraw |
| Ctrl-X / F10 | Quit, with confirmation for unsaved changes |

AdaText keeps a 4096-byte document buffer to accommodate the existing writable
floppy FAT12 profile. Files are stored as bytes; the screen uses CP437 glyphs
and the serial driver translates them to UTF-8. Saving requires a writable
filesystem. Legacy line editing is available with `adatext --line [file]` and
is used when input/output cannot provide the fullscreen interface.

## Native text windows (scurses)

Applications can link the small `libscurses.a` archive built for each userspace
architecture under `src/userland/build/i386` or `src/userland/build/x86_64`.
Include `system1/scurses.h`. The library maintains a shared virtual text screen;
windows are clipped rectangles, and later drawing overlays earlier drawing.
It refreshes only changed rows, with separate foreground/background attributes
and a hardware or ANSI cursor. `sc_box` supports single and double CP437 borders.

```c
#include "system1/scurses.h"
int main(void) {
    if (sc_init(0, 1) < 0) return 1;
    sc_window_t window = sc_window(5, 15, 8, 50);
    uint8_t attr = SC_ATTR(TTY_COLOR_WHITE, TTY_COLOR_BLUE);
    sc_fill(&window, ' ', attr);
    sc_box(&window, SC_BOX_DOUBLE, attr);
    sc_text(&window, 2, 2, "Hello from System/1", attr);
    sc_hide_cursor();
    sc_refresh();
    sc_getch();
    sc_end();
    return 0;
}
```

Use the normal SPRG linker and runtime objects along with the archive. `sc_init`
accepts input/output terminal descriptors from the same terminal backend;
`sc_getch` provides the `TTY_KEY_*` events. `sc_end` restores normal terminal
colors/cursor and clears the screen. `sc_invalidate` requests a full redraw.

The native `TIOCSCREENINFO` request reports VGA or ANSI screen capability.
`TIOCDRAWFRAME` consumes a pinned `system1_tty_frame` containing CP437 cells,
a 25-bit dirty-row mask and a cursor index (or `TTY_CURSOR_HIDDEN`). Each cell
uses eight glyph bits, four foreground bits and three background bits.
The VGA SMOD renders cells directly to display memory; the serial backend emits
ANSI positioning/colors and Unicode equivalents. Display ABI 2 adds the optional
frame callback while the kernel continues to accept ABI 1 stream-only modules.


## Terminal clear and sync

`TIOCCLEAR` clears a TTY and restores the default white foreground color.
SMU `clear.prg` uses this request instead of assuming an ANSI terminal.

System/1 also exposes `sync()`. Current storage backends are synchronous:
FAT12 commits each mutation immediately, RAMFS has no backing store, and
ISO9660 is read-only. The syscall is kept as the stable POSIX-facing API for
future writeback caches.

## Device filesystem (DevFS)

`/dev` is a virtual directory backed by a kernel device registry, not by placeholder files on disk. A device is registered with its read/write/size operations; unsupported access fails. Driver-backed devices are registered after boot hardware initialization, only when their backend is available.

- `null`, `zero`: software devices (read/write).
- `kmsg`: write messages to the actual kernel logger (write only).
- `tty`, `console`: active terminal (read requires keyboard input; write routes to the local display after boot).
- `vga0`: direct text output to the registered display driver (write only).
- `tty1`: local VGA/PS/2 terminal.
- `ttyS0`: separate COM1 terminal, 38400 baud 8N1, nonblocking byte receive and transmit.
- `kbd0`: queued input key codes as bytes (read only; zero bytes if no event).
- `rtc0`: date/time from a working RTC driver, as YYYY-MM-DD HH:MM:SS followed by newline (read only).
- `fd0` or `ram0`: the existing boot-media block backend (read only, including unaligned byte reads). GRUB's memory-backed ISO is not a physical CD drive. Raw writes are disabled to protect the mounted filesystem.

For example: `ls /dev`, `write /dev/vga0 Hello`, `write /dev/kmsg Test`, `cat /dev/rtc0`. Driver registration is not a general PCI/USB hardware scan. Other devices can use the internal `devfs_register()` API; SMOD ABI v4 adds UART receive; rebuild every module.

### Separate terminals

Boot diagnostics stay on the local VGA console (tty1). The independent COM1 session (ttyS0) begins with Logon, without kernel boot messages. COM1 is not an alias of the local terminal. Its input, output, ANSI line editing and terminal ioctls are separate; an application may open ttyS0 and bind its descriptors to that endpoint. The UART is polled, not interrupt buffered. PID 1 now starts and supervises independent Logon sessions on both available terminals. Each session has its own task context and identity. See [scheduler](scheduler.md) and [Logon](logon.md).
