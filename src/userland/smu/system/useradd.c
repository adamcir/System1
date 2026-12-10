#include "system1/user.h"
#include "../common/uutil.h"
int main(int argc, char** argv) {
    int rc;
    if (argc != 2) { u_err("usage: useradd name\n"); return 2; }
    rc = user_add(argv[1]);
    if (rc < 0) { u_err("useradd: invalid, duplicate, full or not root\n"); return 1; }
    u_puts(rc ? "Account added for this boot only\n" : "Account saved\n");
    u_puts("Account locked until you run passwd "); u_puts(argv[1]); u_puts("\n");
    return 0;
}
