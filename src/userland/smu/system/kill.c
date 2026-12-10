#include "taskutil.h"
int main(int argc, char** argv, char** envp) {
    int i = 1, failed = 0;
    unsigned pid;
    (void)envp;
    if (i < argc && u_streq(argv[i], "-9")) ++i;
    if (i == argc) { u_err("usage: kill [-9] pid ...\n"); return 2; }
    for (; i < argc; ++i) {
        if (task_parse(argv[i], &pid) || pid == 0u) {
            u_err("kill: invalid PID\n"); failed = 1; continue;
        }
        if (task_kill(pid) < 0) { task_error("kill"); failed = 1; }
    }
    return failed;
}
