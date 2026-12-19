#include "usermode.h"
#include "usermode_core.h"
#include "paging.h"
#include "posix_errno.h"
#include "process_core.h"
#include "scheduler_policy.h"
#include "sprg.h"
#include "types.h"
#include "klog.h"
#include "interrupts.h"
#include "platform.h"
#include "posix.h"
#include "fs_core.h"
#include "mm_core.h"
#include "user_vm_core.h"
#include "input.h"
#include "tty.h"
#include "module.h"

/* Protected-mode i386 SPRG v1 userspace. */
#define GDT_KERNEL_CODE 0x08u
#define GDT_KERNEL_DATA 0x10u
#define GDT_USER_CODE 0x1Bu
#define GDT_USER_DATA 0x23u
#define GDT_TSS 0x28u
#define USERMODE_KERNEL_STACK_SIZE 16384u
#define TASK_USER_BASE 0x60000u
#define TASK_USER_END  0x9f000u
#define TASK_USER_SIZE (TASK_USER_END - TASK_USER_BASE)
#define USERMODE_ARG_MAX 16u
#define USERMODE_ENV_MAX 8u
#define USERMODE_STRING_MAX 128u

typedef struct __attribute__((packed)) {
    uint16_t limit_low;
    uint16_t base_low;
    uint8_t base_mid;
    uint8_t access;
    uint8_t granularity;
    uint8_t base_high;
} gdt_entry_t;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint32_t base;
} gdt_ptr_t;

typedef struct __attribute__((packed)) {
    uint32_t prev_tss;
    uint32_t esp0;
    uint32_t ss0;
    uint32_t esp1;
    uint32_t ss1;
    uint32_t esp2;
    uint32_t ss2;
    uint32_t cr3;
    uint32_t eip;
    uint32_t eflags;
    uint32_t eax;
    uint32_t ecx;
    uint32_t edx;
    uint32_t ebx;
    uint32_t esp;
    uint32_t ebp;
    uint32_t esi;
    uint32_t edi;
    uint32_t es;
    uint32_t cs;
    uint32_t ss;
    uint32_t ds;
    uint32_t fs;
    uint32_t gs;
    uint32_t ldt;
    uint16_t trap;
    uint16_t iomap_base;
} tss32_t;

extern void usermode_i386_load_gdt(const gdt_ptr_t* ptr);
extern void usermode_i386_load_tss(uint32_t selector);
extern void usermode_i386_enter(uintptr_t entry, uintptr_t user_stack) __attribute__((noreturn));
extern void usermode_context_switch(uintptr_t* old_rsp, uintptr_t new_rsp, void* old_fx, const void* new_fx);
extern void paging_task_map(uintptr_t backing);

typedef struct {
    process_t* proc;
    uintptr_t rsp, backing, stack;
    user_vm_t* vm;
    uint64_t wake;
    uint32_t wait_pid, foreground_job;
    uint8_t raw_interrupt;
    int wait_status;
    int32_t credit;
    uint8_t detached;
    uint8_t fx[512] __attribute__((aligned(16)));
} task_t;

static gdt_entry_t g_usermode_gdt[6];
static gdt_ptr_t g_usermode_gdt_ptr;
static tss32_t g_usermode_tss;
/* PID 1 uses the boot entry stack and never enters userspace. */
static uint8_t boot_kernel_stack[4096] __attribute__((aligned(16)));
static uint8_t g_initial_fx[512] __attribute__((aligned(16)));
static task_t tasks[PROCESS_MAX];
static task_t* running;
static uint32_t quantum;

static uint32_t irq_save(void) {
    uint32_t flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}
static void irq_restore(uint32_t flags) {
    if (flags & 0x200u) __asm__ volatile ("sti" : : : "memory");
}
static void idle_locked(void) {
    process_t* p = process_core_current();
    p->state = PROCESS_STATE_BLOCKED; /* idle time is not charged to PID 1 */
    __asm__ volatile ("sti; hlt; cli" : : : "memory");
    p->state = PROCESS_STATE_RUNNING;
}
static uintptr_t task_memory(task_t* t) {
    return t->vm ? user_vm_space(t->vm) : t->backing;
}

