#include "fd_core.h"
#include "platform.h"
#include "fs_core.h"
#include "pseudo_fs.h"
#include "devfs.h"
#include "input.h"
#include "signals.h"
#include "posix.h"
#include "process_core.h"
#include "tty.h"
#include "module.h"
#include "usermode.h"
#include "display.h"
#include "system1/ioctl.h"

typedef struct {
    uint8_t used;
    uint16_t refs;
    fd_kind_t kind;
    uint32_t node_id;
    uint32_t offset;
    uint32_t flags;
} fd_description_t;

typedef struct {
    const char* buffer;
    uint32_t len;
    uint32_t cursor;
} fd_tty_line_t;

static fd_description_t g_descriptions[POSIX_OFD_CAP];
static uint8_t g_descriptions_initialized;
static uint16_t g_tty_line_row;
static uint16_t g_tty_line_col;
static uint8_t g_serial_color = 0xffu;
static int fd_is_terminal(const fd_description_t* desc);
static int fd_serial_terminal(const fd_description_t* desc);
static void fd_serial_text(const char* s);

static void fd_apply_color(int serial, uint8_t c, int force) {
    if (serial) {
        static const char* const ansi[] = {
            "\033[30m", "\033[34m", "\033[32m", "\033[36m",
            "\033[31m", "\033[35m", "\033[33m", "\033[37m",
            "\033[90m", "\033[94m", "\033[92m", "\033[96m",
            "\033[91m", "\033[95m", "\033[93m", "\033[97m"
        };
        if (force || g_serial_color != c) {
            if (g_serial_color == 0xffu) fd_serial_text("\033[?25h");
            fd_serial_text(ansi[c]);
            g_serial_color = c;
        }
    } else tty_set_color((tty_color_t)c);
}


static void fd_description_zero(fd_description_t* desc) {
    desc->used = 0u;
    desc->refs = 0u;
    desc->kind = FD_KIND_UNUSED;
    desc->node_id = 0u;
    desc->offset = 0u;
    desc->flags = 0u;
}

static void fd_descriptions_ensure_init(void) {
    uint32_t i;

    if (g_descriptions_initialized != 0u) return;
    for (i = 0u; i < POSIX_OFD_CAP; ++i) {
        fd_description_zero(&g_descriptions[i]);
    }
    g_descriptions_initialized = 1u;
}

static void fd_zero_entry(fd_entry_t* entry) {
    entry->used = 0u;
    entry->description_index = 0u;
}

void fd_core_table_reset(fd_table_t* table) {
    uint32_t i;

    if (table == 0) return;
    for (i = 0u; i < POSIX_FD_CAP; ++i) fd_zero_entry(&table->entries[i]);
    table->initialized = 0u;
    table->tty_color = (uint8_t)TTY_WHITE;
    table->serial_color = (uint8_t)TTY_WHITE;
}

static int fd_alloc_description(fd_kind_t kind, uint32_t node_id,
                                uint32_t flags, uint32_t offset) {
    uint32_t i;

    fd_descriptions_ensure_init();
    for (i = 0u; i < POSIX_OFD_CAP; ++i) {
        if (g_descriptions[i].used == 0u) {
            g_descriptions[i].used = 1u;
            g_descriptions[i].refs = 1u;
            g_descriptions[i].kind = kind;
            g_descriptions[i].node_id = node_id;
            g_descriptions[i].offset = offset;
            g_descriptions[i].flags = flags;
            return (int)i;
        }
    }
    return -1;
}

static fd_description_t* fd_description(fd_table_t* table, int fd) {
    uint32_t index;

    if (table == 0 || fd < 0 || fd >= (int)POSIX_FD_CAP ||
        table->entries[fd].used == 0u) {
        return 0;
    }

    index = table->entries[fd].description_index;
    if (index >= POSIX_OFD_CAP || g_descriptions[index].used == 0u) return 0;
    return &g_descriptions[index];
}

