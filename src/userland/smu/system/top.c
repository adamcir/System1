#include "taskutil.h"
#include "system1/ioctl.h"

static void show(system1_task_info_t* list, int n, system1_task_info_t* prev, int pn, unsigned dt) {
    int i, j;
    unsigned order[SYSTEM1_TASK_CAP], cpu[SYSTEM1_TASK_CAP];
    for (i = 0; i < n; ++i) {
        unsigned delta = 0u;
        for (j = 0; j < pn; ++j)
            if (prev[j].pid == list[i].pid) { delta = list[i].cpu_ticks - prev[j].cpu_ticks; break; }
        cpu[i] = dt ? (delta >= dt ? 100u : delta * 100u / dt) : 0u;
        order[i] = (unsigned)i;
    }
    for (i = 1; i < n; ++i) {
        unsigned x = order[i]; j = i;
        while (j > 0 && cpu[order[j-1]] < cpu[x]) { order[j] = order[j-1]; --j; }
        order[j] = x;
    }
    u_puts("System/1 top | "); task_num((unsigned)n); u_puts(" tasks | q or Ctrl-C to quit\n");
    u_puts("PID   PPID  PRI STATE   CPU% TICKS      COMMAND\n");
    for (i = 0; i < n; ++i) {
        unsigned k = order[i];
        task_col_num(list[k].pid, 5u); task_col_num(list[k].ppid, 5u);
        task_col_num(list[k].priority, 3u); task_col_text(task_state(list[k].state), 7u);
        task_col_num(cpu[k], 4u); task_col_num(list[k].cpu_ticks, 10u);
        u_puts(list[k].name); u_puts("\n");
    }
}
int main(int argc, char** argv, char** envp) {
    system1_task_info_t prev[SYSTEM1_TASK_CAP], cur[SYSTEM1_TASK_CAP];
    unsigned limit = 0u, frames = 0u, start, end, j;
    int pn, n, k, interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);
    (void)envp;
    if (argc != 1 && (argc != 3 || !u_streq(argv[1], "-n") ||
        task_parse(argv[2], &limit) || !limit)) {
        u_err("usage: top [-n count]\n"); return 2;
    }
    if (!interactive && !limit) limit = 1u;
    pn = task_list(prev, SYSTEM1_TASK_CAP);
    if (pn < 0) { task_error("top"); return 1; }
    start = task_ticks();
    for (;;) {
        for (j = 0u; j < 10u; ++j) {
            if (interactive) {
                k = ioctl(STDIN_FILENO, TIOCPOLLKEY, 0u);
                if (k == 'q' || k == 'Q' || k == 3) return 0;
            }
            (void)usleep(100000u);
        }
        n = task_list(cur, SYSTEM1_TASK_CAP);
        end = task_ticks();
        if (n < 0) { task_error("top"); return 1; }
        if (interactive && limit != 1u) (void)ioctl(STDOUT_FILENO, TIOCCLEAR, 0u);
        show(cur, n, prev, pn, end - start);
        ++frames;
        if (limit && frames >= limit) return 0;
        for (k = 0; k < n; ++k) prev[k] = cur[k];
        pn = n; start = end;
    }
}
