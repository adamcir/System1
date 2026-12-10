#include "authutil.h"
int main(int argc,char** argv){
    system1_user_t u;const char* name;char old[SYSTEM1_PASSWORD_CAP]={0},password[SYSTEM1_PASSWORD_CAP];int rc=-1;
    if(argc>2||user_info(&u)<0){u_err("usage: passwd [user]\n");return 2;}
    name=argc==2?argv[1]:u.name;
    if(u.uid!=0u&&!u_streq(name,u.name)){u_err("passwd: permission denied\n");return 1;}
    if(u.uid!=0u||u_streq(name,u.name)){
        int required=user_has_password(name);
        if(required<0)goto done;
        if(required && auth_read("Current password: ",old,sizeof(old))<0)goto done;
    }
    if(auth_new(password)<0)goto done;
    rc=user_passwd(name,old,password);
    auth_saved(rc,"Password changed");
done:
    auth_wipe(old,sizeof(old));auth_wipe(password,sizeof(password));return rc<0?1:0;
}
