#include "authutil.h"
int main(int argc,char** argv){
    char name[32];int rc;
    if(argc==1){if(system_hostname(name,sizeof(name))<0)return 1;u_puts(name);u_puts("\n");return 0;}
    if(argc!=2){u_err("usage: hostname [name]\n");return 2;}
    rc=system_set_hostname(argv[1]);auth_saved(rc,"Hostname changed");return rc<0?1:0;
}
