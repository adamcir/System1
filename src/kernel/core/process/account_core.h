#ifndef SYSTEM1_ACCOUNT_CORE_H
#define SYSTEM1_ACCOUNT_CORE_H
#include "system1/user.h"
void account_core_init(void);
int account_core_lookup_uid(const char* name,uint32_t* uid);
uint32_t account_core_home_owner(const char* path);
int account_core_world(void);
int account_core_info(system1_user_t* out);
int account_core_list(system1_user_t* out, uint32_t cap);
int account_core_login(const char* name, const char* password);
int account_core_passwd(const char* name, const char* old, const char* password);
int account_core_rename(const char* old, const char* name);
int account_core_has_password(const char* name);
int account_core_admin_auth(const char* password);
int account_core_hostname(char* out, uint32_t cap);
int account_core_set_hostname(const char* name);
int account_core_add(const char* name);
#endif
