#include "system1/swap.h"
#include "system1/errno.h"
#include "../common/uutil.h"
int main(int argc, char** argv) {
    if (argc != 2) { u_err("usage: swapon DEVICE\n"); return 2; }
    if (swapon(argv[1]) < 0) {
        perror("swapon"); return 1;
    }
    u_puts("swapon: OK\n");
    return 0;
}
