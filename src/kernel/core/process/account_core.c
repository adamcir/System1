#include "account_core.h"
#include "process_core.h"
#include "posix_errno.h"
#include "password_core.h"
#include "group_core.h"
#define SHADOW "/etc/shadow"
#define ROUNDS 600000u
typedef struct { system1_user_t user; uint32_t revision; uint8_t salt[16],hash[32]; } record_t;
typedef struct { uint8_t magic[8]; uint32_t count; record_t records[SYSTEM1_USER_CAP]; uint8_t digest[32]; } database_t;
_Static_assert(sizeof(database_t)==1836u,"S1AUTH1 disk layout");
static database_t db;
static uint8_t seed[16],initialized,ready,world_mode;
static char hostname[32]="system1";
static uint32_t len(const char*s){uint32_t n=0;while(s[n])++n;return n;}
static void copy(char*d,const char*s){while((*d++=*s++)){}}
static int eq(const char*a,const char*b){while(*a&&*a==*b){++a;++b;}return *a==*b;}
static int same(const uint8_t*a,const uint8_t*b,uint32_t n){uint8_t d=0;uint32_t i;for(i=0;i<n;++i)d|=a[i]^b[i];return d==0;}
static int valid(const char*s){uint32_t n=0;if(!s||*s<'a'||*s>'z')return 0;while(*s){char c=*s++;if(++n>=SYSTEM1_USER_NAME_CAP)return 0;if(!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return 0;}return 1;}
static int valid_host(const char*s){uint32_t n=0;if(!s||!*s)return 0;while(*s){char c=*s++;if(++n>=sizeof(hostname))return 0;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='.'||c=='_'))return 0;}return 1;}
static record_t* find_name(const char*s){uint32_t i;for(i=0;i<db.count;++i)if(eq(db.records[i].user.name,s))return &db.records[i];return 0;}
static record_t* find_uid(uint32_t uid){uint32_t i;for(i=0;i<db.count;++i)if(db.records[i].user.uid==uid)return &db.records[i];return 0;}
static int home_taken(const char* name){uint32_t i;for(i=1u;i<db.count;++i)if(eq(db.records[i].user.home+6,name))return 1;return 0;}
static void insert(const char*name){record_t*r=&db.records[db.count];password_wipe(r,sizeof(*r));r->user.uid=db.count?999u+db.count:0u;copy(r->user.name,name);if(!db.count)copy(r->user.home,"/root");else{copy(r->user.home,"/home/");copy(r->user.home+6,name);}++db.count;}
static void digest(uint8_t out[32]){password_sha256(&db,sizeof(db)-sizeof(db.digest),out);}
static int persist(void){digest(db.digest);if(!fs_core_is_writable())return 1;return fs_core_store_shadow(&db,sizeof(db))==FS_OK?0:-POSIX_EIO;}
static int verify(const record_t*r,const char*password){uint8_t hash[32];int ok;password_pbkdf2(password,len(password),r?r->salt:seed,ROUNDS,hash);ok=r&&r->revision&&same(hash,r->hash,32);password_wipe(hash,sizeof(hash));return ok;}
static int set_password(record_t*r,const char*password){uint8_t material[24],hash[32];uint32_t i,rev=r->revision+1u,uid=r->user.uid;if(len(password)<8u||len(password)>=SYSTEM1_PASSWORD_CAP||!rev)return -POSIX_EINVAL;for(i=0;i<16;++i)material[i]=seed[i];for(i=0;i<4;++i){material[16+i]=(uint8_t)(uid>>(8*i));material[20+i]=(uint8_t)(rev>>(8*i));}password_sha256(material,sizeof(material),hash);for(i=0;i<16;++i)r->salt[i]=hash[i];password_pbkdf2(password,len(password),r->salt,ROUNDS,r->hash);r->revision=rev;password_wipe(hash,sizeof(hash));return 0;}
void account_core_init(void){
    char buf[512];uint32_t n=0,i=0,start,j;fs_stat_t st;uint8_t hash[32];int rc;
    if(initialized)return;
    initialized=1;
    if(fs_core_read_file("/etc/hostname",buf,sizeof(buf)-1,&n)==FS_OK){buf[n]=0;for(i=0;i<n&&buf[i]!='\n'&&buf[i]!='\r';++i){}buf[i]=0;if(valid_host(buf))copy(hostname,buf);}
    /* Explicit trusted WORLD/WARE image profile; no guest account or password.
       Do not enable this on a normal System/1 installation. */
    if(fs_core_read_file("/etc/authmode",buf,sizeof(buf)-1,&n)==FS_OK){
        buf[n]=0;for(i=0;i<n&&buf[i]!='\n'&&buf[i]!='\r';++i){}buf[i]=0;
        if(eq(buf,"world")){
            if(fs_core_stat(SHADOW,&st)!=FS_ERR_NOT_FOUND)return;
            password_wipe(&db,sizeof(db));copy((char*)db.magic,"S1AUTH1");insert("root");
            world_mode=ready=1;return;
        }
    }
    if(fs_core_read_file("/etc/authseed",(char*)seed,sizeof(seed),&n)!=FS_OK||n!=sizeof(seed))return;
    rc=fs_core_stat(SHADOW,&st);
    if(rc==FS_OK){
        if(st.size!=sizeof(db)||fs_core_read_file(SHADOW,(char*)&db,sizeof(db),&n)!=FS_OK||n!=sizeof(db))return;
        digest(hash);
        if(!same(db.magic,(const uint8_t*)"S1AUTH1",8)||!same(hash,db.digest,32)||db.count<2u||db.count>SYSTEM1_USER_CAP||db.records[0].user.uid!=0u){db.count=0;return;}
        for(i=0;i<db.count;++i){record_t*r=&db.records[i];if(r->user.name[SYSTEM1_USER_NAME_CAP-1]||r->user.home[SYSTEM1_USER_HOME_CAP-1]||!valid(r->user.name)||r->user.uid!=(i?999u+i:0u)){db.count=0;return;}for(j=0;j<i;++j)if(eq(db.records[j].user.name,r->user.name)){db.count=0;return;}}
        ready=1;
        if(fs_core_is_writable()){
            (void)fs_core_make_dir("/home");
            for(i=1u;i<db.count;++i)(void)fs_core_make_dir(db.records[i].user.home);
        }
        return;
    }
    if(rc!=FS_ERR_NOT_FOUND)return;
    password_wipe(&db,sizeof(db));copy((char*)db.magic,"S1AUTH1");insert("root");insert("guest");
    if(fs_core_read_file("/etc/users",buf,sizeof(buf)-1,&n)==FS_OK){buf[n]=0;i=0;while(i<n&&db.count<SYSTEM1_USER_CAP){start=i;while(i<n&&buf[i]!='\n'&&buf[i]!='\r')++i;if(i<n)buf[i++]=0;if(valid(buf+start)&&len(buf+start)<=8u&&!find_name(buf+start))insert(buf+start);}}
    ready=1;
    if(fs_core_is_writable()){
        (void)fs_core_make_dir("/home");
        for(i=1u;i<db.count;++i)(void)fs_core_make_dir(db.records[i].user.home);
    }
}
int account_core_info(system1_user_t*out){record_t*r;if(!ready)return -POSIX_EIO;r=find_uid(process_core_current()->uid);if(!r)return -POSIX_EPERM;*out=r->user;return 0;}
int account_core_list(system1_user_t*out,uint32_t cap){uint32_t i,n;if(!ready)return -POSIX_EIO;n=cap<db.count?cap:db.count;for(i=0;i<n;++i)out[i]=db.records[i].user;return (int)n;}
static int logon_allowed(void){process_t*p=process_core_current();return p->logon&&p->uid==SYSTEM1_UID_NONE&&p->session;}
int account_core_has_password(const char* name) {
    record_t* r; process_t* p=process_core_current();
    if(!ready)return -POSIX_EIO;
    r=find_name(name);
    if(!logon_allowed() && p->uid!=0u && (!r || r->user.uid!=p->uid))return -POSIX_EPERM;
    return !r || r->revision!=0u;
}
int account_core_login(const char*name,const char*password){process_t*p=process_core_current();record_t*r;if(!ready||!logon_allowed())return -POSIX_EPERM;r=find_name(name);if(!r){if(!world_mode)(void)verify(0,password);return -POSIX_EACCES;}if(r->revision ? !verify(r,password) : *password!=0)return -POSIX_EACCES;p->uid=r->user.uid;if(fs_core_change_dir(r->user.home)!=FS_OK)(void)fs_core_change_dir("/");return 0;}
int account_core_add(const char*name){int rc;if(!ready||world_mode||process_core_current()->uid!=0u)return -POSIX_EPERM;if(!valid(name)||len(name)>8u)return -POSIX_EINVAL;if(find_name(name)||home_taken(name))return -POSIX_EEXIST;if(db.count>=SYSTEM1_USER_CAP)return -POSIX_ENOSPC;insert(name);rc=persist();if(rc<0){--db.count;password_wipe(&db.records[db.count],sizeof(record_t));ready=0;return rc;}if(fs_core_is_writable()){(void)fs_core_make_dir("/home");(void)fs_core_make_dir(db.records[db.count-1].user.home);}return rc;}
int account_core_passwd(const char*name,const char*old,const char*password){record_t*r;record_t saved;int rc;uint32_t uid=process_core_current()->uid;if(!ready||world_mode)return -POSIX_EPERM;r=find_name(name);if(!r||(uid!=0u&&uid!=r->user.uid))return -POSIX_EPERM;if(uid!=0u||uid==r->user.uid){if(r->revision ? !verify(r,old) : *old!=0)return -POSIX_EACCES;}saved=*r;rc=set_password(r,password);if(rc==0){rc=persist();if(rc<0){*r=saved;ready=0;}}password_wipe(&saved,sizeof(saved));return rc;}
int account_core_rename(const char*old,const char*name){record_t*r;record_t saved;int rc;if(!ready||world_mode||process_core_current()->uid!=0u)return -POSIX_EPERM;r=find_name(old);if(!r)return -POSIX_ENOENT;if(r->user.uid==0u||!valid(name))return -POSIX_EINVAL;if(find_name(name))return -POSIX_EEXIST;saved=*r;password_wipe(r->user.name,sizeof(r->user.name));copy(r->user.name,name);rc=persist();if(rc<0){*r=saved;ready=0;}password_wipe(&saved,sizeof(saved));return rc;}
int account_core_hostname(char*out,uint32_t cap){if(len(hostname)+1u>cap)return -POSIX_EINVAL;copy(out,hostname);return 0;}
int account_core_set_hostname(const char*name){uint32_t fd,n,w=0;int rc;if(process_core_current()->uid!=0u)return -POSIX_EPERM;if(!valid_host(name))return -POSIX_EINVAL;if(fs_core_is_writable()){if(fs_core_open("/etc/hostname",FS_O_WRONLY|FS_O_CREAT|FS_O_TRUNC,&fd)!=FS_OK)return -POSIX_EIO;n=len(name);rc=fs_core_write(fd,0,name,n,&w);(void)fs_core_close(fd);if(rc!=FS_OK||w!=n)return -POSIX_EIO;}copy(hostname,name);return fs_core_is_writable()?0:1;}

