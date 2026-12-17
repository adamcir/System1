#include "system1/mount.h"
#include "system1/errno.h"
#include "../common/uutil.h"

int main(int argc, char** argv) {
    if (argc != 2) { u_err("usage: umount path\n"); return 1; }
    if (umount(argv[1]) < 0) { perror("umount"); return 1; }
    return 0;
}