static int fd_assign_new_description(fd_table_t* table, int fd,
                                     fd_kind_t kind, uint32_t node_id,
                                     uint32_t flags, uint32_t offset) {
    int index;

    if (table == 0 || fd < 0 || fd >= (int)POSIX_FD_CAP) return -POSIX_EBADF;
    index = fd_alloc_description(kind, node_id, flags, offset);
    if (index < 0) return -POSIX_ENOSPC;

    table->entries[fd].used = 1u;
    table->entries[fd].description_index = (uint8_t)index;
    return 0;
}

void fd_core_table_init(fd_table_t* table) {
    if (table == 0) return;

    fd_descriptions_ensure_init();
    fd_core_table_reset(table);

    if (fd_assign_new_description(table, POSIX_STDIN_FILENO,
                                  FD_KIND_TTY_IN, 0u, 0u, 0u) < 0 ||
        fd_assign_new_description(table, POSIX_STDOUT_FILENO,
                                  FD_KIND_TTY_OUT, 0u, 0u, 0u) < 0 ||
        fd_assign_new_description(table, POSIX_STDERR_FILENO,
                                  FD_KIND_TTY_OUT, 0u, 0u, 0u) < 0) {
        fd_core_table_destroy(table);
        return;
    }

    table->initialized = 1u;
}

static int fd_release_entry(fd_table_t* table, int fd) {
    fd_description_t* desc;
    uint32_t index;
    int rc = 0;

    desc = fd_description(table, fd);
    if (desc == 0) return -POSIX_EBADF;

    index = table->entries[fd].description_index;
    fd_zero_entry(&table->entries[fd]);

    if (desc->refs > 0u) --desc->refs;
    if (desc->refs != 0u) return 0;

    if (desc->kind == FD_KIND_VFS) {
        rc = fs_core_close(desc->node_id);
    }
    fd_description_zero(&g_descriptions[index]);

    if (rc != FS_OK) {
        int err = fs_core_to_errno(rc);
        return -(err != 0 ? err : POSIX_EIO);
    }
    return 0;
}

void fd_core_table_destroy(fd_table_t* table) {
    uint32_t i;

    if (table == 0) return;
    for (i = 0u; i < POSIX_FD_CAP; ++i) {
        if (table->entries[i].used != 0u) {
            (void)fd_release_entry(table, (int)i);
        }
    }
    fd_core_table_reset(table);
}

int fd_core_table_clone(fd_table_t* dst, const fd_table_t* src) {
    uint32_t i;

    if (dst == 0 || src == 0 || src->initialized == 0u) return -POSIX_EINVAL;
    fd_core_table_reset(dst);

    for (i = 0u; i < POSIX_FD_CAP; ++i) {
        uint32_t index;

        if (src->entries[i].used == 0u) continue;
        index = src->entries[i].description_index;
        if (index >= POSIX_OFD_CAP || g_descriptions[index].used == 0u) {
            fd_core_table_destroy(dst);
            return -POSIX_EBADF;
        }

        dst->entries[i] = src->entries[i];
        ++g_descriptions[index].refs;
    }

    dst->initialized = 1u;
    return 0;
}

static fd_table_t* fd_current_table(void) {
    process_t* current = process_core_current();
    return (current != 0) ? &current->fd_table : 0;
}

void fd_core_init(void) {
    fd_table_t* table = fd_current_table();
    if (table != 0 && table->initialized == 0u) fd_core_table_init(table);
}

static void fd_core_ensure_init(void) {
    fd_core_init();
}

static int fd_to_errno(int rc) {
    int err;

    if (rc == FS_OK) return 0;
    err = fs_core_to_errno(rc);
    return -(err != 0 ? err : POSIX_EIO);
}

static int fd_valid(fd_table_t* table, int fd) {
    return fd_description(table, fd) != 0;
}

static int fd_find_free(fd_table_t* table, int start) {
    int fd;

    if (table == 0) return -1;
    for (fd = start; fd < (int)POSIX_FD_CAP; ++fd) {
        if (table->entries[fd].used == 0u) return fd;
    }
    return -1;
}

