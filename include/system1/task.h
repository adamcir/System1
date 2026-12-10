#ifndef SYSTEM1_TASK_H
#define SYSTEM1_TASK_H
#include "types.h"
#define SYSTEM1_TASK_CAP 64u
#define SYSTEM1_TASK_NAME_CAP 24u
#define SYSTEM1_TASK_PRIORITY_MAX 31u
#define SYSTEM1_TASK_PRIORITY_DEFAULT 15u
#define SYSTEM1_TASK_UNUSED 0u
#define SYSTEM1_TASK_RUNNABLE 1u
#define SYSTEM1_TASK_RUNNING 2u
#define SYSTEM1_TASK_BLOCKED 3u
#define SYSTEM1_TASK_ZOMBIE 4u
#define SYS_TASK_LIST 200u
#define SYS_TASK_KILL 201u
#define SYS_TASK_PRIORITY 202u
#define SYS_TASK_SPAWN 203u
#define SYS_TASK_TICKS 204u
#define SYS_TASK_YIELD 205u
typedef struct {
    uint32_t pid, ppid, state, priority, cpu_ticks;
    char name[SYSTEM1_TASK_NAME_CAP];
} system1_task_info_t;
#ifndef SYSTEM1_TASK_KERNEL
int task_list(system1_task_info_t* out, unsigned cap);
int task_kill(unsigned pid);
int task_set_priority(unsigned pid, unsigned priority);
int task_spawn(const char* path, char* const argv[], char* const envp[]);
unsigned task_ticks(void);
int task_yield(void);
#endif
#endif
