#ifndef SYSTEM1_X86_64_USERMODE_H
#define SYSTEM1_X86_64_USERMODE_H
#include "types.h"

int usermode_init(void);
int usermode_exec(const char* path, char* const argv[], char* const envp[]);
/* Kernel-only, called after account_core_admin_auth. */
int usermode_admin_exec(const char* path, char* const argv[]);
int usermode_spawn(const char* path, char* const argv[], char* const envp[], const char* tty);
int usermode_kill(uint32_t pid);
int usermode_set_priority(uint32_t pid, uint32_t priority);
void usermode_pause(void);
void usermode_timer_tick(void);
int usermode_user_span(uintptr_t addr, uintptr_t size, int write);
void usermode_fault(uint32_t vector) __attribute__((noreturn));
void usermode_exit(int status) __attribute__((noreturn));

int usermode_start_init(const char* path);
int usermode_fork(void);
int usermode_replace(const char* path, char* const argv[], char* const envp[]);
int usermode_waitpid(int pid, int* status, unsigned options);
int usermode_spawn_session(const char* path, char* const argv[], char* const envp[], const char* tty);

#endif