static void task_select_memory(task_t* t) {
    if (t->vm) paging_space_select(user_vm_space(t->vm));
    else {
        paging_space_select(0u);
        paging_task_map(t->backing);
    }
}

static void task_release_memory(task_t* t) {
    if (t->vm) user_vm_destroy(t->vm);
    if (t->backing) mm_core_free_pages((void*)t->backing, TASK_USER_SIZE / 4096u);
}
static void copy_bytes(void* dst, const void* src, uint32_t size) {
    uint32_t i;
    for (i = 0u; i < size; ++i) ((uint8_t*)dst)[i] = ((const uint8_t*)src)[i];
}

static void zero_bytes(void* ptr, uint32_t size) {
    uint8_t* out = (uint8_t*)ptr;
    uint32_t i;
    for (i = 0u; i < size; ++i) out[i] = 0u;
}

static void gdt_set(uint32_t index, uint32_t base, uint32_t limit,
                    uint8_t access, uint8_t granularity) {
    gdt_entry_t* entry = &g_usermode_gdt[index];
    entry->base_low = (uint16_t)(base & 0xFFFFu);
    entry->base_mid = (uint8_t)((base >> 16) & 0xFFu);
    entry->base_high = (uint8_t)((base >> 24) & 0xFFu);
    entry->limit_low = (uint16_t)(limit & 0xFFFFu);
    entry->granularity = (uint8_t)(((limit >> 16) & 0x0Fu) | (granularity & 0xF0u));
    entry->access = access;
}

static int sprg_error_to_posix(int rc) {
    if (rc == SPRG_ERR_IO) return -POSIX_EIO;
    if (rc == SPRG_ERR_NOT_FOUND) return -POSIX_ENOENT;
    if (rc == SPRG_ERR_TOO_LARGE) return -POSIX_ENOSPC;
    if (rc == SPRG_ERR_BAD_MAGIC || rc == SPRG_ERR_BAD_VERSION ||
        rc == SPRG_ERR_BAD_ARCH || rc == SPRG_ERR_BAD_HEADER ||
        rc == SPRG_ERR_UNSUPPORTED) {
        return -POSIX_ENOEXEC;
    }
    return -POSIX_EINVAL;
}

static int image_fits_slot(const sprg_image_t* image, uintptr_t min, uintptr_t max) {
    uint32_t i;
    for (i = 0u; i < image->segment_count; ++i) {
        uint64_t start = image->segments[i].vaddr;
        if (start < min || start > max || image->segments[i].memsz > max - start) {
            return 0;
        }
    }
    return 1;
}

static int copy_stack_string(uintptr_t* sp, uintptr_t stack_min,
                             const char* text, uintptr_t* out_addr) {
    uint32_t len = 0u;
    uint32_t i;
    uintptr_t next;

    if (text == 0) return -POSIX_EINVAL;
    while (text[len] != '\0') {
        if (len + 1u >= USERMODE_STRING_MAX) return -POSIX_E2BIG;
        ++len;
    }
    ++len;

    if (*sp < stack_min + len) return -POSIX_ENOSPC;
    next = *sp - len;
    for (i = 0u; i < len; ++i) {
        ((char*)next)[i] = text[i];
    }

    *sp = next;
    *out_addr = next;
    return 0;
}

