#include "system1/user.h"
#include "../common/uutil.h"
int main(void) {
    system1_user_t u;
    if (user_info(&u) < 0) { u_err("whoami: not logged on\n"); return 1; }
    u_puts(u.name); u_puts("\n"); return 0;
}
