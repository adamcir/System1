#include "taskutil.h"
int main(int argc, char** argv, char** envp) {
    system1_task_info_t list[SYSTEM1_TASK_CAP];
    int i, n;
    (void)argv; (void)envp;
    if (argc != 1) { u_err("usage: ps\n"); return 2; }
    n = task_list(list, SYSTEM1_TASK_CAP);
    if (n < 0) { task_error("ps"); return 1; }
    u_puts("PID   PPID  PRI STATE   TICKS      COMMAND\n");
    for (i = 0; i < n; ++i) {
        task_col_num(list[i].pid, 5u); task_col_num(list[i].ppid, 5u);
        task_col_num(list[i].priority, 3u); task_col_text(task_state(list[i].state), 7u);
        task_col_num(list[i].cpu_ticks, 10u);
        u_puts(list[i].name); u_puts("\n");
    }
    return 0;
}
