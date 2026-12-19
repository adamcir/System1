/* Optional test program, not part of SMU or SInit. */
#include "system1/unistd.h"
#include "system1/wait.h"
#include "system1/errno.h"

static int fail(const char* msg) {
    unsigned n=0; while(msg[n])++n;
    write(2,msg,n); write(2,"\n",1); return 1;
}
int main(int argc,char** argv,char** envp) {
    volatile unsigned local=17;
    int pid,status,before=getpid();
    char* args[]={"/sbin/proctest.prg","child",0};
    (void)argv; (void)envp;
    if(argc==2 && argv[1][0]=='s') {
        write(1,"SPIN READY\n",11);
        for (;;) local++;
    }
    if(argc==2)return 23;
    pid=fork();
    if(pid<0)return fail("PROC TEST: fork failed");
    if(pid==0){
        if(getppid()!=before||getpid()==before)_exit(90);
        local=99;
        _exit(local==99?42:91);
    }
    if(waitpid(pid,&status,0)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)!=42||local!=17)
        return fail("PROC TEST: fork isolation/wait failed");
    if(waitpid(pid,&status,WNOHANG)!=-1||errno!=ECHILD)return fail("PROC TEST: reaping failed");
    if(execve("/sbin/nonexistent.prg",args,0)!=-1||getpid()!=before)
        return fail("PROC TEST: failed exec corrupted process");
    pid=fork();
    if(pid<0)return fail("PROC TEST: second fork failed");
    if(pid==0){execve(args[0],args,0);_exit(92);}
    if(wait(&status)!=pid||!WIFEXITED(status)||WEXITSTATUS(status)!=23)
        return fail("PROC TEST: exec/wait failed");
    write(1,"PROC TEST PASS\n",15);
    return 0;
}
