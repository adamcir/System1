#ifndef SYSTEM1_USER_H
#define SYSTEM1_USER_H
#include "types.h"
#define SYSTEM1_USER_CAP 16u
#define SYSTEM1_USER_NAME_CAP 16u
#define SYSTEM1_USER_HOME_CAP 40u
#define SYSTEM1_UID_NONE 0xffffffffu
#define SYS_USER_INFO 210u
#define SYS_USER_LIST 211u
#define SYS_USER_LOGIN 212u
#define SYS_USER_ADD 213u
typedef struct {
    uint32_t uid;
    char name[SYSTEM1_USER_NAME_CAP];
    char home[SYSTEM1_USER_HOME_CAP];
} system1_user_t;
int user_info(system1_user_t* out);
int user_list(system1_user_t* out, unsigned cap);
int user_login(const char* name);
int user_add(const char* name); /* 0 saved, 1 volatile, -1 error */
#endif
