#include "bootstrap.h"

#include "fs_core.h"
#include "devfs.h"
#include "klog.h"
#include "module.h"
#include "posix.h"
#include "process.h"
#include "syscall.h"
#include "tty.h"
#include "display.h"
#include "usermode.h"

int bootstrap_init(uint32_t boot_magic, uint32_t boot_info_ptr) {
    (void)boot_magic;
    (void)boot_info_ptr;
    process_init();
    klog_info("system", "Copyright (c) 2026 Adam Cir (Adava), Adava Software, Adava Development.");
    klog_info("bootstrap", "Kernel Bootstrap started");
    devfs_init();
    syscall_init();

    /* VFS smoke test: devfs and procfs are live virtual mounts, not files
     * copied to FAT12/ISO9660. Must work with RAMFS and physical roots.
     */
    {
        fs_stat_t dev, proc;
        uint32_t id, got = 0u, wrote = 0u;
        char zeros[4];
        char info[48];
        if (fs_core_stat("/dev", &dev) == FS_OK &&
            fs_core_stat("/proc", &proc) == FS_OK &&
            (dev.mode & FS_MODE_DIR) != 0u &&
            (proc.mode & FS_MODE_DIR) != 0u &&
            fs_core_open("/dev/zero", FS_O_RDONLY, &id) == FS_OK &&
            fs_core_read(id, 0u, zeros, sizeof(zeros), &got) == FS_OK &&
            got == sizeof(zeros) &&
            zeros[0] == 0 && zeros[1] == 0 &&
            zeros[2] == 0 && zeros[3] == 0 &&
            fs_core_open("/proc/version", FS_O_RDONLY, &id) == FS_OK &&
            fs_core_read(id, 0u, info, sizeof(info), &got) == FS_OK &&
            got > 0u &&
            fs_core_open("/dev/null", FS_O_WRONLY, &id) == FS_OK &&
            fs_core_write(id, 0u, "ok", 2u, &wrote) == FS_OK &&
            wrote == 2u &&
            (devfs_lookup("tty") < 0 ||
             (fs_core_open("/dev/tty", FS_O_WRONLY, &id) == FS_OK &&
              fs_core_write(id, 0u, "", 0u, &wrote) == FS_OK && wrote == 0u)) &&
            fs_core_open("/dev/kmsg", FS_O_WRONLY, &id) == FS_OK &&
            fs_core_write(id, 0u, "devfs write verified", 20u, &wrote) == FS_OK &&
            wrote == 20u) {
            klog_info("vfs", "/dev and /proc live");
        } else {
            klog_info("vfs", "Pseudo filesystem check failed");
        }
    }
    return 0;
}


