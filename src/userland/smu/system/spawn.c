#include "taskutil.h"
int main(int argc, char** argv, char** envp) {
    char path[128];
    int pid;
    (void)envp;
    if (argc < 2) { u_err("usage: spawn program [args...]\n"); return 2; }
    if (u_join3(path, sizeof(path), u_has_slash(argv[1]) ? "" : "/bin/",
        argv[1], u_ends_prg(argv[1]) ? "" : ".prg") != 0) {
        u_err("spawn: path too long\n"); return 2;
    }
    pid = task_spawn(path, &argv[1], 0);
    if (pid < 0) { task_error("spawn"); return 1; }
    u_puts("PID "); task_num((unsigned)pid); u_puts("\n");
    return 0;
}
