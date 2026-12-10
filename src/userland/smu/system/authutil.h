#ifndef SYSTEM1_SMU_AUTHUTIL_H
#define SYSTEM1_SMU_AUTHUTIL_H
#include "system1/user.h"
#include "system1/ioctl.h"
#include "../common/uutil.h"
static inline void auth_wipe(char* p,unsigned n) {
    volatile char* v=p;while(n--)*v++=0;
}
/* Read directly from the terminal key API; no echo, history or argv secrets.
 * Reject overlong input rather than silently accepting a truncated password. */
static inline int auth_read(const char* label,char* out,unsigned cap) {
    unsigned n=0,overflow=0;
    auth_wipe(out,cap);
    (void)ioctl(STDOUT_FILENO,TIOCSCOLOR,TTY_COLOR_WHITE);
    u_puts(label);
    for(;;){
        int k=ioctl(STDIN_FILENO,TIOCGETKEY,0);
        if(k<0||k==3){auth_wipe(out,cap);u_puts("\n");return -1;}
        if(k=='\n'||k=='\r'){u_puts("\n");break;}
        if(k=='\b'||k==127){if(overflow)--overflow;else if(n)out[--n]=0;continue;}
        if(k>=32&&k<127){if(n+1u<cap&&!overflow)out[n++]=(char)k;else ++overflow;}
    }
    if(overflow){auth_wipe(out,cap);u_err("Password too long.\n");return -1;}
    out[n]=0;return 0;
}
static inline int auth_new(char* password) {
    char confirm[SYSTEM1_PASSWORD_CAP];int rc=-1;
    if(auth_read("New password (8-63 characters): ",password,SYSTEM1_PASSWORD_CAP)<0)goto done;
    if(u_strlen(password)<8u){u_err("Password is too short.\n");goto done;}
    if(auth_read("Retype new password: ",confirm,sizeof(confirm))<0)goto done;
    if(!u_streq(password,confirm)){u_err("Passwords do not match.\n");goto done;}
    rc=0;
done:
    auth_wipe(confirm,sizeof(confirm));
    if(rc)auth_wipe(password,SYSTEM1_PASSWORD_CAP);
    return rc;
}
static inline void auth_saved(int rc,const char* msg) {
    if(rc<0)u_err("Operation failed (permission, input or storage error).\n");
    else{u_puts(msg);u_puts(rc?" (this boot only)\n":" (saved)\n");}
}
#endif
