#ifndef SYSTEM1_PERMISSIONS_H
#define SYSTEM1_PERMISSIONS_H
#include "types.h"
#define SYSTEM1_GROUP_CAP 16u
#define SYSTEM1_GID_ROOT 0u
#define SYSTEM1_GID_USERS 1u
#define SYSTEM1_GID_ADMDOERS 2u
#define SYSTEM1_ID_KEEP 0xffffffffu
#define SYS_GROUP_LIST 222u
#define SYS_GROUP_INFO 223u
#define SYS_GROUP_ADD 224u
#define SYS_GROUP_CHANGE 225u
#define SYS_FILE_PERM 226u
#define SYS_FILE_CHMOD 227u
#define SYS_FILE_CHOWN 228u
#define SYS_ADMDO_ALLOWED 229u
#define GROUP_JOIN 1u
#define GROUP_LEAVE 2u
#define GROUP_PRIMARY 3u
typedef struct { uint32_t gid; char name[16]; } system1_group_t;
typedef struct { uint32_t uid,gid,mode; } system1_file_perm_t;
typedef struct { uint32_t gid,mask; } system1_membership_t;
int group_list(system1_group_t* out,unsigned cap);
int group_info(const char* user,system1_membership_t* out);
int group_add(const char* name);
int group_change(const char* user,const char* group,unsigned op);
int file_perm(const char* path,system1_file_perm_t* out);
/* Metadata of the named object, without following a final symlink. */
int file_lperm(const char* path,system1_file_perm_t* out);
int file_chmod(const char* path,unsigned mode);
int file_chown(const char* path,unsigned uid,unsigned gid);
int admdo_allowed(void);
#endif
