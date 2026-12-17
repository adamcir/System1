#include "system1/unistd.h"
#include "system1/mount.h"
#include "system1/fcntl.h"
#include "system1/errno.h"
#include "system1/stat.h"
#include "system1/dirent.h"

static int same(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int verify_file(const char* path) {
    char data[4];
    struct stat st;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    int ok = fstat(fd, &st) == 0 && st.st_size == 1536u &&
        lseek(fd, 510, SEEK_SET) == 510 && read(fd, data, 4) == 4 &&
        data[0] == 'A' && data[1] == 'A' && data[2] == 'B' && data[3] == 'B' &&
        lseek(fd, 1022, SEEK_SET) == 1022 && read(fd, data, 4) == 4 &&
        data[0] == 'B' && data[1] == 'B' && data[2] == 'C' && data[3] == 'C' &&
        lseek(fd, 0, SEEK_SET) == 0 && read(fd, data, 4) == 4 &&
        data[0] == 'A' && data[3] == 'A';
    return close(fd) == 0 && ok;
}

static int verify_listing(const char* path) {
    struct dirent entries[64];
    int count = getdents(path, entries, 64);
    for (int i = 0; i < count; ++i)
        if (same(entries[i].d_name, "subdir") && entries[i].d_type == DT_DIR) return 1;
    return 0;
}

static int fail(const char* msg) {
    unsigned n = 0;
    while (msg[n]) ++n;
    write(2, msg, n);
    write(2, "\n", 1);
    return 1;
}

int main(void) {
    int a, b;
    char byte, cwd[128];
    struct stat st;
    char* args[] = {"/mnt/disk/echo.prg", "MOUNT EXEC PASS", 0};
    if (mount("ata0p2", "/mnt/disk") != -1 || errno != EINVAL)
        return fail("MOUNT TEST: invalid FAT12 geometry");
    if (mount("/dev/ata0p1", "/mnt/disk") < 0 || mount("ata0p3", "/mnt/disk2") < 0)
        return fail("MOUNT TEST: mount failed");
    if (!verify_listing("/mnt/disk") || !verify_listing("/mnt/disk2") ||
        !verify_file("/mnt/disk/subdir/long data.bin") || !verify_file("/mnt/disk2/subdir/long data.bin"))
        return fail("MOUNT TEST: directories or cluster chain");
    if (mount("ata0p1", "/mnt/disk2") != -1 || errno != EBUSY)
        return fail("MOUNT TEST: duplicate mount");
    a = open("/mnt/disk/text.txt", O_RDONLY);
    b = open("/mnt/disk2/text.txt", O_RDONLY);
    if (a < 0 || b < 0 || read(a, &byte, 1) != 1 || byte != 'A' ||
        read(b, &byte, 1) != 1 || byte != 'B' || read(a, &byte, 1) != 1 || byte != 'a')
        return fail("MOUNT TEST: independent handles");
    if (fstat(b, &st) < 0 || st.st_size != 2 || stat("/etc/kernel.cfg", &st) < 0)
        return fail("MOUNT TEST: stat/root isolation");
    if (umount("/mnt/disk") != -1 || errno != EBUSY)
        return fail("MOUNT TEST: unmount open file");
    if (open("/mnt/disk/text.txt", O_WRONLY) != -1 || errno != EROFS ||
        mkdir("/mnt/disk/new") != -1 || errno != EROFS)
        return fail("MOUNT TEST: read-only policy");
    if (close(a) < 0 || close(b) < 0) return fail("MOUNT TEST: close");
    if (chdir("/mnt/disk") < 0 || !getcwd(cwd, sizeof(cwd)) ||
        !same(cwd, "/mnt/disk")) return fail("MOUNT TEST: cwd");
    a = open("text.txt", O_RDONLY);
    if (a < 0 || read(a, &byte, 1) != 1 || byte != 'A' || close(a) < 0)
        return fail("MOUNT TEST: relative path");
    if (umount("/mnt/disk") != -1 || errno != EBUSY || chdir("..") < 0)
        return fail("MOUNT TEST: unmount working directory");
    if (system1_run(args[0], args, 0) != 0) return fail("MOUNT TEST: exec");
    if (umount("/mnt/disk") < 0 || umount("/mnt/disk2") < 0 ||
        stat("/mnt/disk/text.txt", &st) != -1 || errno != ENOENT)
        return fail("MOUNT TEST: unmount and restore directory");
    if (mount("ata0p1", "/mnt/disk") < 0 || umount("/mnt/disk") < 0)
        return fail("MOUNT TEST: remount");
    write(1, "MOUNT TEST PASS\n", 16);
    return 0;
}
