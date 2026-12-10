#ifndef SYSTEM1_SMU_TASK_UTIL_H
#define SYSTEM1_SMU_TASK_UTIL_H
#include "system1/task.h"
#include "system1/errno.h"
#include "../common/uutil.h"

static inline void task_num(unsigned n) {
    char b[12]; unsigned i = 0u;
    do { b[i++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (i) (void)write(STDOUT_FILENO, &b[--i], 1u);
}
static inline int task_parse(const char* s, unsigned* out) {
    unsigned n = 0u;
    if (!s || !*s) return -1;
    while (*s) {
        unsigned d;
        if (*s < '0' || *s > '9') return -1;
        d = (unsigned)(*s++ - '0');
        if (n > (0xffffffffu - d) / 10u) return -1;
        n = n * 10u + d;
    }
    *out = n;
    return 0;
}
static inline void task_error(const char* command) {
    u_err(command);
    if (errno == ENOSYS) u_err(": scheduler unavailable on this architecture\n");
    else if (errno == EPERM) u_err(": operation not permitted\n");
    else if (errno == ESRCH) u_err(": no such process\n");
    else u_err(": operation failed\n");
}
static inline const char* task_state(unsigned state) {
    switch (state) {
        case SYSTEM1_TASK_RUNNABLE: return "READY";
        case SYSTEM1_TASK_RUNNING: return "RUN";
        case SYSTEM1_TASK_BLOCKED: return "WAIT";
        case SYSTEM1_TASK_ZOMBIE: return "ZOMBIE";
        default: return "?";
    }
}
static inline const char* task_base(const char* s) {
    const char* base = s;
    while (*s) { if (*s++ == '/') base = s; }
    return base;
}
static inline unsigned task_name_len(const char* s) {
    unsigned n = u_strlen(s);
    return u_ends_prg(s) ? n - 4u : n;
}
static inline int task_matches(const char* a, const char* b) {
    unsigned i, n;
    a = task_base(a); b = task_base(b);
    n = task_name_len(a);
    if (n != task_name_len(b)) return 0;
    for (i = 0u; i < n; ++i) if (a[i] != b[i]) return 0;
    return 1;
}
static inline void task_col_num(unsigned n, unsigned width) {
    unsigned i = 1u, x = n;
    while (x >= 10u) { x /= 10u; ++i; }
    task_num(n);
    while (i++ < width) u_puts(" ");
    u_puts(" ");
}
static inline void task_col_text(const char* s, unsigned width) {
    unsigned i = u_strlen(s);
    u_puts(s);
    while (i++ < width) u_puts(" ");
    u_puts(" ");
}
#endif
