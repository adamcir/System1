#include "authutil.h"
int main(int argc,char** argv){
    int rc;
    if(argc!=4||!u_streq(argv[1],"-l")){u_err("usage: usermod -l newname oldname\n");return 2;}
    rc=user_rename(argv[3],argv[2]);auth_saved(rc,"Username changed; UID and home unchanged");return rc<0?1:0;
}
