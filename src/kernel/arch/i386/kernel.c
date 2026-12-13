#include "types.h"
#include "klog.h"
#include "interrupts.h"
#include "irq_chip.h"
#include "input.h"
#include "shell.h"
#include "tty.h"
#include "display.h"
#include "platform.h"
#include "paging.h"
#include "mm.h"
#include "bootstrap.h"
#include "module.h"
#include "usermode.h"
#include "fs_core.h"

void kmain_i386(uint32_t magic, uint32_t info) {
    platform_early_init();

    if (paging_init(magic, info) != 0) {
        panic("Paging_init failed");
    }
    (void)smod_boot_early_init(magic, info);
    /* SMOD display activation initializes VGA; do not clear its boot log. */
    klog_info("paging", "Initialized");

    if (mm_init(magic, info) != 0) {
        panic("MM_init failed");
    }
    klog_info("mm", "Initialized");

    /* Mount boot media and finish module discovery before kernel bootstrap. */
    fs_core_set_boot_context(magic, info);
    if (fs_core_init_ramfs() != FS_OK) panic("RAMFS initialization failed");
    {
        int rc = fs_core_mount_boot_media();
        if (rc == FS_OK) klog_info("boot", "Physical filesystem mounted as root");
        else klog_info("boot", "RAM-only mode");
    }
    (void)smod_boot_load_all(magic);

    if (usermode_init() != 0) {
        panic("Usermode_init failed");
    }
    klog_info("usermode", "Initialized");

    irq_chip_platform_init();
    interrupts_init();
    input_init();
    irq_register_handler(1, input_irq_handler);
    interrupts_enable();
    klog_info("boot", "System/1 boot via Multiboot2 (SLB compatible)");
    if (bootstrap_init(magic, info) != 0) {
        panic("Bootstrap failed");
    }
    (void)bootstrap_start_shell();
    shell_run();
    panic("Kernel loop ended!");
}
