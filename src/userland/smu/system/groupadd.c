#include "permutil.h"
int main(int argc,char**argv){
    int rc;if(argc!=2){u_err("usage: groupadd name\n");return 2;}
    rc=group_add(argv[1]);auth_saved(rc,"Group created");return rc<0?1:0;
}
