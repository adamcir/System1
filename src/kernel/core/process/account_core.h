#ifndef SYSTEM1_ACCOUNT_CORE_H
#define SYSTEM1_ACCOUNT_CORE_H
#include "system1/user.h"
void account_core_init(void);
int account_core_info(system1_user_t* out);
int account_core_list(system1_user_t* out, uint32_t cap);
int account_core_login(const char* name);
int account_core_add(const char* name);
#endif
