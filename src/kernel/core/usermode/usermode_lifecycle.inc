/* Shared lifecycle for all x86 profiles. No live kernel stack is cloned. */
#include "swap_core.h"
extern void usermode_fork_return(void);

void usermode_syscall_begin(void) {
    FORK_IRQ_FLAGS flags = irq_save();
    if (running) user_vm_begin_syscall(running->vm);
    irq_restore(flags);
}
void usermode_syscall_end(void) {
    FORK_IRQ_FLAGS flags = irq_save();
    if (running) user_vm_end_syscall(running->vm);
    irq_restore(flags);
}
int usermode_swap_control(unsigned op, const char* source, const char* target) {
    FORK_IRQ_FLAGS flags = irq_save();
    int rc = -POSIX_EINVAL;
    if (op == SYSTEM1_SWAP_ON) rc = swap_enable_area(source);
    else if (op == SYSTEM1_SWAP_OFF) rc = swap_disable_area(source, user_vm_move_swap);
    else if (op == SYSTEM1_SWAP_MOVE) rc = swap_redirect_area(source, target, user_vm_move_swap);
    irq_restore(flags);
    return rc;
}
int usermode_swap_snapshot(system1_swap_info_t* out, unsigned cap) {
    FORK_IRQ_FLAGS flags = irq_save();
    int rc = swap_list_areas(out, cap);
    irq_restore(flags);
    return rc;
}


int usermode_start_init(const char* path) {
    char* argv[] = {(char*)path, 0};
    if (process_core_current()->pid != 0u) return -POSIX_EPERM;
    return task_launch(path, argv, 0, 0, 0u, 0u, 0, 0, 0);
}
int usermode_spawn_session(const char* path, char* const argv[],
                          char* const envp[], const char* tty) {
    if (process_core_current()->pid != 1u || process_core_current()->uid != 0u)
        return -POSIX_EPERM;
    return task_launch(path, argv, envp, tty, 0u, 0u, 0, 0, 1);
}
int usermode_replace(const char* path, char* const argv[], char* const envp[]) {
    if (process_core_current()->pid == 0u) return -POSIX_EPERM;
    return task_launch(path, argv, envp, 0, 0u, 0u, 0, 1, 0);
}
int usermode_fork(void) {
    FORK_IRQ_FLAGS flags = irq_save();
    process_t* parent = process_core_current(), *child;
    task_t* t = 0;
    uintptr_t* frame, *ks;
    uint32_t i;
    int rc = -POSIX_EAGAIN;
    if (!running || running == &tasks[0]) { rc = -POSIX_EPERM; goto done; }
    for (i = 1; i < PROCESS_MAX; ++i)
        if (!tasks[i].proc) { t = &tasks[i]; break; }
    if (!t) goto done;
    if (running->vm) {
        t->vm = user_vm_clone(running->vm);
        if (!t->vm) goto done;
    } else {
        t->backing = (uintptr_t)mm_core_alloc_pages(TASK_USER_SIZE / 4096u);
        if (!t->backing) goto done;
        copy_bytes((void*)t->backing, (const void*)TASK_USER_BASE, TASK_USER_SIZE);
    }
    user_vm_reserve(USERMODE_KERNEL_STACK_SIZE / 4096u + 4u);
    t->stack = (uintptr_t)mm_core_alloc_pages(USERMODE_KERNEL_STACK_SIZE / 4096u);
    if (!t->stack) goto done;
    zero_bytes((void*)t->stack, USERMODE_KERNEL_STACK_SIZE);
    child = process_core_spawn_exec(parent->name, parent->image_arch,
                parent->entry_ip, parent->image_segment_count,
                parent->image_file_size, parent->user_sp);
    if (!child) goto done;
    process_core_select(parent);
    child->address_space = task_memory(t);
    child->kernel_stack = t->stack + USERMODE_KERNEL_STACK_SIZE;
    child->state = PROCESS_STATE_RUNNABLE;
    child->logon = 0u;
    t->proc = child;
    t->foreground_job = running->foreground_job;
    t->raw_interrupt = running->raw_interrupt;
    FORK_SAVE_FP(t->fx);
    frame = (uintptr_t*)(running->stack + USERMODE_KERNEL_STACK_SIZE) - FORK_FRAME_WORDS;
    ks = (uintptr_t*)child->kernel_stack - FORK_FRAME_WORDS;
    copy_bytes(ks, frame, FORK_FRAME_WORDS * sizeof(uintptr_t));
    ks[FORK_RETURN_WORD] = 0u;
    *--ks = (uintptr_t)usermode_fork_return;
    for (i = 0; i < FORK_SWITCH_WORDS; ++i) *--ks = 0u;
    t->rsp = (uintptr_t)ks;
    rc = (int)child->pid;
done:
    if (rc < 0 && t && !t->proc) {
        task_release_memory(t);
        if (t->stack) mm_core_free_pages((void*)t->stack, USERMODE_KERNEL_STACK_SIZE / 4096u);
        zero_bytes(t, sizeof(*t));
    }
    irq_restore(flags);
    return rc;
}
int usermode_waitpid(int pid, int* status, unsigned options) {
    FORK_IRQ_FLAGS flags = irq_save();
    int rc;
    uint32_t i;
    if ((pid < 1 && pid != -1) || (options & ~1u)) {
        irq_restore(flags); return -POSIX_EINVAL;
    }
    for (;;) {
        int found = 0;
        for (i = 1; i < PROCESS_MAX; ++i) {
            task_t* t = &tasks[i];
            if (!t->proc || t->detached || t->proc->ppid != running->proc->pid ||
                (pid != -1 && t->proc->pid != (uint32_t)pid)) continue;
            found = 1;
            if (t->proc->state != PROCESS_STATE_ZOMBIE) continue;
            rc = (int)t->proc->pid;
            if (status) *status = t->wait_status;
            reap_task(t);
            goto out;
        }
        if (!found) { rc = -POSIX_ECHILD; break; }
        if (options & 1u) { rc = 0; break; }
        running->wait_pid = pid == -1 ? 0xffffffffu : (uint32_t)pid;
        running->proc->state = PROCESS_STATE_BLOCKED;
        if (!schedule_locked()) idle_locked();
    }
out:
    running->wait_pid = 0u;
    irq_restore(flags);
    return rc;
}
