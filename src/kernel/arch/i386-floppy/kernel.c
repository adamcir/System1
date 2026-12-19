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
#include "floppy_controller.h"
#include "usermode.h"
#include "fs_core.h"

#define FLOPPY_MAGIC 0x53314D47u

void kmain_floppy_i386(uint32_t magic, uint32_t boot_info_ptr) {
    floppy_controller_platform_init();
    platform_early_init();
    if (paging_init(magic, boot_info_ptr) != 0) {
        panic("Paging_init failed");
    }
    (void)smod_boot_early_init(magic, boot_info_ptr);
    klog_info("paging", "Initialized");
    klog_info("boot", "Initializing physical page allocator and memory manager");

    if (mm_init(magic, boot_info_ptr) != 0) {
        panic("MM_init failed");
    }
    klog_info("mm", "Initialized");

    /* The FDC's bounded delays use the PIT even with IF cleared.
     * Configure it before the very first streaming FAT access. */
    klog_info("irq", "Initializing IRQ controller");
    irq_chip_platform_init();
    klog_info("irq", "Installing interrupt handlers and timer");
    interrupts_init();

    /* Mount boot media and finish module discovery before kernel bootstrap. */
    klog_info("boot", "Initializing RAMFS and boot-media context");
    fs_core_set_boot_context(magic, boot_info_ptr);
    if (fs_core_init_ramfs() != FS_OK) panic("RAMFS initialization failed");
    {
        klog_info("boot", "Mounting physical boot filesystem");
        int rc = fs_core_mount_boot_media();
        if (rc == FS_OK) {
            klog_info("smod", "Discovering remaining boot driver modules");
            (void)smod_boot_load_all(magic);
            klog_info("boot", "Physical filesystem mounted as root");
        }
        else klog_status("boot", "RAM-only mode: boot mount failed, FS status", rc);
    }

    klog_info("usermode", "Creating Ring 3 GDT/TSS and scheduler context");
    if (usermode_init() != 0) {
        panic("Usermode_init failed");
    }
    klog_info("usermode", "Initialized");

    klog_info("input", "Initializing keyboard input and registering IRQ1");
    input_init();
    irq_register_handler(1, input_irq_handler);
    klog_info("irq", "Enabling CPU interrupts");
    interrupts_enable();
    if (magic != FLOPPY_MAGIC) {
        klog_info("boot - fatal", "Bad boot magic");
        for (;;) {
            __asm__ volatile ("cli; hlt");
        }
    }

    klog_info("boot", "System/1 boot via SLB floppy loader");
    if (bootstrap_init(magic, boot_info_ptr) != 0) {
        panic("Bootstrap failed");
    }
    (void)bootstrap_start_shell();
    shell_run();
    panic("Kernel loop ended!");
}
