#include "system1/user.h"
#include "taskutil.h"
int main(void) {
    system1_user_t u;
    if (user_info(&u) < 0) { u_err("id: not logged on\n"); return 1; }
    u_puts("uid="); task_num(u.uid); u_puts("("); u_puts(u.name);
    u_puts(") home="); u_puts(u.home); u_puts("\n"); return 0;
}