int fd_core_open(const char* path, uint32_t flags) {
    fd_table_t* table;
    uint32_t node_id = 0u;
    uint32_t offset = 0u;
    int fd;
    int index;
    int rc;

    fd_core_ensure_init();
    table = fd_current_table();
    if (table == 0) return -POSIX_EBADF;

    rc = fs_core_open(path, flags, &node_id);
    if (rc != FS_OK) return fd_to_errno(rc);

    if ((flags & FS_O_APPEND) != 0u) {
        rc = fs_core_size(node_id, &offset);
        if (rc != FS_OK) {
            (void)fs_core_close(node_id);
            return fd_to_errno(rc);
        }
    }

    fd = fd_find_free(table, 0);
    if (fd < 0) {
        (void)fs_core_close(node_id);
        return -POSIX_ENOSPC;
    }

    index = fd_alloc_description(FD_KIND_VFS, node_id, flags, offset);
    if (index < 0) {
        (void)fs_core_close(node_id);
        return -POSIX_ENOSPC;
    }

    table->entries[fd].used = 1u;
    table->entries[fd].description_index = (uint8_t)index;
    return fd;
}

int fd_core_close(int fd) {
    fd_table_t* table;

    fd_core_ensure_init();
    table = fd_current_table();
    if (fd_valid(table, fd) == 0) return -POSIX_EBADF;
    return fd_release_entry(table, fd);
}

static int fd_serial_terminal(const fd_description_t* desc);
static int fd_serial_readline(char* out, uint32_t cap) {
    uint32_t n = 0u;
    if (!cap) return 0;
    for (;;) {
        int k = input_take_serial_key();
        if (k == KEY_NONE) {
            usermode_pause();
            continue;
        }
        if (k == '\n' || k == 3) {
            if (k == 3) { usermode_terminal_interrupt(1); n = 0u; }
            smod_serial_write('\n');
            out[n] = 0;
            return (int)n;
        }
        if (k == '\b') {
            if (n) {
                --n;
                smod_serial_write('\b'); smod_serial_write(' '); smod_serial_write('\b');
            }
            continue;
        }
        if (k >= 32 && k < 127 && n + 1u < cap) {
            out[n++] = (char)k;
            smod_serial_write((char)k);
        }
    }
}

int fd_core_read(int fd, void* buffer, uint32_t count) {
    fd_table_t* table;
    fd_description_t* desc;
    uint32_t size = 0u;
    int rc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);

    if (desc == 0 || buffer == 0) return -POSIX_EBADF;
    if (count == 0u) return 0;

    if (desc->kind == FD_KIND_TTY_IN) {
        return tty_readline((char*)buffer, count);
    }

    if (desc->kind != FD_KIND_VFS) return -POSIX_EBADF;
    if ((desc->flags & FS_O_RDWR) == FS_O_WRONLY) return -POSIX_EBADF;

    if (fd == POSIX_STDIN_FILENO && fd_serial_terminal(desc))
        return fd_serial_readline((char*)buffer, count);

    rc = fs_core_read(desc->node_id, desc->offset, (char*)buffer, count, &size);
    if (rc != FS_OK) return fd_to_errno(rc);

    desc->offset += size;
    return (int)size;
}

