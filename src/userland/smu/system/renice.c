#include "taskutil.h"
int main(int argc, char** argv, char** envp) {
    unsigned priority, pid;
    int i, failed = 0;
    (void)envp;
    if (argc < 3 || task_parse(argv[1], &priority) || priority > SYSTEM1_TASK_PRIORITY_MAX) {
        u_err("usage: renice priority(0..31) pid ...\n"); return 2;
    }
    for (i = 2; i < argc; ++i) {
        if (task_parse(argv[i], &pid) || !pid) { u_err("renice: invalid PID\n"); failed = 1; continue; }
        if (task_set_priority(pid, priority) < 0) { task_error("renice"); failed = 1; }
    }
    return failed;
}
