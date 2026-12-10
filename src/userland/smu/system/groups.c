#include "permutil.h"
int main(int argc,char**argv){
    system1_user_t u;system1_membership_t m;const char*name;
    if(argc>2){u_err("usage: groups [user]\n");return 2;}
    if(argc==1){if(user_info(&u)<0)return 1;name=u.name;}else name=argv[1];
    if(group_info(name,&m)<0){u_err("groups: unknown user or unavailable\n");return 1;}
    if(argc==2){u_puts(name);u_puts(" : ");}
    perm_groups(m.mask);u_puts("\n");return 0;
}
