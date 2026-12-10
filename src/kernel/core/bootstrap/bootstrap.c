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
#include "account_core.h"
#include "group_core.h"
#include "process_core.h"
#include "interrupts.h"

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



/* PID 1 remains the supervisor. Logon exit/crash/Ctrl-C never drops to KSh. */
static int session_alive(uint32_t pid) {
    uint32_t i;
    if (!pid) return 0;
    for (i = 1u; i < PROCESS_MAX; ++i) {
        process_t* p = process_core_at(i);
        if (p && p->pid == pid && p->state != PROCESS_STATE_UNUSED &&
            p->state != PROCESS_STATE_ZOMBIE) return 1;
    }
    return 0;
}
/* Report a serial session failure only on COM1, never over the VGA prompt.
 * One message per distinct error; retries continue without flooding either TTY. */
static void serial_logon_error(int rc) {
    const char* msg = "\nSystem/1: ttyS0 logon failed (errno ";
    char digits[12];
    uint32_t n=0u, err=(uint32_t)(-rc);
    while (*msg) smod_serial_write(*msg++);
    do { digits[n++]=(char)('0'+err%10u); err/=10u; } while(err);
    while(n) smod_serial_write(digits[--n]);
    msg="); retrying\n";
    while(*msg) smod_serial_write(*msg++);
}
int bootstrap_start_shell(void) {
    uint32_t local = 0u, serial = 0u;
    uint64_t retry_local = 0u, retry_serial = 0u;
    char* args[] = {"/bin/syslogon.prg", 0};
    char* local_env[] = {"TTY=tty1", 0};
    char* serial_env[] = {"TTY=ttyS0", 0};
    int rc, serial_error=0, local_error=0;
    account_core_init();
    group_core_init();
    fs_core_perm_init();
    klog_info("bootstrap", "System/1 Logon supervisor started");
    display_end_boot_mirror();
    tty_set_color(TTY_WHITE);
    for (;;) {
        uint64_t now = timer_ticks_get();
        if (devfs_lookup("tty1") >= 0 && !session_alive(local) && now >= retry_local) {
            rc = usermode_spawn("/bin/syslogon.prg", args, local_env, 0);
            local = rc > 0 ? (uint32_t)rc : 0u;
            retry_local = now + 100u;
            if (rc < 0 && rc != local_error) klog_info("bootstrap", "Local logon failed; retrying");
            local_error = rc < 0 ? rc : 0;
        }
        if (smod_serial_rx_available() && devfs_lookup("ttyS0") >= 0 &&
            !session_alive(serial) && now >= retry_serial) {
            rc = usermode_spawn("/bin/syslogon.prg", args, serial_env, "/dev/ttyS0");
            serial = rc > 0 ? (uint32_t)rc : 0u;
            retry_serial = now + 100u;
            if (rc < 0 && rc != serial_error) serial_logon_error(rc);
            serial_error = rc < 0 ? rc : 0;
        }
        usermode_pause();
    }
}
