#include "taskutil.h"
int main(int argc, char** argv, char** envp) {
    system1_task_info_t list[SYSTEM1_TASK_CAP];
    int i, j, n, failed = 0;
    unsigned me = (unsigned)getpid();
    (void)envp;
    if (argc < 2) { u_err("usage: killall name ...\n"); return 2; }
    for (j = 1; j < argc; ++j) {
        int found = 0;
        n = task_list(list, SYSTEM1_TASK_CAP);
        if (n < 0) { task_error("killall"); return 1; }
        for (i = 0; i < n; ++i) {
            if (list[i].pid <= 1u || list[i].pid == me ||
                list[i].state == SYSTEM1_TASK_ZOMBIE || !task_matches(argv[j], list[i].name)) continue;
            found = 1;
            if (task_kill(list[i].pid) < 0) { task_error("killall"); failed = 1; }
        }
        if (!found) { u_err("killall: no matching process: "); u_err(argv[j]); u_err("\n"); failed = 1; }
    }
    return failed;
}