int fd_core_write(int fd, const void* buffer, uint32_t count) {
    fd_table_t* table;
    fd_description_t* desc;
    uint32_t written = 0u;
    uint32_t i;
    int rc, serial = 0, terminal = 0;
    uint8_t selected = (uint8_t)TTY_WHITE;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);

    if (desc == 0 || buffer == 0) return -POSIX_EBADF;
    if (count == 0u) return 0;

    /* TIOCSCOLOR selects the process's output color until changed again.
       stderr is temporarily red; never reset stdout before each write. */
    if (desc->kind == FD_KIND_TTY_OUT) {
        const char* bytes = (const char*)buffer;
        selected = table->tty_color;
        fd_apply_color(0, fd == POSIX_STDERR_FILENO ? TTY_RED : selected, 0);
        for (i = 0u; i < count; ++i) tty_putc(bytes[i]);
        if (fd == POSIX_STDERR_FILENO) fd_apply_color(0, selected, 0);
        return (int)count;
    }

    if (desc->kind != FD_KIND_VFS) return -POSIX_EBADF;
    if ((desc->flags & FS_O_RDWR) == FS_O_RDONLY) return -POSIX_EBADF;

    if ((desc->flags & FS_O_APPEND) != 0u) {
        uint32_t file_size = 0u;
        rc = fs_core_size(desc->node_id, &file_size);
        if (rc != FS_OK) return fd_to_errno(rc);
        desc->offset = file_size;
    }

    terminal = fd_is_terminal(desc);
    if (terminal) {
        serial = fd_serial_terminal(desc);
        selected = serial ? table->serial_color : table->tty_color;
        fd_apply_color(serial, fd == POSIX_STDERR_FILENO ? TTY_RED : selected, 0);
    }
    rc = fs_core_write(desc->node_id, desc->offset,
                       (const char*)buffer, count, &written);
    if (terminal && fd == POSIX_STDERR_FILENO) fd_apply_color(serial, selected, 0);
    if (rc != FS_OK) return fd_to_errno(rc);

    desc->offset += written;
    return (int)written;
}

int fd_core_lseek(int fd, int offset, uint32_t whence) {
    fd_table_t* table;
    fd_description_t* desc;
    uint32_t file_size = 0u;
    int base;
    int next;
    int rc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);

    if (desc == 0 || desc->kind != FD_KIND_VFS) return -POSIX_EBADF;

    if (whence == FS_SEEK_SET) base = 0;
    else if (whence == FS_SEEK_CUR) base = (int)desc->offset;
    else if (whence == FS_SEEK_END) {
        rc = fs_core_size(desc->node_id, &file_size);
        if (rc != FS_OK) return fd_to_errno(rc);
        base = (int)file_size;
    } else return -POSIX_EINVAL;

    next = base + offset;
    if (next < 0) return -POSIX_EINVAL;

    desc->offset = (uint32_t)next;
    return next;
}

int fd_core_fstat(int fd, fs_stat_t* out_stat) {
    fd_table_t* table;
    fd_description_t* desc;
    int rc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);

    if (desc == 0 || out_stat == 0) return -POSIX_EBADF;

    if (desc->kind == FD_KIND_TTY_IN || desc->kind == FD_KIND_TTY_OUT) {
        out_stat->mode = 0020000u;
        out_stat->size = 0u;
        return 0;
    }

    if (desc->kind != FD_KIND_VFS) return -POSIX_EBADF;
    rc = fs_core_fstat(desc->node_id, out_stat);
    return (rc == FS_OK) ? 0 : fd_to_errno(rc);
}

int fd_core_dup(int oldfd) {
    fd_table_t* table;
    fd_description_t* desc;
    int newfd;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, oldfd);
    if (desc == 0) return -POSIX_EBADF;

    newfd = fd_find_free(table, 0);
    if (newfd < 0) return -POSIX_ENOSPC;

    table->entries[newfd] = table->entries[oldfd];
    ++desc->refs;
    return newfd;
}

int fd_core_dup2(int oldfd, int newfd) {
    fd_table_t* table;
    fd_description_t* desc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, oldfd);

    if (desc == 0) return -POSIX_EBADF;
    if (newfd < 0 || newfd >= (int)POSIX_FD_CAP) return -POSIX_EBADF;
    if (oldfd == newfd) return newfd;

    if (table->entries[newfd].used != 0u) {
        int rc = fd_release_entry(table, newfd);
        if (rc < 0) return rc;
    }

    table->entries[newfd] = table->entries[oldfd];
    ++desc->refs;
    return newfd;
}

/* A terminal opened by pathname must behave like standard TTY fds,
 * including ioctl(), isatty(), and userland I/O redirection.
 */
