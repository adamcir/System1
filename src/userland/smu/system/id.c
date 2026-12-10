#include "permutil.h"
int main(void){
    system1_user_t u;system1_membership_t m;
    if(user_info(&u)<0||group_info(u.name,&m)<0){u_err("id: not logged on or group database unavailable\n");return 1;}
    u_puts("uid=");task_num(u.uid);u_puts("(");u_puts(u.name);
    u_puts(") gid=");task_num(m.gid);u_puts("(");perm_gid_name(m.gid);
    u_puts(") groups=");perm_groups(m.mask);u_puts("\n");return 0;
}
