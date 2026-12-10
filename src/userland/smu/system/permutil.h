#ifndef SYSTEM1_SMU_PERMUTIL_H
#define SYSTEM1_SMU_PERMUTIL_H
#include "authutil.h"
#include "taskutil.h"
#include "system1/permissions.h"
static inline int perm_gid(const char*name,unsigned*out){
    system1_group_t list[SYSTEM1_GROUP_CAP];int i,n=group_list(list,SYSTEM1_GROUP_CAP);unsigned id;
    if(n<0)return -1;
    for(i=0;i<n;++i)if(u_streq(name,list[i].name)||(!task_parse(name,&id)&&id==list[i].gid)){*out=list[i].gid;return 0;}
    return -1;
}
static inline int perm_uid(const char*name,unsigned*out){
    system1_user_t list[SYSTEM1_USER_CAP];int i,n=user_list(list,SYSTEM1_USER_CAP);unsigned id;
    if(n<0)return -1;
    for(i=0;i<n;++i)if(u_streq(name,list[i].name)||(!task_parse(name,&id)&&id==list[i].uid)){*out=list[i].uid;return 0;}
    return -1;
}
static inline void perm_groups(unsigned mask){
    system1_group_t list[SYSTEM1_GROUP_CAP];int i,n=group_list(list,SYSTEM1_GROUP_CAP),first=1;
    for(i=0;i<n;++i)if(mask&(1u<<list[i].gid)){if(!first)u_puts(" ");u_puts(list[i].name);first=0;}
}
static inline void perm_gid_name(unsigned gid){
    system1_group_t list[SYSTEM1_GROUP_CAP];int i,n=group_list(list,SYSTEM1_GROUP_CAP);
    for(i=0;i<n;++i)if(list[i].gid==gid){u_puts(list[i].name);return;}
    task_num(gid);
}
static inline void perm_uid_name(unsigned uid){
    system1_user_t list[SYSTEM1_USER_CAP];int i,n=user_list(list,SYSTEM1_USER_CAP);
    for(i=0;i<n;++i)if(list[i].uid==uid){u_puts(list[i].name);return;}
    task_num(uid);
}
#endif
