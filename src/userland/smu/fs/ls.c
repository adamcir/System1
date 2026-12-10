#include "system1/dirent.h"
#include "system1/stat.h"
#include "system1/ioctl.h"
#include "../system/permutil.h"
#include "system1/unistd.h"

#define LS_CAP 64u
static int g_all, g_almost_all, g_long, g_dir_only, g_color;

static void color(unsigned c) {
    if (g_color) (void)ioctl(STDOUT_FILENO, TIOCSCOLOR, c);
}
static void num(unsigned n) {
    char b[12];
    unsigned i = 0u;
    do { b[i++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (i) (void)write(STDOUT_FILENO, &b[--i], 1u);
}
static int is_script(const char* name) {
    unsigned n=u_strlen(name);
    return n>=4u && u_streq(name+n-4u,".msh");
}
static unsigned item_color(unsigned char type, unsigned mode, const char* name) {
    if (type == DT_LNK) return TTY_COLOR_LIGHT_BLUE;
    if (type == DT_DIR) return TTY_COLOR_BLUE;
    if (type == DT_REG && ((mode & 0111u) || (is_script(name) && (mode & 0444u))))
        return TTY_COLOR_LIGHT_GREEN;
    return TTY_COLOR_WHITE;
}
static void print_item(const char* name, unsigned char type, const char* dir) {
    char path[128], target[128];
    struct stat st;
    system1_file_perm_t v;
    int have_path, have_stat=0, have_perm=0, target_len=-1;
    unsigned mode=0u;
    have_path=(dir ? u_join3(path,sizeof(path),dir,"/",name) :
                     u_copy(path,sizeof(path),name)) == 0;
    if(have_path) {
        if(type==DT_LNK || !dir)target_len=readlink(path,target,sizeof(target));
        if(target_len>=0 && (unsigned)target_len<sizeof(target)){
            target[target_len]=0;
            type=DT_LNK;
        }else target_len=-1;
        if(type==DT_LNK){
            if(g_long)have_perm=file_lperm(path,&v)==0;
        }else{
            have_stat=stat(path,&st)==0;
            if(have_stat){
                mode=st.st_mode&0777u;
                if(S_ISDIR(st.st_mode))type=DT_DIR;
                else if(S_ISREG(st.st_mode))type=DT_REG;
            }
            if(g_long)have_perm=file_perm(path,&v)==0;
        }
    }
    if(have_perm)mode=v.mode;
    color(TTY_COLOR_WHITE);
    if(g_long) {
        unsigned bit;char c;
        u_puts(type==DT_LNK ? "l" : type==DT_DIR ? "d" :
               have_stat && S_ISCHR(st.st_mode) ? "c" :
               have_stat && S_ISBLK(st.st_mode) ? "b" : "-");
        for(bit=0u;bit<9u;++bit){
            c=have_perm?((mode&(1u<<(8u-bit)))?"rwx"[bit%3u]:'-'):'?';
            (void)write(STDOUT_FILENO,&c,1u);
        }
        u_puts(" ");
        if(have_perm){perm_uid_name(v.uid);u_puts(" ");perm_gid_name(v.gid);}
        else u_puts("? ?");
        u_puts(" ");
        if(type==DT_LNK && target_len>=0)num((unsigned)target_len);
        else if(have_stat)num(st.st_size);
        else u_puts("?");
        u_puts(" ");
    }
    color(item_color(type,mode,name));
    u_puts(name);
    if(type==DT_DIR && *name && name[u_strlen(name)-1u]!='/')u_puts("/");
    if(type==DT_LNK){
        color(TTY_COLOR_WHITE);u_puts(" -> ");
        color(TTY_COLOR_LIGHT_BLUE);
        u_puts(target_len>=0?target:"?");
    }
    color(TTY_COLOR_WHITE);
    u_puts("\n");
}
static int list_dir(const char* path) {
    struct dirent entries[LS_CAP];
    int count=getdents(path,entries,LS_CAP);
    int i,dot=0,dotdot=0;
    if(count<0){u_err("ls: cannot read ");u_err(path);u_err("\n");return 1;}
    /* Some filesystem drivers omit these entries, especially FAT12 root. */
    if(g_all){
        for(i=0;i<count;++i){
            if(u_streq(entries[i].d_name,"."))dot=1;
            if(u_streq(entries[i].d_name,".."))dotdot=1;
        }
        if(!dot)print_item(".",DT_DIR,path);
        if(!dotdot)print_item("..",DT_DIR,path);
    }
    for(i=0;i<count;++i){
        const char* name=entries[i].d_name;
        if(!g_all && name[0]=='.' &&
           (!g_almost_all || u_streq(name,".") || u_streq(name,"..")))continue;
        print_item(name,entries[i].d_type,path);
    }
    return 0;
}
static int list_path(const char* path,int header) {
    struct stat st;char target[128];
    /* Do not follow a symbolic link just to decide whether it is a directory.
       This also displays dangling links instead of returning "not found". */
    if(readlink(path,target,sizeof(target))>=0){
        if(header){u_puts(path);u_puts(":\n");}
        print_item(path,DT_LNK,0);return 0;
    }
    if(stat(path,&st)<0){u_err("ls: cannot access ");u_err(path);u_err("\n");return 1;}
    if(header){u_puts(path);u_puts(":\n");}
    if(S_ISDIR(st.st_mode)&&!g_dir_only)return list_dir(path);
    print_item(path,S_ISDIR(st.st_mode)?DT_DIR:DT_REG,0);
    return 0;
}
int main(int argc,char**argv,char**envp) {
    int first=1,i,rc=0;
    (void)envp;
    g_color=isatty(STDOUT_FILENO)>0;
    while(first<argc){
        const char*a=argv[first];unsigned j;
        if(u_streq(a,"--")){++first;break;}
        if(u_streq(a,"--color=never")){g_color=0;++first;continue;}
        if(u_streq(a,"--color=auto")){g_color=isatty(STDOUT_FILENO)>0;++first;continue;}
        if(a[0]!='-'||!a[1])break;
        for(j=1u;a[j];++j){
            if(a[j]=='a')g_all=1;
            else if(a[j]=='A')g_almost_all=1;
            else if(a[j]=='l')g_long=1;
            else if(a[j]=='d')g_dir_only=1;
            else if(a[j]=='1'||a[j]=='F'){}
            else{u_err("ls: usage: ls [-aAld1F] [--color=auto|never] [paths...]\n");return 2;}
        }
        ++first;
    }
    color(TTY_COLOR_WHITE);
    if(first==argc)rc=g_dir_only?list_path(".",0):list_dir(".");
    else for(i=first;i<argc;++i){
        if(i>first)u_puts("\n");
        if(list_path(argv[i],argc-first>1)!=0)rc=1;
    }
    color(TTY_COLOR_WHITE);
    return rc;
}