static int build_initial_stack(uintptr_t stack_min, uintptr_t stack_top,
                               const char* path,
                               char* const argv[], char* const envp[],
                               uintptr_t* out_sp) {
    uintptr_t sp = stack_top;
    uintptr_t argv_addr[USERMODE_ARG_MAX];
    uintptr_t env_addr[USERMODE_ENV_MAX];
    uint32_t argc = 0u;
    uint32_t envc = 0u;
    uint32_t i;
    int rc;

    if (argv != 0) {
        while (argv[argc] != 0) {
            if (argc >= USERMODE_ARG_MAX) return -POSIX_E2BIG;
            ++argc;
        }
    }
    if (argc == 0u) {
        argc = 1u;
    }

    if (envp != 0) {
        while (envp[envc] != 0) {
            if (envc >= USERMODE_ENV_MAX) return -POSIX_E2BIG;
            ++envc;
        }
    }

    for (i = 0u; i < envc; ++i) {
        rc = copy_stack_string(&sp, stack_min, envp[i], &env_addr[i]);
        if (rc < 0) return rc;
    }

    for (i = 0u; i < argc; ++i) {
        const char* arg = (argv != 0 && argv[0] != 0) ? argv[i] : path;
        rc = copy_stack_string(&sp, stack_min, arg, &argv_addr[i]);
        if (rc < 0) return rc;
    }

    sp &= ~(uintptr_t)3u;

#define PUSH_U32(v) do {     if (sp < stack_min + 4u) return -POSIX_ENOSPC;     sp -= 4u;     *(uint32_t*)sp = (uint32_t)(v); } while (0)

    PUSH_U32(0u);
    for (i = envc; i > 0u; --i) PUSH_U32(env_addr[i - 1u]);
    PUSH_U32(0u);
    for (i = argc; i > 0u; --i) PUSH_U32(argv_addr[i - 1u]);
    PUSH_U32(argc);

#undef PUSH_U32

    *out_sp = sp;
    return 0;
}

int usermode_init(void) {
    uint32_t tss_base = (uint32_t)(uintptr_t)&g_usermode_tss;

    zero_bytes(g_usermode_gdt, (uint32_t)sizeof(g_usermode_gdt));
    zero_bytes(&g_usermode_tss, (uint32_t)sizeof(g_usermode_tss));
    zero_bytes(boot_kernel_stack, sizeof(boot_kernel_stack));

    gdt_set(1u, 0u, 0xFFFFFu, 0x9Au, 0xCFu);
    gdt_set(2u, 0u, 0xFFFFFu, 0x92u, 0xCFu);
    gdt_set(3u, 0u, 0xFFFFFu, 0xFAu, 0xCFu);
    gdt_set(4u, 0u, 0xFFFFFu, 0xF2u, 0xCFu);
    gdt_set(5u, tss_base, (uint32_t)sizeof(g_usermode_tss) - 1u, 0x89u, 0x00u);

    g_usermode_tss.ss0 = GDT_KERNEL_DATA;
    g_usermode_tss.esp0 = (uint32_t)(uintptr_t)
        &boot_kernel_stack[sizeof(boot_kernel_stack)];
    g_usermode_tss.iomap_base = (uint16_t)sizeof(g_usermode_tss);

    g_usermode_gdt_ptr.limit = (uint16_t)(sizeof(g_usermode_gdt) - 1u);
    g_usermode_gdt_ptr.base = (uint32_t)(uintptr_t)&g_usermode_gdt[0];

    usermode_i386_load_gdt(&g_usermode_gdt_ptr);
    usermode_i386_load_tss(GDT_TSS);

    paging_task_map(0u);
    /* 32-bit target preserves legacy x87 state; SMU uses no SSE/MMX. */
    {
        uint32_t cr0;
        __asm__ volatile ("mov %%cr0,%0" : "=r"(cr0));
        cr0 = (cr0 & ~12u) | 2u;
        __asm__ volatile ("mov %0,%%cr0; fninit; fnsave %1; frstor %1" : : "r"(cr0), "m"(g_initial_fx) : "memory");
    }
    running = 0;
    klog_info("scheduler", "Priority scheduler ready (i386, private SPRG windows)");
    return 0;
}


static void scheduler_prepare(void) {
    if (running) return;
    tasks[0].proc = process_core_current();
    tasks[0].stack = (uintptr_t)boot_kernel_stack;
    running = &tasks[0];
}

static task_t* find_task(uint32_t pid) {
    uint32_t i;
    for (i = 0u; i < PROCESS_MAX; ++i)
        if (tasks[i].proc && tasks[i].proc->pid == pid) return &tasks[i];
    return 0;
}

