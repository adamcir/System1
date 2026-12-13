/* BOMB: bounded userspace fault-injection and kernel regression probes.
 * No special kernel hooks, no persistent writes, no arbitrary target.
 * Run on a disposable System/1 image. A kernel fault is a regression. */
#include "system1/unistd.h"
#include "system1/fcntl.h"
#include "system1/errno.h"
#include "system1/wait.h"
#include "system1/task.h"
#include "system1/ioctl.h"

#define MAX_FDS 64u
#define MAX_CHILDREN 6u
#define ITERATIONS 256u

enum result { PASS=0, FAIL=1, SKIP=2 };
static unsigned len(const char* s) { unsigned n=0; while(s[n])++n; return n; }
static void out(const char* s) { (void)write(1,s,len(s)); }
static int same(const char* a,const char* b) {
    while(*a && *a==*b){++a;++b;} return *a==*b;
}
static void color(unsigned c) { if(isatty(1)>0)(void)ioctl(1,TIOCSCOLOR,c); }
static void label(const char* name,int rc) {
    color(rc==PASS?TTY_COLOR_LIGHT_GREEN:rc==FAIL?TTY_COLOR_LIGHT_RED:TTY_COLOR_YELLOW);
    out(rc==PASS?"[ OK ] ":rc==FAIL?"[FAIL] ":"[SKIP] ");
    color(TTY_COLOR_WHITE);out(name);out("\n");
}

/* Test syscall boundary checks without relying on libc errno conversion. */
static int syscall_probe(void) {
    char b=0;
    if(system1_syscall(0xffffffffu,0,0,0,0)>=0)return FAIL;
    if(system1_syscall(SYS_READ,0,0,1,0)>=0)return FAIL;
    if(system1_syscall(SYS_WRITE,1,0xffffffffu,1,0)>=0)return FAIL;
    if(system1_syscall(SYS_WRITE,1,(uint32_t)(uintptr_t)&b,0xffffffffu,0)>=0)return FAIL;
    if(close(-1)!=-1 || errno!=EBADF)return FAIL;
    return getpid()>0?PASS:FAIL;
}

/* Deliberate user-mode CPU exceptions must terminate only the child. */
static int fault_probe(unsigned kind) {
    int pid=fork(),status;
    if(pid<0)return errno==EAGAIN||errno==ENOSPC?SKIP:FAIL;
    if(pid==0){
        if(kind==0u)__asm__ volatile("ud2" ::: "memory");
        else if(kind==1u){
            uintptr_t address=0;
            __asm__ volatile("movb (%0), %%al" :: "r"(address) : "ax","memory");
        }else if(kind==2u)__asm__ volatile("cli" ::: "memory");
        else {
            __asm__ volatile("xor %%edx,%%edx; mov $1,%%eax; xor %%ecx,%%ecx; div %%ecx"
                         ::: "eax","ecx","edx","cc");
        }
        _exit(99); /* reaching this line means the expected trap did not occur */
    }
    if(waitpid(pid,&status,0)!=pid)return FAIL;
    return WIFSIGNALED(status)?PASS:FAIL;
}
static int illegal_probe(void){return fault_probe(0);}
static int page_probe(void){return fault_probe(1);}
static int privilege_probe(void){return fault_probe(2);}
static int divide_probe(void){return fault_probe(3);}

static int fd_probe(void) {
    int fds[MAX_FDS],fd,result=PASS;unsigned n=0;
    while(n<MAX_FDS){
        fd=open("/dev/null",O_WRONLY);
        if(fd<0)break;
        fds[n++]=fd;
    }
    if(!n)return SKIP;
    if(n<MAX_FDS && errno!=ENOSPC && errno!=EAGAIN)result=FAIL;
    while(n)if(close(fds[--n])<0)result=FAIL;
    fd=open("/dev/null",O_WRONLY);
    if(fd<0)return FAIL;
    if(write(fd,"x",1)!=1)result=FAIL;
    if(close(fd)<0)result=FAIL;
    return result;
}
static int process_probe(void) {
    int children[MAX_CHILDREN],pid,status,result=PASS;unsigned n=0;
    volatile unsigned private_value=17u;
    while(n<MAX_CHILDREN){
        pid=fork();
        if(pid<0){
            if(errno!=EAGAIN && errno!=ENOSPC)result=FAIL;
            break;
        }
        if(pid==0){private_value=99u;_exit(private_value==99u?42:90);}
        children[n++]=pid;
    }
    if(!n)return result==FAIL?FAIL:SKIP;
    while(n){
        pid=children[--n];
        if(waitpid(pid,&status,0)!=pid || !WIFEXITED(status) || WEXITSTATUS(status)!=42)result=FAIL;
    }
    if(private_value!=17u)return FAIL;
    /* Check that resources can be allocated again after reaping. */
    pid=fork();
    if(pid<0)return FAIL;
    if(pid==0)_exit(0);
    if(waitpid(pid,&status,0)!=pid || status!=0)return FAIL;
    return result;
}
static int scheduler_probe(void) {
    int pid=fork(),status;unsigned i;volatile unsigned value=0;
    if(pid<0)return errno==EAGAIN||errno==ENOSPC?SKIP:FAIL;
    if(pid==0){
        for(i=0;i<ITERATIONS;++i){value+=i;if(task_yield()<0)_exit(90);}
        _exit(value==32640u?42:91);
    }
    for(i=0;i<ITERATIONS;++i){value+=i;if(task_yield()<0)break;}
    if(waitpid(pid,&status,0)!=pid)return FAIL;
    return i==ITERATIONS&&value==32640u&&WIFEXITED(status)&&WEXITSTATUS(status)==42?PASS:FAIL;
}
static int exec_probe(void){
    int pid=fork(),status;char* args[]={"/bin/bomb.prg","--exec-child",0};
    if(pid<0)return errno==EAGAIN||errno==ENOSPC?SKIP:FAIL;
    if(pid==0){
        int before=getpid();
        if(execve("/bin/bomb-missing.prg",args,0)!=-1||getpid()!=before)_exit(90);
        execve(args[0],args,0);_exit(91);
    }
    if(waitpid(pid,&status,0)!=pid)return FAIL;
    return WIFEXITED(status)&&WEXITSTATUS(status)==23?PASS:FAIL;
}
static int pid1_probe(void){
    /* PID 1 must reject ordinary task-kill requests, even from root. */
    if(task_kill(1u)!=-1||errno!=EPERM)return FAIL;
    return PASS;
}