static int fd_is_terminal(const fd_description_t* desc) {
    uint32_t id;
    if (!desc) return 0;
    if (desc->kind == FD_KIND_TTY_IN || desc->kind == FD_KIND_TTY_OUT) return 1;
    if (desc->kind != FD_KIND_VFS || !PSEUDO_IS_FD(desc->node_id)) return 0;
    id = desc->node_id & ~PSEUDO_FD_TAG;
    return devfs_is_terminal(id);
}
static int fd_serial_terminal(const fd_description_t* desc) {
    return desc && desc->kind == FD_KIND_VFS && PSEUDO_IS_FD(desc->node_id) &&
           devfs_is_serial_terminal(desc->node_id & ~PSEUDO_FD_TAG);
}
static void fd_serial_text(const char* s) {
    while (*s) smod_serial_write(*s++);
}
static void fd_serial_redraw(const fd_tty_line_t* line) {
    uint32_t i;
    fd_serial_text("\033[u\033[J");
    for (i = 0u; i < line->len; ++i) smod_serial_write(line->buffer[i]);
    for (i = line->len; i > line->cursor; --i) fd_serial_text("\033[D");
}
/* ANSI terminals use UTF-8 rather than VGA font indices. Translate all
 * CP437 glyphs, including its graphical control-code range. */
static void fd_serial_glyph(uint8_t glyph) {
    static const uint16_t low[32] = {
        0x0020u, 0x263au, 0x263bu, 0x2665u, 0x2666u, 0x2663u, 0x2660u, 0x2022u,
        0x25d8u, 0x25cbu, 0x25d9u, 0x2642u, 0x2640u, 0x266au, 0x266bu, 0x263cu,
        0x25bau, 0x25c4u, 0x2195u, 0x203cu, 0x00b6u, 0x00a7u, 0x25acu, 0x21a8u,
        0x2191u, 0x2193u, 0x2192u, 0x2190u, 0x221fu, 0x2194u, 0x25b2u, 0x25bcu,
    };
    static const uint16_t high[128] = {
        0x00c7u, 0x00fcu, 0x00e9u, 0x00e2u, 0x00e4u, 0x00e0u, 0x00e5u, 0x00e7u,
        0x00eau, 0x00ebu, 0x00e8u, 0x00efu, 0x00eeu, 0x00ecu, 0x00c4u, 0x00c5u,
        0x00c9u, 0x00e6u, 0x00c6u, 0x00f4u, 0x00f6u, 0x00f2u, 0x00fbu, 0x00f9u,
        0x00ffu, 0x00d6u, 0x00dcu, 0x00a2u, 0x00a3u, 0x00a5u, 0x20a7u, 0x0192u,
        0x00e1u, 0x00edu, 0x00f3u, 0x00fau, 0x00f1u, 0x00d1u, 0x00aau, 0x00bau,
        0x00bfu, 0x2310u, 0x00acu, 0x00bdu, 0x00bcu, 0x00a1u, 0x00abu, 0x00bbu,
        0x2591u, 0x2592u, 0x2593u, 0x2502u, 0x2524u, 0x2561u, 0x2562u, 0x2556u,
        0x2555u, 0x2563u, 0x2551u, 0x2557u, 0x255du, 0x255cu, 0x255bu, 0x2510u,
        0x2514u, 0x2534u, 0x252cu, 0x251cu, 0x2500u, 0x253cu, 0x255eu, 0x255fu,
        0x255au, 0x2554u, 0x2569u, 0x2566u, 0x2560u, 0x2550u, 0x256cu, 0x2567u,
        0x2568u, 0x2564u, 0x2565u, 0x2559u, 0x2558u, 0x2552u, 0x2553u, 0x256bu,
        0x256au, 0x2518u, 0x250cu, 0x2588u, 0x2584u, 0x258cu, 0x2590u, 0x2580u,
        0x03b1u, 0x00dfu, 0x0393u, 0x03c0u, 0x03a3u, 0x03c3u, 0x00b5u, 0x03c4u,
        0x03a6u, 0x0398u, 0x03a9u, 0x03b4u, 0x221eu, 0x03c6u, 0x03b5u, 0x2229u,
        0x2261u, 0x00b1u, 0x2265u, 0x2264u, 0x2320u, 0x2321u, 0x00f7u, 0x2248u,
        0x00b0u, 0x2219u, 0x00b7u, 0x221au, 0x207fu, 0x00b2u, 0x25a0u, 0x00a0u,
    };
    uint16_t code = glyph < 32u ? low[glyph] : glyph == 127u ? 0x2302u :
                    glyph >= 128u ? high[glyph - 128u] : glyph;
    if (code < 128u) smod_serial_write((char)code);
    else if (code < 0x800u) {
        smod_serial_write((char)(0xc0u | (code >> 6)));
        smod_serial_write((char)(0x80u | (code & 63u)));
    } else {
        smod_serial_write((char)(0xe0u | (code >> 12)));
        smod_serial_write((char)(0x80u | ((code >> 6) & 63u)));
        smod_serial_write((char)(0x80u | (code & 63u)));
    }
}