static void reap_task(task_t* t) {
    process_core_reap(t->proc);
    task_release_memory(t);
    mm_core_free_pages((void*)t->stack, USERMODE_KERNEL_STACK_SIZE / 4096u);
    zero_bytes(t, sizeof(*t));
}

static void finish_task(task_t* t, int status, int signal) {
    if (t->proc->pid == 1u) panic("System Init (PID 1) terminated");
    t->wait_status = signal ? signal : ((status & 255) << 8);
    uint32_t i;
    task_t* parent = find_task(t->proc->ppid);
    fd_core_table_destroy(&t->proc->fd_table);
    t->proc->exit_status = status;
    t->proc->state = PROCESS_STATE_ZOMBIE;
    t->wake = 0u;
    t->wait_pid = 0u;
    if (parent && (parent->wait_pid == t->proc->pid || parent->wait_pid == 0xffffffffu))
        parent->proc->state = PROCESS_STATE_RUNNABLE;
    /* On logout or logon failure no process may retain this session's TTY. */
    if (t->proc->logon && t->proc->session == t->proc->pid) {
        for (i = 1u; i < PROCESS_MAX; ++i) {
            task_t* member = &tasks[i];
            if (member == t || !member->proc || member->proc->session != t->proc->session) continue;
            fd_core_table_destroy(&member->proc->fd_table);
            member->proc->state = PROCESS_STATE_ZOMBIE;
            member->proc->exit_status = 137;
            member->wait_status = 9;
            member->proc->ppid = 1u;
            member->wait_pid = 0u;
            member->wake = 0u;
            member->detached = 1u;
        }
    }
    for (i = 1u; i < PROCESS_MAX; ++i) {
        if (tasks[i].proc && tasks[i].proc->ppid == t->proc->pid) {
            tasks[i].proc->ppid = 1u;
            /* Waitable orphans are adopted by SInit. */
        }
    }
    { task_t* init = find_task(1u); if (init && init->wait_pid == 0xffffffffu) init->proc->state = PROCESS_STATE_RUNNABLE; }
}

#include "usermode_interrupt.inc"

/* Weighted round robin: accrue weight for each runnable task, select the
 * highest credit, then charge the total runnable weight. Higher numeric
 * priority buys more quanta without permanently starving lower priorities.
 * Called only with interrupts disabled, from Ring 3 timer or safe waits.
 */
static int schedule_locked(void) {
    task_t* old = running;
    task_t* next = 0;
    uint32_t i;
    uint8_t ready[PROCESS_MAX];
    uint32_t priority[PROCESS_MAX];
    int32_t credit[PROCESS_MAX];
    int pick;
    uint64_t now = timer_ticks_get();
    if (!old) return 0;
    foreground_poll_locked();
    for (i = 1u; i < PROCESS_MAX; ++i) {
        task_t* t = &tasks[i];
        if (t != old && t->proc && t->detached &&
            t->proc->state == PROCESS_STATE_ZOMBIE) reap_task(t);
    }
    if (old->proc->state == PROCESS_STATE_RUNNING)
        old->proc->state = PROCESS_STATE_RUNNABLE;
    for (i = 0u; i < PROCESS_MAX; ++i) {
        task_t* t = &tasks[i];
        if (t->proc && t->proc->state == PROCESS_STATE_BLOCKED &&
            !t->wait_pid && t->wake <= now) t->proc->state = PROCESS_STATE_RUNNABLE;
        ready[i] = t->proc && t->proc->state == PROCESS_STATE_RUNNABLE;
        priority[i] = t->proc ? t->proc->priority : 0u;
        credit[i] = t->credit;
    }
    pick = scheduler_pick(PROCESS_MAX, (uint32_t)(old - tasks), ready, priority, credit);
    for (i = 0u; i < PROCESS_MAX; ++i) tasks[i].credit = credit[i];
    next = pick < 0 ? &tasks[0] : &tasks[pick]; /* idle fallback */
    next->proc->state = PROCESS_STATE_RUNNING;
    if (next == old) return 0;
    running = next;
    quantum = 0u;
    process_core_select(next->proc);
    g_usermode_tss.esp0 = next == &tasks[0] ?
        (uintptr_t)&boot_kernel_stack[sizeof(boot_kernel_stack)] :
        next->stack + USERMODE_KERNEL_STACK_SIZE;
    task_select_memory(next);
    usermode_context_switch(&old->rsp, next->rsp, old->fx, next->fx);
    return 1;
}

