#include "bootstrap.h"

#include "fs_core.h"
#include "devfs.h"
#include "block_core.h"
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
    klog_info("bootstrap", "Initializing process table (PID 0 kernel context)");
    process_init();
    klog_info("system", "Copyright (c) 2026 Adam Cir (Adava), Adava Software, Adava Development.");
    klog_info("bootstrap", "Kernel Bootstrap started");
    /* ATA modules are loaded before bootstrap; inspect fixed disks once. */
    char disk_name[] = "ata0";
    for (unsigned i = 0u; i < 4u; ++i) {
        disk_name[3] = (char)('0' + i);
        if (block_core_find_device(disk_name)) (void)block_core_scan_mbr(disk_name);
    }
    klog_info("bootstrap", "Registering device filesystem");
    devfs_init();
    klog_info("bootstrap", "Installing syscall interface");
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



/* PID 0 remains the idle kernel context. Never grant a root shell merely
 * because a userspace binary has crashed or disappeared. */
static void init_path(char* out) {
    char cfg[512]; uint32_t n=0,i=0,j;
    const char* def="/sbin/init.prg";
    for(j=0;def[j];++j)out[j]=def[j];
    out[j]=0;
    if(fs_core_read_file("/etc/kernel.cfg",cfg,sizeof(cfg)-1,&n)!=FS_OK)return;
    cfg[n]=0;
    while(i<n) {
        uint32_t a=i;
        while(i<n&&cfg[i]!='\n'&&cfg[i]!='\r')++i;
        if(i-a>5 && cfg[a]=='i'&&cfg[a+1]=='n'&&cfg[a+2]=='i'&&cfg[a+3]=='t'&&cfg[a+4]=='=' && i-a-5<FS_PATH_CAP){
            for(j=0;j<i-a-5;++j)out[j]=cfg[a+5+j];
            out[j]=0;return;
        }
        while(i<n&&(cfg[i]=='\n'||cfg[i]=='\r'))++i;
    }
}
int bootstrap_start_shell(void) {
    char path[FS_PATH_CAP]; int rc;
    klog_info("bootstrap", "Loading user accounts, groups and permissions");
    account_core_init();
    group_core_init();
    fs_core_perm_init();
    klog_info("bootstrap", "Reading init target from /etc/kernel.cfg");
    init_path(path);
    klog_info("init", path);
    if(path[0]=='/') {
        klog_info("init", "Opening SPRG and creating PID 1");
        rc=usermode_start_init(path);
        if(rc==1) {
            klog_info("bootstrap","System Init started (PID 1)");
            klog_info("scheduler", "PID 1 runnable; PID 0 entering scheduler idle loop");
            for(;;)usermode_pause();
        }
        klog_status("init", "PID 1 launch failed, return code", rc);
    }
    klog_info("bootstrap","No init; kernel-only mode");
    if(account_core_has_password("root")==0) {
        klog_info("bootstrap","Entering Kernel Shell (passwordless root)");
        return 0;
    }
    klog_info("bootstrap", "Recovery shell denied: root authentication required; idling");
    for(;;)usermode_pause();
}
