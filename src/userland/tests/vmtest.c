/* SPRG v2 integration test. Requires two prepared ATA swap devices. */
#include "system1/unistd.h"
#include "system1/fcntl.h"
#include "system1/swap.h"
#include "system1/stat.h"
#include "system1/wait.h"

#define PAGE 4096u
#define MAX_PAGES 16384u

static const unsigned char image[96u * 1024u] = {
    [0] = 17, [32768] = 23, [65536] = 35, [98303] = 47
};
static volatile unsigned char memory[MAX_PAGES * PAGE];
static unsigned char buffer[2u * PAGE] __attribute__((aligned(PAGE)));

static int fail(const char* message) {
    unsigned n = 0;
    while (message[n]) ++n;
    write(2, message, n);
    write(2, "\n", 1);
    return 1;
}

static unsigned char pattern(unsigned page) {
    return (unsigned char)(page % 251u + 1u);
}

static int image_ok(void) {
    const volatile unsigned char* data = image;
    return data[0] == 17 && data[32768] == 23 &&
           data[65536] == 35 && data[98303] == 47;
}

int main(void) {
    system1_swap_info_t areas[SYSTEM1_SWAP_CAP];
    struct stat executable;
    unsigned pages = 0;
    int pid, status, fd;
    if (stat("/sbin/vmtest.prg", &executable) < 0 || executable.st_size <= 65536u)
        return fail("VM TEST: executable size");
    if (!image_ok()) return fail("VM TEST: executable data");
    if (swapon("ata0") < 0) return fail("VM TEST: swapon");
    /* Stop shortly after real eviction, independent of available RAM. */
    for (; pages < MAX_PAGES; ++pages) {
        if (memory[pages * PAGE] != 0) return fail("VM TEST: BSS zero fill");
        memory[pages * PAGE] = pattern(pages);
        if ((pages % 32u) == 31u) {
            if (swaplist(areas, SYSTEM1_SWAP_CAP) != 1)
                return fail("VM TEST: swap list");
            if (areas[0].used_pages >= 16u) { ++pages; break; }
        }
    }
    if (pages == MAX_PAGES) return fail("VM TEST: no memory pressure");
    if (swapmove("ata0", "ata1") < 0 ||
        swaplist(areas, SYSTEM1_SWAP_CAP) != 1 || !areas[0].used_pages ||
        areas[0].name[3] != '1') return fail("VM TEST: live migration");
    pid = fork();
    if (pid < 0) return fail("VM TEST: fork under pressure");
    if (pid == 0) {
        for (unsigned i = 0; i < pages; i += 17u) {
            if (memory[i * PAGE] != pattern(i)) _exit(2);
            memory[i * PAGE] = 0;
        }
        _exit(image_ok() ? 0 : 3);
    }
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status))
        return fail("VM TEST: child COW");
    for (unsigned i = 0; i < pages; ++i)
        if (memory[i * PAGE] != pattern(i)) return fail("VM TEST: parent data");
    if (!image_ok()) return fail("VM TEST: executable reload");
    buffer[PAGE - 1u] = 1;
    buffer[PAGE] = 1;
    fd = open("/dev/zero", O_RDONLY);
    if (fd < 0 || read(fd, buffer + PAGE - 1u, 2u) != 2 ||
        close(fd) < 0 || buffer[PAGE - 1u] || buffer[PAGE])
        return fail("VM TEST: cross-page syscall buffer");
    write(1, "VM TEST PASS\n", 13);
    return 0;
}