static void bootstrap_copy_string(char* dst, uint32_t cap, const char* src) {
    uint32_t i = 0u;
    if (dst == 0 || cap == 0u) return;
    while (src != 0 && src[i] != '\0' && i + 1u < cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static int bootstrap_load_shell_path(char* out, uint32_t cap) {
    char cfg[256];
    uint32_t size = 0u;
    uint32_t i = 0u;
    int serial = 0;
    const char* fallback = "/bin/sh.prg";

    bootstrap_copy_string(out, cap, fallback);

    if (fs_core_read_file("/etc/kernel.cfg", cfg, sizeof(cfg) - 1u, &size) != FS_OK) {
        klog_info("bootstrap", "Configuration unavailable; using defaults");
        return 0;
    }
    cfg[size] = '\0';

    while (i < size) {
        uint32_t start = i;
        uint32_t end;
        while (i < size && cfg[i] != '\n' && cfg[i] != '\r') ++i;
        end = i;
        while (i < size && (cfg[i] == '\n' || cfg[i] == '\r')) ++i;

        if (end > start + 6u &&
            cfg[start] == 's' && cfg[start + 1u] == 'h' &&
            cfg[start + 2u] == 'e' && cfg[start + 3u] == 'l' &&
            cfg[start + 4u] == 'l' && cfg[start + 5u] == '=') {
            uint32_t p = 0u;
            uint32_t j = start + 6u;
            while (j < end && p + 1u < cap) out[p++] = cfg[j++];
            out[p] = '\0';
            if (p == 0u) bootstrap_copy_string(out, cap, fallback);
        }
#if defined(SYSTEM1_FLOPPY_BOOT)
        if (end - start == 13u &&
            cfg[start] == 'c' && cfg[start + 1u] == 'o' &&
            cfg[start + 2u] == 'n' && cfg[start + 3u] == 's' &&
            cfg[start + 4u] == 'o' && cfg[start + 5u] == 'l' &&
            cfg[start + 6u] == 'e' && cfg[start + 7u] == '=' &&
            cfg[start + 8u] == 't' && cfg[start + 9u] == 't' &&
            cfg[start + 10u] == 'y' && cfg[start + 11u] == 'S' &&
            cfg[start + 12u] == '0') serial = 1;
#endif
    }
    return serial;
}

#if defined(SYSTEM1_FLOPPY_BOOT)
/* Preserve recovery console descriptors; redirect only the synchronous shell
 * and its descendants. No second process is claimed in the 1 MiB profile. */
static int bootstrap_serial_shell(const char* path, char* argv[], int* status) {
    int saved[3] = {-1, -1, -1};
    int i, fd = -1, success = 0;
    char* env[] = {"TTY=ttyS0", 0};
    if (!smod_serial_rx_available()) return 0;
    for (i = 0; i < 3; ++i) {
        saved[i] = posix_dup(i);
        if (saved[i] < 0) goto restore;
    }
    fd = posix_open("/dev/ttyS0", FS_O_RDWR);
    if (fd < 0) goto restore;
    for (i = 0; i < 3; ++i)
        if (posix_dup2(fd, i) < 0) goto restore;
    klog_info("bootstrap", "MSh on ttyS0; VGA recovery console after exit");
    (void)posix_write(1, "System/1 serial console\n", 24u);
    *status = posix_execve(path, argv, env);
    success = *status >= 0;
restore:
    for (i = 0; i < 3; ++i) {
        if (saved[i] >= 0) {
            (void)posix_dup2(saved[i], i);
            (void)posix_close(saved[i]);
        }
    }
    if (fd >= 0) (void)posix_close(fd);
    return success;
}
#endif

int bootstrap_start_shell(void) {
    char shell_path[FS_PATH_CAP];
    char* argv[2];
    int rc;
    int serial;

    klog_info("bootstrap", "Reading /etc/kernel.cfg");
    serial = bootstrap_load_shell_path(shell_path, FS_PATH_CAP);
    display_end_boot_mirror();
    argv[0] = shell_path;
    argv[1] = 0;

    klog_info("bootstrap", "Starting configured userspace shell");
    /* Boot diagnostics use colors; normal userspace starts with white text. */
    tty_set_color(TTY_WHITE);
#if defined(SYSTEM1_FLOPPY_BOOT)
    if (serial) {
        if (bootstrap_serial_shell(shell_path, argv, &rc)) {
            klog_info("bootstrap", "Serial shell exited; using Kernel Shell");
            return rc;
        }
        klog_info("bootstrap", "Serial shell unavailable; using tty1");
    }
#else
    (void)serial;
    if (devfs_lookup("tty1") >= 0 && smod_serial_rx_available()) {
        char* serial_env[] = {"TTY=ttyS0", 0};
        int serial_pid = usermode_spawn(shell_path, argv, serial_env, "/dev/ttyS0");
        if (serial_pid < 0) klog_info("bootstrap", "Serial shell unavailable");
        else klog_info("bootstrap", "Independent COM1 shell scheduled");
    }
#endif
    rc = posix_execve(shell_path, argv, 0);
    if (rc < 0) {
        tty_puts("bootstrap: shell exec failure errno=");
        tty_hex_u32((uint32_t)(-rc));
        tty_putc('\n');
    }
    if (rc < 0) {
        klog_info("bootstrap", "Userspace shell unavailable; using Kernel Shell");
    } else {
        klog_info("bootstrap", "Userspace shell exited; using Kernel Shell");
    }
    return rc;
}
