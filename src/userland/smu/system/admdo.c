#include "authutil.h"
#include "system1/permissions.h"
#include "system1/errno.h"

int main(int argc, char** argv) {
    system1_user_t user;
    char path[128], secret[SYSTEM1_PASSWORD_CAP] = {0};
    int rc, error;
    if (argc < 2) {
        u_err("usage: admdo command [args...]\n");
        return 2;
    }
    if (user_info(&user) < 0) return 1;
    if (u_join3(path, sizeof(path), u_has_slash(argv[1]) ? "" : "/bin/",
                argv[1], u_ends_prg(argv[1]) ? "" : ".prg") != 0) {
        u_err("admdo: command path too long\n");
        return 2;
    }
    if (user.uid != 0u) {
        if(admdo_allowed()!=1){u_err("admdo: not a member of admdoers\n");return 1;}
        if (!isatty(STDIN_FILENO)) {
            u_err("admdo: interactive terminal required\n");
            return 1;
        }
        if (auth_read("Root password: ", secret, sizeof(secret)) < 0) return 130;
    }
    rc = admdo_exec(path, &argv[1], secret);
    error = errno;
    auth_wipe(secret, sizeof(secret));
    if (rc < 0) {
        if (error == EPERM)
            u_err("admdo: denied; membership and a root password are required\n");
        else if (error == EACCES)
            u_err("admdo: incorrect password or command not allowed\n");
        else u_err("admdo: unable to run command\n");
        (void)sleep(1);
        return 1;
    }
    return rc;
}