void usermode_timer_tick(void) {
    if (running && ++quantum >= 2u) {
        quantum = 0u;
        (void)schedule_locked();
    }
}

void usermode_pause(void) {
    uint32_t flags;
    if (!running) { platform_cpu_idle(); return; }
    flags = irq_save();
    running->wake = timer_ticks_get() + 1u;
    running->proc->state = PROCESS_STATE_BLOCKED;
    if (!schedule_locked()) idle_locked();
    irq_restore(flags);
}

static void task_enter(void) {
    usermode_i386_enter(running->proc->entry_ip, running->proc->user_sp);
}

int usermode_user_span(uintptr_t p, uintptr_t size, int write) {
    if (running && running->vm) {
        uint32_t flags = irq_save();
        int valid = user_vm_prepare(running->vm, p, size, write ? PAGING_USER_WRITE : 0u);
        irq_restore(flags);
        return valid;
    }
    return p >= TASK_USER_BASE && size <= TASK_USER_SIZE && p <= TASK_USER_END - size;
}

static int user_pointer_ok(const void* ptr, uintptr_t size) {
    return usermode_user_span((uintptr_t)ptr, size, 0);
}

int usermode_page_fault(uintptr_t error) {
    if (!running || !running->vm || (error & 8u) || ((error & 1u) && !(error & 2u))) return 0;
    unsigned access = error & 2u ? PAGING_USER_WRITE : 0u;
    if (error & 16u) access |= PAGING_USER_EXEC;
    return user_vm_prepare(running->vm, paging_fault_address(), 1u, access);
}

static int copy_arg(char* dst, const char* src, uint32_t cap, int user) {
    uint32_t i;
    if (!src) return -POSIX_EINVAL;
    for (i = 0u; i < cap; ++i) {
        if (user && !user_pointer_ok(src + i, 1u)) return -POSIX_EINVAL;
        dst[i] = src[i];
        if (!dst[i]) return 0;
    }
    return -POSIX_E2BIG;
}

/* Copy all user pointers before changing the mapping. The old process's
 * kernel stack stays identity-mapped while its user window is replaced. */