struct test {const char* name;const char* description;int(*run)(void);};
static const struct test tests[]={
    {"syscalls","Invalid syscall arguments",syscall_probe},
    {"ud2","Invalid instruction (#UD)",illegal_probe},
    {"pagefault","Protected memory read (#PF)",page_probe},
    {"privilege","Privileged instruction (#GP)",privilege_probe},
    {"divide","Division by zero (#DE)",divide_probe},
    {"fds","Bounded descriptor allocation and cleanup",fd_probe},
    {"fork","Bounded fork/wait and memory isolation",process_probe},
    {"scheduler","Concurrent task yielding",scheduler_probe},
    {"exec","Failed and successful execve",exec_probe},
    {"pid1","PID 1 kill protection",pid1_probe}
};
#define TEST_COUNT (sizeof(tests)/sizeof(tests[0]))
/* Deliberate panic uses the existing PID 1 lifecycle rule, not a new
 * syscall. Only the explicitly selected boot-test image uses this path. */
static int panic_test(void){
    if(getpid()!=1){
        out("BOMB: deliberate panic requires the separate PID 1 test image.\n");
        out("On the build host: make run-32 PANIC_TEST=1\n");
        out("Also: make run-64 PANIC_TEST=1 or make run-img-32 PANIC_TEST=1\n");
        return 2;
    }
    color(TTY_COLOR_LIGHT_RED);
    out("BOMB: intentional kernel panic (PID 1 exit)\n");
    color(TTY_COLOR_WHITE);
    _exit(1);
}
static void help(void){
    unsigned i;
    out("BOMB - System/1 kernel stability diagnostics\n");
    out("Use a disposable QEMU image. Faults must not crash the kernel.\n");
    out("bomb <test|all|help>\n\n");
    for(i=0;i<TEST_COUNT;++i){out("  ");out(tests[i].name);out(" - ");out(tests[i].description);out("\n");}
    out("  all - run each non-destructive test once\n");
    out("  panic - intentional panic, PID 1 test image only\n");
}
static int run(const char* choice){
    unsigned i;int rc,failed=0,skipped=0;
    if(same(choice,"panic"))return panic_test();
    if(same(choice,"help")||same(choice,"--help")){help();return 0;}
    for(i=0;i<TEST_COUNT;++i){
        if(same(choice,tests[i].name)){
            rc=tests[i].run();label(tests[i].description,rc);return rc;
        }
    }
    if(!same(choice,"all")){out("Unknown test. Use bomb help.\n");return 2;}
    for(i=0;i<TEST_COUNT;++i){
        out("Testing: ");out(tests[i].name);out("\n");
        rc=tests[i].run();label(tests[i].description,rc);
        if(rc==FAIL)failed=1;
        if(rc==SKIP)skipped=1;
    }
    if(failed)out("BOMB: FAILED\n");
    else if(skipped)out("BOMB: completed with skipped tests\n");
    else out("BOMB: PASS\n");
    return failed?1:skipped?2:0;
}
int main(int argc,char** argv){
    char input[32];int n;unsigned i;
    /* The test image explicitly selects this alternate boot executable. */
    if(getpid()==1 && argc>0 && same(argv[0],"/sbin/panic.prg"))
        return panic_test();
    if(argc==2&&same(argv[1],"--exec-child"))return 23;
    if(argc==2)return run(argv[1]);
    if(argc!=1){help();return 2;}
    help();
    if(isatty(0)<=0)return 0;
    out("\nSelect test (or all): ");
    n=read(0,input,sizeof(input)-1);
    if(n<=0)return 2;
    input[n]=0;
    for(i=0;i<(unsigned)n;++i)if(input[i]=='\r'||input[i]=='\n'){input[i]=0;break;}
    return run(input);
}
