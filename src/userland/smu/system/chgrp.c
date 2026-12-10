#include "permutil.h"
int main(int argc,char**argv){
    unsigned gid;int i,failed=0;
    if(argc<3||perm_gid(argv[1],&gid)<0){u_err("usage: chgrp group path...\n");return 2;}
    for(i=2;i<argc;++i)if(file_chown(argv[i],SYSTEM1_ID_KEEP,gid)<0){u_err("chgrp: denied or unable to save: ");u_err(argv[i]);u_err("\n");failed=1;}
    return failed;
}
