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

static unsigned char payload[6144];

static int test_rw_volume(const char* root, const char* device) {
    char path[128], dir[128], name[128];
    unsigned n = 0;
    while (root[n]) { path[n] = root[n]; dir[n] = root[n]; ++n; }
    const char file_suffix[] = "/keep.bin", dir_suffix[] = "/newdir";
    for (unsigned i = 0; i < sizeof(file_suffix); ++i) path[n+i] = file_suffix[i];
    for (unsigned i = 0; i < sizeof(dir_suffix); ++i) dir[n+i] = dir_suffix[i];
    if (mount_rw(device, root) < 0 || access(root, W_OK) < 0) return fail("WRITE TEST: mount/access");
    if (same(root, "/mnt/disk")) {
        char* args[] = {"/mnt/disk/echo.prg", "WRITE EXEC PASS", 0};
        if (system1_run(args[0], args, 0) != 0) return fail("WRITE TEST: execute on writable volume");
    }
    int fd = open(path, O_CREAT | O_RDWR | O_TRUNC);
    if (fd < 0) return fail("WRITE TEST: create");
    if (open(path, O_RDONLY) != -1 || errno != EBUSY || unlink(path) != -1 || errno != EBUSY)
        return fail("WRITE TEST: writer exclusion");
    for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = (unsigned char)(i % 251u);
    if (write(fd, payload, sizeof(payload)) != sizeof(payload) || lseek(fd, 7000, SEEK_SET) != 7000 ||
        write(fd, "X", 1) != 1 || close(fd) < 0) return fail("WRITE TEST: large and sparse write");
    if (system1_syscall(SYS_SYNC, 0, 0, 0, 0) != 0) return fail("WRITE TEST: sync");
    fd = open(path, O_WRONLY | O_APPEND);
    if (fd < 0 || write(fd, "Y", 1) != 1 || close(fd) < 0) return fail("WRITE TEST: append");
    fd = open(path, O_RDWR);
    if (fd < 0 || lseek(fd, 255, SEEK_SET) != 255 || write(fd, "Z", 1) != 1 || close(fd) < 0)
        return fail("WRITE TEST: overwrite");
    fd = open(path, O_RDONLY);
    if (fd < 0 || open(path, O_WRONLY) != -1 || errno != EBUSY ||
        unlink(path) != -1 || errno != EBUSY || close(fd) < 0) return fail("WRITE TEST: reader exclusion");
    if (mkdir(dir) < 0 || chdir(dir) < 0) return fail("WRITE TEST: mkdir");
    for (unsigned i = 0; i < 20; ++i) {
        name[0] = 'f'; name[1] = (char)('0' + i / 10u); name[2] = (char)('0' + i % 10u); name[3] = 0;
        fd = open(name, O_CREAT | O_WRONLY);
        if (fd < 0 || write(fd, "abc", 3) != 3 || close(fd) < 0) return fail("WRITE TEST: directory growth");
    }
    if (chdir("..") < 0 || rmdir(dir) != -1 || errno != ENOTEMPTY || chdir(dir) < 0)
        return fail("WRITE TEST: nonempty directory");
    for (unsigned i = 0; i < 20; ++i) {
        name[0] = 'f'; name[1] = (char)('0' + i / 10u); name[2] = (char)('0' + i % 10u); name[3] = 0;
        if (i == 0) {
            fd = open(name, O_WRONLY | O_TRUNC);
            struct stat st;
            if (fd < 0 || fstat(fd, &st) < 0 || st.st_size != 0 || close(fd) < 0)
                return fail("WRITE TEST: truncate");
        }
        if (unlink(name) < 0) return fail("WRITE TEST: unlink");
    }
    if (chdir("/root") < 0) return fail("WRITE TEST: leave directory");
    if (rmdir(dir) < 0) { perror("rmdir"); return fail("WRITE TEST: rmdir"); }
    if (umount(root) < 0) { perror("umount"); return fail("WRITE TEST: umount"); }
    if (mount(device, root) < 0) return fail("WRITE TEST: remount");
    fd = open(path, O_RDONLY);
    char bytes[4]; struct stat st;
    if (fd < 0 || fstat(fd, &st) < 0 || st.st_size != 7002u || lseek(fd, 254, SEEK_SET) != 254 ||
        read(fd, bytes, 3) != 3 || (unsigned char)bytes[0] != 3 || bytes[1] != 'Z' ||
        (unsigned char)bytes[2] != 5 || lseek(fd, 6143, SEEK_SET) != 6143 || read(fd, bytes, 2) != 2 ||
        (unsigned char)bytes[0] != (6143u % 251u) || bytes[1] || lseek(fd, 6999, SEEK_SET) != 6999 ||
        read(fd, bytes, 3) != 3 || bytes[0] || bytes[1] != 'X' || bytes[2] != 'Y' || close(fd) < 0)
        return fail("WRITE TEST: persisted data");
    if (umount(root) < 0) return fail("WRITE TEST: final unmount");
    return 0;
}

static int test_disk_full(void) {
    if (mount_rw("ata0p2", "/mnt/disk") < 0) return fail("WRITE TEST: full volume mount");
    int fd = open("/mnt/disk/small.txt", O_RDWR);
    struct stat st; char data[3];
    if (fd < 0 || write(fd, payload, sizeof(payload)) != -1 || errno != ENOSPC ||
        fstat(fd, &st) < 0 || st.st_size != 3u || lseek(fd, 0, SEEK_SET) != 0 ||
        read(fd, data, 3) != 3 || data[0] != 'o' || data[1] != 'l' || data[2] != 'd' ||
        close(fd) < 0 || umount("/mnt/disk") < 0) return fail("WRITE TEST: full disk rollback");
    return 0;
}

int main(int argc, char** argv) {
    if (argc == 2 && same(argv[1], "rw")) {
        if (test_rw_volume("/mnt/disk", "ata0p1") || test_rw_volume("/mnt/disk2", "ata0p3") || test_disk_full()) return 1;
        write(1, "WRITE TEST PASS\n", 16);
        return 0;
    }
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
