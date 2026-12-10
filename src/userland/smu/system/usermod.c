#include "authutil.h"
#include "system1/permissions.h"
int main(int argc,char** argv){
    int rc;
    if(argc!=4){u_err("usage: usermod -l new old | -aG group user | -g group user\n");return 2;}
    if(u_streq(argv[1],"-l")){
        rc=user_rename(argv[3],argv[2]);auth_saved(rc,"Username changed; UID and home unchanged");
    }else if(u_streq(argv[1],"-aG")||u_streq(argv[1],"-g")){
        rc=group_change(argv[3],argv[2],u_streq(argv[1],"-g")?GROUP_PRIMARY:GROUP_JOIN);
        auth_saved(rc,"Group membership changed");
    }else {u_err("usermod: unsupported option\n");return 2;}
    return rc<0?1:0;
}
