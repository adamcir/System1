#include "system1/swap.h"
#include "system1/errno.h"
#include "../common/uutil.h"
int main(int argc, char** argv) {
    if (argc != 2) { u_err("usage: swapoff DEVICE\n"); return 2; }
    if (swapoff(argv[1]) < 0) {
        perror("swapoff"); return 1;
    }
    u_puts("swapoff: OK\n");
    return 0;
}
