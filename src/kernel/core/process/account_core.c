#include "account_core.h"
#include "process_core.h"
#include "posix_errno.h"

#define ACCOUNT_FILE "/etc/users"
static system1_user_t accounts[SYSTEM1_USER_CAP];
static uint32_t count;
static uint8_t initialized;
static uint32_t length(const char* s) {
    uint32_t n = 0u; while (s[n]) ++n; return n;
}
static void copy(char* d, const char* s) { while ((*d++ = *s++)) {} }
static int equal(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; } return *a == *b;
}
static int valid(const char* s) {
    uint32_t n = 0u;
    if (!s || *s < 'a' || *s > 'z') return 0;
    while (*s) {
        char c = *s++;
        if (++n >= SYSTEM1_USER_NAME_CAP) return 0;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return 0;
    }
    return 1;
}
static system1_user_t* find_name(const char* s) {
    uint32_t i; for (i = 0u; i < count; ++i) if (equal(accounts[i].name,s)) return &accounts[i];
    return 0;
}
static void insert(const char* name) {
    system1_user_t* u = &accounts[count];
    u->uid = count ? 999u + count : 0u;
    copy(u->name, name);
    if (!count) copy(u->home, "/root");
    else { copy(u->home, "/home/"); copy(u->home + 6u, name); }
    ++count;
}
void account_core_init(void) {
    char buf[512]; uint32_t n = 0u, i = 0u, start;
    if (initialized) return;
    initialized = 1u;
    insert("root"); insert("guest");
    if (fs_core_read_file(ACCOUNT_FILE, buf, sizeof(buf)-1u, &n) != FS_OK) return;
    buf[n] = 0;
    while (i < n && count < SYSTEM1_USER_CAP) {
        start = i;
        while (i < n && buf[i] != '\n' && buf[i] != '\r') ++i;
        if (i < n) buf[i++] = 0;
        if (valid(buf+start) && !find_name(buf+start)) insert(buf+start);
    }
}
int account_core_info(system1_user_t* out) {
    uint32_t i, uid = process_core_current()->uid;
    for (i = 0u; i < count; ++i) if (accounts[i].uid == uid) { *out = accounts[i]; return 0; }
    return -POSIX_EPERM;
}
int account_core_list(system1_user_t* out, uint32_t cap) {
    uint32_t i, n = cap < count ? cap : count;
    for (i = 0u; i < n; ++i) out[i] = accounts[i];
    return (int)n;
}
int account_core_login(const char* name) {
    process_t* p = process_core_current();
    system1_user_t* u;
    if (!p->logon || p->uid != SYSTEM1_UID_NONE || !p->session) return -POSIX_EPERM;
    u = find_name(name);
    if (!u) return -POSIX_ENOENT;
    p->uid = u->uid;
    if (fs_core_change_dir(u->home) != FS_OK) (void)fs_core_change_dir("/");
    return 0;
}
int account_core_add(const char* name) {
    uint32_t fd, size = 0u, wrote = 0u, n;
    char line[SYSTEM1_USER_NAME_CAP + 2u];
    int persistent = 0;
    if (process_core_current()->uid != 0u) return -POSIX_EPERM;
    if (!valid(name)) return -POSIX_EINVAL;
    if (find_name(name)) return -POSIX_EEXIST;
    if (count >= SYSTEM1_USER_CAP) return -POSIX_ENOSPC;
    /* Append to the writable FAT12 profile; ISO accounts remain in RAM.
       Start with newline to handle a file lacking a trailing newline. */
    if (fs_core_is_writable() &&
        fs_core_open(ACCOUNT_FILE, FS_O_WRONLY | FS_O_CREAT, &fd) == FS_OK) {
        line[0] = '\n'; copy(line+1, name);
        n = length(name) + 1u; line[n++] = '\n';
        if (fs_core_size(fd, &size) == FS_OK && size + n < 512u &&
            fs_core_write(fd, size, line, n, &wrote) == FS_OK && wrote == n)
            persistent = 1;
        (void)fs_core_close(fd);
    }
    insert(name);
    if (fs_core_is_writable()) {
        (void)fs_core_make_dir("/home");
        (void)fs_core_make_dir(accounts[count-1u].home);
    }
    return persistent ? 0 : 1;
}
