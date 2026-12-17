#include "system1/mount.h"
#include "system1/unistd.h"
#include "system1/fcntl.h"
#include "system1/errno.h"
#include "../common/uutil.h"

int main(int argc, char** argv) {
    if (argc == 1) {
        char buffer[128];
        int fd = open("/proc/mounts", O_RDONLY), n;
        if (fd < 0) { perror("mount"); return 1; }
        while ((n = read(fd, buffer, sizeof(buffer))) > 0) write(1, buffer, (unsigned)n);
        close(fd);
        return n < 0;
    }
    int rw = argc == 4 && u_streq(argv[1], "-w");
    if (argc != 3 && !rw) { u_err("usage: mount [-w] [device path]\n"); return 1; }
    if ((rw ? mount_rw(argv[2], argv[3]) : mount(argv[1], argv[2])) < 0) { perror("mount"); return 1; }
    return 0;
}