static int task_launch(const char* path, char* const argv[], char* const envp[],
                       const char* tty, uint8_t detached, uint8_t elevated, task_t** out, int replace, int session) {
    char path_copy[FS_PATH_CAP];
    char args[USERMODE_ARG_MAX][USERMODE_STRING_MAX];
    char env[USERMODE_ENV_MAX][USERMODE_STRING_MAX];
    char* av[USERMODE_ARG_MAX + 1u], *ev[USERMODE_ENV_MAX + 1u];
    uint32_t i, ac = 0u, ec = 0u;
    uintptr_t pmin = 0, pmax = 0, smin, stop, sp = 0;
    sprg_image_t image;
    uint32_t node;
    process_t* parent = process_core_current();
    process_t* child;
    task_t* t = 0;
    task_t replacement;
    uint32_t flags;
    int rc, user = parent->pid != 0u;
    const char* phase = "Finding a free task slot";
    if ((rc = copy_arg(path_copy, path, sizeof(path_copy), user)) < 0) return rc;
    if (elevated) {
        /* Only canonical commands from the system-owned /bin directory.
           No user path, traversal, or alternate filesystem aliases. */
        const char* p = path_copy;
        const char* prefix = "/bin/";
        while (*prefix && *p == *prefix) { ++p; ++prefix; }
        if (*prefix || !*p) return -POSIX_EACCES;
        for (; *p && *p != '.'; ++p) {
            char c = *p;
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
                return -POSIX_EACCES;
        }
        if (p == path_copy + 5 || p[0] != '.' || p[1] != 'p' || p[2] != 'r' || p[3] != 'g' || p[4])
            return -POSIX_EACCES;
    }
    if (argv) {
        for (;;) {
            if (user && !user_pointer_ok(argv + ac, sizeof(*argv))) return -POSIX_EINVAL;
            if (!argv[ac]) break;
            if (ac >= USERMODE_ARG_MAX) return -POSIX_E2BIG;
            if ((rc = copy_arg(args[ac], argv[ac], USERMODE_STRING_MAX, user)) < 0) return rc;
            av[ac] = args[ac]; ++ac;
        }
    }
    if (envp) {
        for (;;) {
            if (user && !user_pointer_ok(envp + ec, sizeof(*envp))) return -POSIX_EINVAL;
            if (!envp[ec]) break;
            if (ec >= USERMODE_ENV_MAX) return -POSIX_E2BIG;
            if ((rc = copy_arg(env[ec], envp[ec], USERMODE_STRING_MAX, user)) < 0) return rc;
            ev[ec] = env[ec]; ++ec;
        }
    }
    av[ac] = 0; ev[ec] = 0;
    flags = irq_save();
    scheduler_prepare();
    if (!user) klog_info("exec", path_copy);
    for (i = 1u; i < PROCESS_MAX; ++i) {
        if (&tasks[i] != running && tasks[i].proc && tasks[i].detached &&
            tasks[i].proc->state == PROCESS_STATE_ZOMBIE) reap_task(&tasks[i]);
        if (!tasks[i].proc && !t) t = &tasks[i];
    }
    if (replace) { zero_bytes(&replacement, sizeof(replacement)); t = &replacement; }
    if (!t) { rc = -POSIX_ENOSPC; goto done; }
    phase = "Opening and validating SPRG";
    if (!user) klog_info("exec", phase);
    rc = sprg_core_open_image(path_copy, SPRG_ARCH_I386, &image, &node);
    if (rc != SPRG_OK) {
        if (!user) klog_status("sprg", sprg_core_error_string(rc), rc);
        rc = sprg_error_to_posix(rc);
        goto done;
    }
    phase = "Validating SPRG address ranges and allocating user memory";
    if (!user) klog_info("exec", phase);
    if (image.version == SPRG_VERSION_V2) {
        if (!image_fits_slot(&image, USER_VM_BASE, USER_VM_IMAGE_END)) {
            sprg_core_close_image(node);
            rc = -POSIX_ENOEXEC;
            goto done;
        }
        t->vm = user_vm_create(&image, node);
        if (!t->vm || !user_vm_prepare(t->vm, USER_VM_STACK_TOP - 4096u,
                                       4096u, PAGING_USER_WRITE)) {
            rc = -POSIX_ENOSPC;
            goto done;
        }
        smin = USER_VM_STACK_TOP - 4096u;
        stop = USER_VM_STACK_TOP;
    } else {
        sprg_core_close_image(node);
        if (image_fits_slot(&image, USERMODE_I386_PROGRAM_MIN, USERMODE_I386_PROGRAM_MAX)) {
            pmin = USERMODE_I386_PROGRAM_MIN; pmax = USERMODE_I386_PROGRAM_MAX;
            smin = USERMODE_I386_STACK_MIN; stop = USERMODE_I386_STACK_TOP;
        } else if (image_fits_slot(&image, USERMODE_I386_SHELL_PROGRAM_MIN, USERMODE_I386_SHELL_PROGRAM_MAX)) {
            pmin = USERMODE_I386_SHELL_PROGRAM_MIN; pmax = USERMODE_I386_SHELL_PROGRAM_MAX;
            smin = USERMODE_I386_SHELL_STACK_MIN; stop = USERMODE_I386_SHELL_STACK_TOP;
        } else { rc = -POSIX_ENOEXEC; goto done; }
        t->backing = (uintptr_t)mm_core_alloc_pages(TASK_USER_SIZE / 4096u);
        if (!t->backing) { rc = -POSIX_ENOSPC; goto done; }
        zero_bytes((void*)t->backing, TASK_USER_SIZE);
    }
    phase = "Allocating kernel stack";
    if (!replace) {
        t->stack = (uintptr_t)mm_core_alloc_pages(USERMODE_KERNEL_STACK_SIZE / 4096u);
        if (!t->stack) { rc = -POSIX_ENOSPC; goto done; }
        zero_bytes((void*)t->stack, USERMODE_KERNEL_STACK_SIZE);
    }
    phase = t->vm ? "Preparing SPRG v2 demand-paged initial stack" : "Loading SPRG v1 segments and initial stack";
    if (!user) klog_info("exec", phase);
    task_select_memory(t);
    rc = 0;
    if (!t->vm) {
        rc = sprg_load_file(path_copy, SPRG_ARCH_I386, pmin, pmax, &image);
        if (rc != SPRG_OK) {
            if (!user) klog_status("sprg", sprg_core_error_string(rc), rc);
            rc = sprg_error_to_posix(rc);
        }
    }
    if (!rc) rc = build_initial_stack(smin, stop, path_copy, av, ev, &sp);
    task_select_memory(running);
    if (rc < 0) goto done;
    if (replace) {
        running->raw_interrupt = 0u;
        task_release_memory(running);
        running->backing = t->backing;
        running->vm = t->vm;
        parent->address_space = task_memory(running);
        parent->user_sp = sp;
        process_core_record_exec_image(parent, path_copy, image.arch, image.entry,
                                       image.segment_count, image.file_size);
        task_select_memory(running);
        copy_bytes(running->fx, g_initial_fx, sizeof(running->fx));
        __asm__ volatile ("frstor (%0)" : : "r"(running->fx) : "memory");
        usermode_i386_enter(parent->entry_ip, parent->user_sp);
    }
    phase = "Creating process table entry / attaching tty";
    if (!user) klog_info("exec", phase);
    child = process_core_spawn_exec(path_copy, image.arch, image.entry,
                                    image.segment_count, image.file_size, sp);
    if (!child) { rc = -POSIX_ENOSPC; goto done; }
    if (tty) {
        int fd = posix_open(tty, FS_O_RDWR);
        /* Preserve the real open/dup error for the session supervisor. */
        rc = fd < 0 ? fd : (posix_isatty(fd) > 0 ? posix_dup2(fd, 0) : -POSIX_ENOTTY);
        if (rc >= 0) rc = posix_dup2(fd, 1);
        if (rc >= 0) rc = posix_dup2(fd, 2);
        if (rc < 0) {
            if (fd >= 3) (void)posix_close(fd);
            child->state = PROCESS_STATE_ZOMBIE;
            process_core_select(parent);
            process_core_reap(child);
            goto done;
        }
        if (fd >= 3) (void)posix_close(fd);
    }
    /* Only the dedicated PID 1 service syscall can create a login leader. */
    if (session) {
        child->uid = SYSTEM1_UID_NONE;
        child->session = child->pid;
        child->logon = 1u;
        child->controlling_tty = fd_core_terminal_id(&child->fd_table, 0);
    }
    /* Never elevate the calling process. Only this authenticated child
       and its descendants inherit root; the session ID is unchanged. */
    if (elevated) child->uid = 0u;
    process_core_select(parent);
    child->state = PROCESS_STATE_RUNNABLE;
    child->address_space = task_memory(t);
    t->proc = child; t->detached = detached;
    copy_bytes(t->fx, g_initial_fx, sizeof(t->fx));
    {
        uintptr_t* ks = (uintptr_t*)(t->stack + USERMODE_KERNEL_STACK_SIZE);
        *--ks = 0u; /* ABI fake return address */
        *--ks = (uintptr_t)task_enter;
        for (i = 0u; i < 4u; ++i) *--ks = 0u;
        t->rsp = (uintptr_t)ks;
        child->kernel_stack = t->stack + USERMODE_KERNEL_STACK_SIZE;
    }
    if (out) *out = t;
    rc = (int)child->pid;
done:
    if (!user) {
        if (rc < 0) klog_status("exec", phase, rc);
        else klog_status("exec", "Process runnable, PID", rc);
    }
    if (rc < 0 && t && !t->proc) {
        task_release_memory(t);
        if (t->stack) mm_core_free_pages((void*)t->stack, USERMODE_KERNEL_STACK_SIZE / 4096u);
        zero_bytes(t, sizeof(*t));
    }
    irq_restore(flags);
    return rc;
}

