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
    if (argc != 3) { u_err("usage: mount [device path]\n"); return 1; }
    if (mount(argv[1], argv[2]) < 0) { perror("mount"); return 1; }
    return 0;
}
