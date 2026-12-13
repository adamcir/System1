#ifndef SYSTEM1_WAIT_H
#define SYSTEM1_WAIT_H
#include "system1/unistd.h"
#define WNOHANG 1u
#define WIFEXITED(s) (((s) & 127) == 0)
#define WEXITSTATUS(s) (((s) >> 8) & 255)
#define WIFSIGNALED(s) (((s) & 127) != 0)
#define WTERMSIG(s) ((s) & 127)
#endif