static void fd_serial_number(unsigned n) {
    char digits[3];
    unsigned count = 0;
    do { digits[count++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (count) smod_serial_write(digits[--count]);
}

static void fd_serial_cursor(unsigned row, unsigned col) {
    fd_serial_text("\033[");
    fd_serial_number(row + 1u);
    smod_serial_write(';');
    fd_serial_number(col + 1u);
    smod_serial_write('H');
}

static void fd_serial_frame(const struct system1_tty_frame* frame) {
    static const uint8_t ansi_index[8] = {0, 4, 2, 6, 1, 5, 3, 7};
    unsigned last_attr = 0xffu;
    fd_serial_text("\033[?25l\033[?7l");
    for (unsigned row = 0u; row < TTY_SCREEN_ROWS; ++row) {
        if (!(frame->dirty_rows & (1u << row))) continue;
        fd_serial_cursor(row, 0u);
        for (unsigned col = 0u; col < TTY_SCREEN_COLS; ++col) {
            uint16_t cell = frame->cells[row * TTY_SCREEN_COLS + col];
            unsigned attr = (cell >> 8) & 0x7fu;
            if (attr != last_attr) {
                unsigned fg = (attr & 8u ? 90u : 30u) + ansi_index[attr & 7u];
                unsigned bg = 40u + ansi_index[(attr >> 4) & 7u];
                fd_serial_text("\033[0;");
                fd_serial_number(fg);
                smod_serial_write(';');
                fd_serial_number(bg);
                smod_serial_write('m');
                last_attr = attr;
            }
            fd_serial_glyph((uint8_t)cell);
        }
    }
    fd_serial_text("\033[0m\033[?7h");
    if (frame->cursor < TTY_SCREEN_CELLS) {
        fd_serial_cursor(frame->cursor / TTY_SCREEN_COLS, frame->cursor % TTY_SCREEN_COLS);
        fd_serial_text("\033[?25h");
    }
    g_serial_color = 0xffu;
}

static int fd_terminal_input(const fd_description_t* desc) {
    return desc && (desc->kind == FD_KIND_TTY_IN ||
        (desc->kind == FD_KIND_VFS && fd_is_terminal(desc) &&
         (desc->flags & FS_O_RDWR) != FS_O_WRONLY));
}

uint8_t fd_core_terminal_id(fd_table_t* table, int fd) {
    fd_description_t* desc = fd_description(table, fd);
    return fd_is_terminal(desc) ? (fd_serial_terminal(desc) ? 2u : 1u) : 0u;
}

int fd_core_isatty(int fd) {
    fd_table_t* table;
    fd_description_t* desc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);
    if (desc == 0) return -POSIX_EBADF;

    return fd_is_terminal(desc);
}

int fd_core_ioctl(int fd, uint32_t request, uint32_t arg) {
    fd_table_t* table;
    fd_description_t* desc;

    fd_core_ensure_init();
    table = fd_current_table();
    desc = fd_description(table, fd);

    if (desc == 0) return -POSIX_EBADF;
    if (!fd_is_terminal(desc)) {
        return -POSIX_ENOTTY;
    }

    if (request == TIOCSINTR) {
        if (!fd_terminal_input(desc) || arg > 1u) return -POSIX_EINVAL;
        usermode_set_interrupt_mode((int)arg);
        return 0;
    }

    if (request == TIOCSCREENINFO) {
        if (fd_serial_terminal(desc)) return TTY_SCREEN_ANSI;
        return display_has_renderer() ? (int)TTY_SCREEN_VGA : -POSIX_ENOTTY;
    }

    if (request == TIOCDRAWFRAME) {
        const struct system1_tty_frame* frame = (const struct system1_tty_frame*)(uintptr_t)arg;
        if (desc->kind != FD_KIND_TTY_OUT &&
            (desc->kind != FD_KIND_VFS || (desc->flags & FS_O_RDWR) == FS_O_RDONLY))
            return -POSIX_ENOTTY;
        if (!frame || frame->reserved || (frame->dirty_rows & ~TTY_SCREEN_ALL_ROWS) ||
            (frame->cursor >= TTY_SCREEN_CELLS && frame->cursor != TTY_CURSOR_HIDDEN))
            return -POSIX_EINVAL;
        if (fd_serial_terminal(desc)) { fd_serial_frame(frame); return 0; }
        return display_render_frame(frame) == 0 ? 0 : -POSIX_ENOTTY;
    }

    if (request == TIOCSCOLOR) {
        int serial = fd_serial_terminal(desc);
        if (arg > (uint32_t)TTY_WHITE) return -POSIX_EINVAL;
        if (serial) table->serial_color = (uint8_t)arg;
        else table->tty_color = (uint8_t)arg;
        fd_apply_color(serial, (uint8_t)arg, 1);
        return 0;
    }

    if (request == 0x5302u || request == 0x5306u) {
        int key;

        if (!fd_terminal_input(desc)) return -POSIX_ENOTTY;
        for (;;) {
            if (fd_serial_terminal(desc)) key = input_take_serial_key();
            else { input_poll(); key = input_take_key(); }
            if (key == KEY_NONE) {
                if (request == 0x5306u) return KEY_NONE;
                usermode_pause();
                continue;
            }
            if (key == KEY_CTRL_ALT_DEL) {
                signal_raise(HW_RESET);
                continue;
            }
            if (key == 3) usermode_terminal_interrupt(fd_serial_terminal(desc));
            return key;
        }
    }

    if (request == 0x5303u) {
        if (!fd_terminal_input(desc)) return -POSIX_ENOTTY;
        if (fd_serial_terminal(desc)) fd_serial_text("\033[s");
        else {
            tty_get_cursor(&g_tty_line_row, &g_tty_line_col);
            tty_text_begin(g_tty_line_row, g_tty_line_col);
        }
        return 0;
    }

    if (request == 0x5304u) {
        const fd_tty_line_t* line = (const fd_tty_line_t*)(uintptr_t)arg;

        if (!fd_terminal_input(desc) || line == 0 || line->buffer == 0) {
            return -POSIX_EINVAL;
        }
        if (line->cursor > line->len) return -POSIX_EINVAL;

        if (fd_serial_terminal(desc)) {
            fd_apply_color(1, table->serial_color, 0);
            fd_serial_redraw(line);
        } else {
            fd_apply_color(0, table->tty_color, 0);
            tty_line_redraw(line->buffer, line->len, line->cursor,
                             g_tty_line_row, g_tty_line_col);
        }
        return 0;
    }

    if (request == 0x5305u) {
        if (desc->kind != FD_KIND_TTY_OUT &&
            (desc->kind != FD_KIND_VFS || (desc->flags & FS_O_RDWR) == FS_O_RDONLY))
            return -POSIX_ENOTTY;
        if (fd_serial_terminal(desc)) {
            fd_serial_text("\033[0m\033[2J\033[H");
            table->serial_color = (uint8_t)TTY_WHITE;
            fd_apply_color(1, table->serial_color, 1);
        } else {
            tty_clear();
            table->tty_color = (uint8_t)TTY_WHITE;
            fd_apply_color(0, table->tty_color, 0);
        }
        return 0;
    }

    return -POSIX_ENOTTY;
}
