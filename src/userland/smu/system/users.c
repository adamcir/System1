#include "system1/user.h"
#include "taskutil.h"
int main(void) {
    system1_user_t u[SYSTEM1_USER_CAP];
    int i, n = user_list(u, SYSTEM1_USER_CAP);
    if (n < 0) { u_err("users: unavailable\n"); return 1; }
    for (i = 0; i < n; ++i) {
        task_col_num(u[i].uid, 6u); task_col_text(u[i].name, 16u);
        u_puts(u[i].home); u_puts("\n");
    }
    return 0;
}