int usermode_spawn(const char* path, char* const argv[], char* const envp[], const char* tty) {
    return task_launch(path, argv, envp, tty, 1u, 0u, 0, 0, 0);
}

static int usermode_exec_wait(const char* path, char* const argv[], char* const envp[], uint8_t elevated) {
    task_t* child;
    int rc = task_launch(path, argv, envp, 0, 0u, elevated, &child, 0, 0);
    uint32_t flags;
    if (rc < 0) return rc;
    flags = irq_save();
    if (running->proc->controlling_tty) child->foreground_job = child->proc->pid;
    while (child->proc->state != PROCESS_STATE_ZOMBIE) {
        running->wait_pid = child->proc->pid;
        running->proc->state = PROCESS_STATE_BLOCKED;
        if (!schedule_locked()) idle_locked();
    }
    running->wait_pid = 0u;
    rc = child->proc->exit_status;
    reap_task(child);
    irq_restore(flags);
    return rc;
}

int usermode_exec(const char* path, char* const argv[], char* const envp[]) {
    return usermode_exec_wait(path, argv, envp, 0u);
}

int usermode_admin_exec(const char* path, char* const argv[]) {
    /* Do not inherit attacker-selected environment variables. */
    return usermode_exec_wait(path, argv, 0, 1u);
}

