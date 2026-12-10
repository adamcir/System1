#include "group_core.h"
#include "account_core.h"
#include "process_core.h"
#include "password_core.h"
#include "posix_errno.h"

#define GROUP_FILE "/etc/groups"
typedef struct {
    uint32_t magic,count;
    system1_group_t groups[SYSTEM1_GROUP_CAP];
    uint32_t primary[SYSTEM1_USER_CAP], members[SYSTEM1_USER_CAP];
    uint8_t digest[32];
} group_db_t;
static group_db_t db;
static int ready;
static int eq(const char*a,const char*b){while(*a&&*a==*b){++a;++b;}return *a==*b;}
static void copy(char*d,const char*s){while((*d++=*s++)){}}
static int slot(uint32_t uid){return uid==0u?0:uid>=1000u&&uid<999u+SYSTEM1_USER_CAP?(int)(uid-999u):-1;}
static int valid(const char*s){unsigned n=0;if(!s||*s<'a'||*s>'z')return 0;while(*s){char c=*s++;if(++n>=16u||!((c>='a'&&c<='z')||(c>='0'&&c<='9')||c=='_'||c=='-'))return 0;}return 1;}
static int find(const char*s){uint32_t i;for(i=0;i<db.count;++i)if(eq(db.groups[i].name,s))return (int)i;return -1;}
static void insert(const char*s){db.groups[db.count].gid=db.count;copy(db.groups[db.count].name,s);++db.count;}
static int persist(void){
    password_sha256(&db,sizeof(db)-32u,db.digest);
    if(!fs_core_is_writable())return 1;
    return fs_core_store_metadata(GROUP_FILE,&db,sizeof(db))==FS_OK?0:-POSIX_EIO;
}
void group_core_init(void){
    fs_stat_t st;uint32_t n=0,i,j;uint8_t hash[32];int rc;
    ready=0;
    rc=fs_core_stat(GROUP_FILE,&st);
    if(rc==FS_ERR_NOT_FOUND){
        password_wipe(&db,sizeof(db));db.magic=0x31524753u;
        insert("root");insert("users");insert("admdoers");
        for(i=1;i<SYSTEM1_USER_CAP;++i){db.primary[i]=1;db.members[i]=2;}
        ready=1;return;
    }
    if(rc!=FS_OK||st.size!=sizeof(db)||fs_core_read_file(GROUP_FILE,(char*)&db,sizeof(db),&n)!=FS_OK||n!=sizeof(db))return;
    password_sha256(&db,sizeof(db)-32u,hash);
    for(i=0;i<32u;++i)if(hash[i]!=db.digest[i])return;
    if(db.magic!=0x31524753u||db.count<3u||db.count>SYSTEM1_GROUP_CAP)return;
    for(i=0;i<db.count;++i){
        if(db.groups[i].gid!=i||db.groups[i].name[15]||!valid(db.groups[i].name))return;
        for(j=0;j<i;++j)if(eq(db.groups[i].name,db.groups[j].name))return;
    }
    if(!eq(db.groups[0].name,"root")||!eq(db.groups[1].name,"users")||!eq(db.groups[2].name,"admdoers"))return;
    for(i=1;i<SYSTEM1_USER_CAP;++i)
        if(!db.primary[i]||db.primary[i]>=db.count||(db.members[i]&1u)||
           (db.members[i]>>db.count))return;
    ready=1;
}
uint32_t group_core_gid(uint32_t uid){int i=slot(uid);return uid==0u?0u:ready&&i>0?db.primary[i]:1u;}
int group_core_exists(uint32_t gid){return ready&&gid<db.count;}
int group_core_member(uint32_t uid,uint32_t gid){
    int i=slot(uid);if(uid==0u)return gid==0u;
    return ready&&i>0&&gid>0&&gid<db.count&&
        (db.primary[i]==gid||(db.members[i]&(1u<<gid)));
}
int group_core_list(system1_group_t*out,uint32_t cap){uint32_t i,n;if(!ready)return -POSIX_EIO;n=cap<db.count?cap:db.count;for(i=0;i<n;++i)out[i]=db.groups[i];return (int)n;}
int group_core_info(const char*name,system1_membership_t*out){
    uint32_t uid;int i;
    if(!ready)return -POSIX_EIO;
    if(account_core_lookup_uid(name,&uid)<0)return -POSIX_ENOENT;
    i=slot(uid);if(i<0)return -POSIX_EINVAL;
    out->gid=group_core_gid(uid);out->mask=uid?db.members[i]|(1u<<out->gid):1u;return 0;
}
int group_core_add(const char*name){
    int rc;if(process_core_current()->uid!=0u||!ready||account_core_world())return -POSIX_EPERM;
    if(!valid(name))return -POSIX_EINVAL;
    if(find(name)>=0)return -POSIX_EEXIST;
    if(db.count>=SYSTEM1_GROUP_CAP)return -POSIX_ENOSPC;
    insert(name);rc=persist();
    if(rc<0){--db.count;password_wipe(&db.groups[db.count],sizeof(system1_group_t));}
    return rc;
}
int group_core_change(const char*name,const char*group,uint32_t op){
    uint32_t uid,oldp,oldm;int i,g,rc;
    if(process_core_current()->uid!=0u||!ready||account_core_world())return -POSIX_EPERM;
    if(account_core_lookup_uid(name,&uid)<0||(g=find(group))<0)return -POSIX_ENOENT;
    i=slot(uid);if(i<=0||g==0)return -POSIX_EPERM;
    oldp=db.primary[i];oldm=db.members[i];
    if(op==GROUP_JOIN)db.members[i]|=1u<<g;
    else if(op==GROUP_LEAVE){if(db.primary[i]==(uint32_t)g)return -POSIX_EINVAL;db.members[i]&=~(1u<<g);}
    else if(op==GROUP_PRIMARY){if(g==SYSTEM1_GID_ADMDOERS)return -POSIX_EINVAL;db.primary[i]=(uint32_t)g;}
    else return -POSIX_EINVAL;
    rc=persist();if(rc<0){db.primary[i]=oldp;db.members[i]=oldm;}return rc;
}
int group_core_admdo_allowed(void){
    uint32_t uid=process_core_current()->uid;
    return uid==0u||(!account_core_world()&&group_core_member(uid,SYSTEM1_GID_ADMDOERS));
}
