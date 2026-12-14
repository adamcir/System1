#include "system1/swap.h"
#include "system1/errno.h"
#include "../common/uutil.h"
int main(int argc, char** argv) {
    if (argc != 3) { u_err("usage: swapmove SOURCE DESTINATION\n"); return 2; }
    if (swapmove(argv[1], argv[2]) < 0) {
        perror("swapmove"); return 1;
    }
    u_puts("swapmove: OK\n");
    return 0;
}
