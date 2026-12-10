#include "permutil.h"
int main(int argc,char**argv){
    int rc;if(argc!=4||(!u_streq(argv[1],"-a")&&!u_streq(argv[1],"-d"))){
        u_err("usage: gpasswd -a|-d user group\n");return 2;
    }
    rc=group_change(argv[2],argv[3],u_streq(argv[1],"-a")?GROUP_JOIN:GROUP_LEAVE);
    auth_saved(rc,"Group membership changed");return rc<0?1:0;
}
