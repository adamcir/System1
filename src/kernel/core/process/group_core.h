#ifndef SYSTEM1_GROUP_CORE_H
#define SYSTEM1_GROUP_CORE_H
#include "system1/permissions.h"
void group_core_init(void);
uint32_t group_core_gid(uint32_t uid);
int group_core_member(uint32_t uid,uint32_t gid);
int group_core_exists(uint32_t gid);
int group_core_list(system1_group_t* out,uint32_t cap);
int group_core_info(const char* name,system1_membership_t* out);
int group_core_add(const char* name);
int group_core_change(const char* name,const char* group,uint32_t op);
int group_core_admdo_allowed(void);
#endif
