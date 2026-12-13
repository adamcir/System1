#include "system1/unistd.h"
#include "system1/fcntl.h"
#include "system1/wait.h"
#include "system1/ioctl.h"

#define SERVICES 4
#define LINE_CAP 160
struct service { char tty[32], path[96]; int pid; };
static struct service services[SERVICES];
static unsigned count;
static unsigned length(const char* s){unsigned n=0;while(s[n])++n;return n;}
static void log_message(const char* s){(void)write(2,s,length(s));}
static int token(char** p,char* out,unsigned cap) {
    unsigned n=0;
    while(**p==' '||**p=='\t')++*p;
    while(**p&&**p!=' '&&**p!='\t'&&**p!='#'){
        if(n+1>=cap)return 0;
        out[n++]=*(*p)++;
    }
    out[n]=0;return n!=0;
}
static void line(char* p) {
    struct service* s;
    if(count==SERVICES)return;
    s=&services[count];
    if(!token(&p,s->tty,sizeof(s->tty))||!token(&p,s->path,sizeof(s->path)))return;
    if(s->tty[0]!='/'||s->path[0]!='/')return;
    while(*p==' '||*p=='\t')++p;
    if(*p&&*p!='#')return;
    ++count;
}
static void read_table(void){
    char buf[LINE_CAP],c;unsigned n=0;int over=0;
    int fd=open("/etc/inittab",O_RDONLY);
    if(fd<0){log_message("SInit: no inittab; no services configured\n");return;}
    while(read(fd,&c,1)==1){
        if(c=='\n'||c=='\r'){
            if(!over&&n){buf[n]=0;line(buf);}
            n=0;over=0;
        }else if(n+1<sizeof(buf))buf[n++]=c;
        else over=1;
    }
    if(!over&&n){buf[n]=0;line(buf);}
    close(fd);
}
int main(void){
    unsigned i;int pid,status;
    if(getpid()!=1)return 1;
    (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_LIGHT_GREEN);
    (void)write(STDOUT_FILENO,"System Init (SInit)\n",length("System Init (SInit)\n"));
    (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_WHITE);
    read_table();
    for(;;){
        while((pid=waitpid(-1,&status,WNOHANG))>0)
            for(i=0;i<count;++i)if(services[i].pid==pid)services[i].pid=0;
        for(i=0;i<count;++i){
            struct service* s=&services[i];
            char* args[]={s->path,0};
            char env[40]="TTY=";unsigned j=0,k=0;char* ev[]={env,0};
            if(s->pid>0||access(s->tty,F_OK)<0||access(s->path,X_OK)<0)continue;
            while(s->tty[j]){if(s->tty[j]=='/')k=j+1;++j;}
            for(j=0;s->tty[k]&&j+5<sizeof(env);++j,++k)env[4+j]=s->tty[k];
            env[4+j]=0;
            pid=init_session(s->path,args,ev,s->tty);
            if(pid>0)s->pid=pid;
        }
        sleep(1);
    }
}