/* The only administrator is UID 0. No user can grant themselves this right
 * by setting their own password. A passwordless root account cannot authorize
 * an elevation by another account. WORLD has no non-root accounts. */
int account_core_admin_auth(const char* password) {
    process_t* p=process_core_current();
    record_t* root;
    if(!ready || p->uid==SYSTEM1_UID_NONE || !p->session ||
       !find_uid(p->uid)) return -POSIX_EPERM;
    if(p->uid==0u) return 0;
    root=find_uid(0u);
    if(world_mode || !group_core_admdo_allowed() || !root || !root->revision) return -POSIX_EPERM;
    return verify(root,password) ? 0 : -POSIX_EACCES;
}

int account_core_lookup_uid(const char* name,uint32_t* uid){
    record_t*r;if(!ready)return -POSIX_EIO;r=find_name(name);
    if(!r)return -POSIX_ENOENT;*uid=r->user.uid;return 0;
}
int account_core_world(void){return world_mode;}
uint32_t account_core_home_owner(const char* path){
    uint32_t i; if(!ready)return 0;
    for(i=1u;i<db.count;++i){
        const char*p=path,*h=db.records[i].user.home;
        while(*h&&*h==*p){++h;++p;}
        if(!*h&&(!*p||*p=='/'))return db.records[i].user.uid;
    }
    return 0;
}
