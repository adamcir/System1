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
#define SYS_USER_PASSWD 214u
#define SYS_USER_RENAME 215u
#define SYS_USER_SETUP_NEEDED 216u
#define SYS_USER_SETUP 217u
#define SYS_HOSTNAME_GET 218u
#define SYS_HOSTNAME_SET 219u
#define SYS_USER_HAS_PASSWORD 220u
#define SYS_ADMDO_EXEC 221u
#define SYSTEM1_PASSWORD_CAP 64u
typedef struct {
    uint32_t uid;
    char name[SYSTEM1_USER_NAME_CAP];
    char home[SYSTEM1_USER_HOME_CAP];
} system1_user_t;
int user_info(system1_user_t* out);
int user_list(system1_user_t* out, unsigned cap);
int user_login(const char* name, const char* password);
int user_passwd(const char* name, const char* old, const char* password);
int user_rename(const char* old, const char* name);
/* 0: no password, 1: password required (including unknown users). */
int user_has_password(const char* name);
int system_hostname(char* out, unsigned cap);
int system_set_hostname(const char* name);
/* Synchronous execution of a system command with root authorization. */
int admdo_exec(const char* path, char* const argv[], char* root_password);
int user_add(const char* name); /* 0 saved, 1 volatile, -1 error */
#endif
