#include "permutil.h"
int main(int argc,char**argv){
    char owner[16],group[16];unsigned uid=SYSTEM1_ID_KEEP,gid=SYSTEM1_ID_KEEP,n=0,m=0;const char*p;int i,failed=0;
    if(argc<3){u_err("usage: chown user[:group] path...\n");return 2;}
    p=argv[1];while(*p&&*p!=':'&&n+1u<sizeof(owner))owner[n++]=*p++;
    owner[n]=0;
    if(*p&&*p!=':')goto bad;
    if(n&&perm_uid(owner,&uid)<0)goto bad;
    if(*p==':'){
        ++p;while(*p&&m+1u<sizeof(group))group[m++]=*p++;
        group[m]=0;if(*p||!m||perm_gid(group,&gid)<0)goto bad;
    }
    if(uid==SYSTEM1_ID_KEEP&&gid==SYSTEM1_ID_KEEP)goto bad;
    for(i=2;i<argc;++i)if(file_chown(argv[i],uid,gid)<0){u_err("chown: denied or unable to save: ");u_err(argv[i]);u_err("\n");failed=1;}
    return failed;
bad:u_err("chown: unknown owner/group\n");return 2;
}
