#ifndef SYSTEM1_SWAP_H
#define SYSTEM1_SWAP_H
#include "types.h"
#define SYSTEM1_SWAP_CAP 8u
#define SYSTEM1_SWAP_NAME_CAP 16u
#define SYS_SWAP_CONTROL 230u
#define SYS_SWAP_LIST 231u
#define SYSTEM1_SWAP_ON 1u
#define SYSTEM1_SWAP_OFF 2u
#define SYSTEM1_SWAP_MOVE 3u
typedef struct {
    char name[SYSTEM1_SWAP_NAME_CAP];
    uint32_t total_pages, used_pages;
} system1_swap_info_t;
#ifndef SYSTEM1_SWAP_KERNEL
int swapon(const char* device);
int swapoff(const char* device);
int swapmove(const char* source, const char* destination);
int swaplist(system1_swap_info_t* out, unsigned cap);
#endif
#endif
