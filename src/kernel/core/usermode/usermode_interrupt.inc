/* Ctrl+C is delivered only to the foreground job on the terminal that
 * generated it. SInit, login and idle shells are not foreground jobs.
 * Never tear down tasks in a hardware IRQ while a syscall is modifying
 * shared state; use ring-3 preemption and explicit scheduler-safe waits. */
static int schedule_locked(void);

static task_t* foreground_root(uint8_t tty) {
    task_t* root = 0;
    for (uint32_t i = 1u; i < PROCESS_MAX; ++i) {
        task_t* t = &tasks[i];
        if (!t->proc || !t->foreground_job || t->foreground_job != t->proc->pid ||
            t->proc->controlling_tty != tty || t->proc->state == PROCESS_STATE_ZOMBIE)
            continue;
        if (!root || t->proc->pid > root->proc->pid) root = t;
    }
    return root;
}

static void foreground_abort_locked(task_t* root) {
    uint32_t job = root->foreground_job;
    if (!job || root->raw_interrupt) return;
    if (root->proc->controlling_tty == 2u) {
        smod_serial_write('^'); smod_serial_write('C');
        smod_serial_write('\r'); smod_serial_write('\n');
    } else tty_puts("^C\n");
    /* Forked members of this job receive the same signal. Independent
     * session leaders and jobs belonging to the other TTY are untouched. */
    for (uint32_t i = 1u; i < PROCESS_MAX; ++i) {
        task_t* t = &tasks[i];
        if (t->proc && t->foreground_job == job &&
            t->proc->state != PROCESS_STATE_ZOMBIE)
            finish_task(t, 130, 2);
    }
}

static void foreground_poll_locked(void) {
    for (uint8_t tty = 1u; tty <= 2u; ++tty) {
        task_t* root = foreground_root(tty);
        if (root && !root->raw_interrupt && input_take_interrupt(tty == 2u))
            foreground_abort_locked(root);
    }
}

void usermode_set_interrupt_mode(int enabled) {
    if (running) running->raw_interrupt = !enabled;
}

/* A blocking read can receive ETX between scheduler polls. */
void usermode_terminal_interrupt(int serial) {
    task_t* root = foreground_root(serial ? 2u : 1u);
    if (!running || !root || root->raw_interrupt ||
        running->foreground_job != root->foreground_job) return;
    (void)irq_save();
    foreground_abort_locked(root);
    (void)schedule_locked();
    panic("Interrupted task resumed");
}
