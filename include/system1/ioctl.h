#ifndef SYSTEM1_USER_IOCTL_H
#define SYSTEM1_USER_IOCTL_H

#include "types.h"

#define TIOCSCOLOR     0x5301u
#define TIOCGETKEY      0x5302u
#define TIOCLINEBEGIN   0x5303u
#define TIOCLINEREDRAW  0x5304u
#define TIOCCLEAR       0x5305u
#define TIOCPOLLKEY     0x5306u
#define TIOCSCREENINFO  0x5307u
#define TIOCDRAWFRAME   0x5308u
/* Per-process terminal interrupt: 1 = Ctrl+C interrupts, 0 = raw key. */
#define TIOCSINTR       0x5309u

#define TTY_SCREEN_VGA 1u
#define TTY_SCREEN_ANSI 2u
#define TTY_SCREEN_COLS 80u
#define TTY_SCREEN_ROWS 25u
#define TTY_SCREEN_CELLS (TTY_SCREEN_COLS * TTY_SCREEN_ROWS)
#define TTY_SCREEN_ALL_ROWS ((1u << TTY_SCREEN_ROWS) - 1u)
#define TTY_CURSOR_HIDDEN 0xffffu

/* A cell contains a CP437 glyph in bits 0..7, foreground in 8..11
 * and background in 12..14. Bit 15 is reserved. */
struct system1_tty_frame {
    uint32_t dirty_rows;
    uint16_t cursor;
    uint16_t reserved;
    uint16_t cells[TTY_SCREEN_CELLS];
};

#define TTY_COLOR_BLACK 0u
#define TTY_COLOR_BLUE 1u
#define TTY_COLOR_GREEN 2u
#define TTY_COLOR_CYAN 3u
#define TTY_COLOR_RED 4u
#define TTY_COLOR_MAGENTA 5u
#define TTY_COLOR_BROWN 6u
#define TTY_COLOR_LIGHT_GREY 7u
#define TTY_COLOR_DARK_GREY 8u
#define TTY_COLOR_LIGHT_BLUE 9u
#define TTY_COLOR_LIGHT_GREEN 10u
#define TTY_COLOR_LIGHT_CYAN 11u
#define TTY_COLOR_LIGHT_RED 12u
#define TTY_COLOR_LIGHT_MAGENTA 13u
#define TTY_COLOR_YELLOW 14u
#define TTY_COLOR_WHITE 15u

#define TTY_KEY_NONE         0x00u
#define TTY_KEY_LEFT         0x80u
#define TTY_KEY_RIGHT        0x81u
#define TTY_KEY_INSERT       0x82u
#define TTY_KEY_DELETE       0x83u
#define TTY_KEY_UP           0x84u
#define TTY_KEY_DOWN         0x85u
#define TTY_KEY_CTRL_ALT_DEL 0x86u
#define TTY_KEY_HOME         0x87u
#define TTY_KEY_END          0x88u
#define TTY_KEY_PAGEUP       0x89u
#define TTY_KEY_PAGEDOWN     0x8au
#define TTY_KEY_F1           0x90u
#define TTY_KEY_F2           0x91u
#define TTY_KEY_F3           0x92u
#define TTY_KEY_F4           0x93u
#define TTY_KEY_F10          0x99u

struct system1_tty_line {
    const char* buffer;
    unsigned len;
    unsigned cursor;
};

int ioctl(int fd, unsigned request, unsigned arg);

#endif