int usermode_kill(uint32_t pid) {
    uint32_t flags = irq_save();
    task_t* t;
    if (pid <= 1u) { irq_restore(flags); return -POSIX_EPERM; }
    t = find_task(pid);
    if (!t || t->proc->state == PROCESS_STATE_ZOMBIE) {
        irq_restore(flags); return -POSIX_ESRCH;
    }
    if (running && running->proc->uid != 0u &&
        (t->proc->uid != running->proc->uid || t->proc->session != running->proc->session ||
         t->proc->logon)) { irq_restore(flags); return -POSIX_EPERM; }
    if (t == running) { finish_task(t, 137, 9); (void)schedule_locked(); panic("Killed task resumed"); }
    finish_task(t, 137, 9);
    irq_restore(flags);
    return 0;
}

int usermode_set_priority(uint32_t pid, uint32_t priority) {
    uint32_t flags = irq_save();
    task_t* t = find_task(pid);
    if (pid <= 1u) { irq_restore(flags); return -POSIX_EPERM; }
    if (!t || t->proc->state == PROCESS_STATE_ZOMBIE) {
        irq_restore(flags); return -POSIX_ESRCH;
    }
    if (running && running->proc->uid != 0u &&
        (t->proc->uid != running->proc->uid || t->proc->session != running->proc->session ||
         t->proc->logon)) { irq_restore(flags); return -POSIX_EPERM; }
    if (priority > SYSTEM1_TASK_PRIORITY_MAX) { irq_restore(flags); return -POSIX_EINVAL; }
    t->proc->priority = priority; t->credit = 0;
    irq_restore(flags);
    return 0;
}

void usermode_exit(int status) {
    (void)irq_save();
    if (!running || running == &tasks[0]) panic("Invalid task exit");
    finish_task(running, status, 0);
    (void)schedule_locked();
    panic("Zombie task resumed");
}
void usermode_fault(uint32_t vector) {
    (void)irq_save();
    if (!running || running == &tasks[0]) panic("Invalid user fault");
    finish_task(running, 128 + (int)vector, vector == 14u ? 11 : 4);
    (void)schedule_locked();
    panic("Faulted task resumed");
}

#define FORK_FRAME_WORDS 17u
#define FORK_RETURN_WORD 7u
#define FORK_SWITCH_WORDS 4u
#define FORK_IRQ_FLAGS uint32_t
#define FORK_SAVE_FP(p) __asm__ volatile ("fnsave (%0); fwait; frstor (%0)" : : "r"(p) : "memory")
#include "usermode_lifecycle.inc"
