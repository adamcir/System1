#ifndef SYSTEM1_SCURSES_H
#define SYSTEM1_SCURSES_H

#include "system1/ioctl.h"

/* Small native text UI library. Windows draw into a common buffered screen. */
#define SC_COLS TTY_SCREEN_COLS
#define SC_ROWS TTY_SCREEN_ROWS
#define SC_ATTR(fg, bg) ((uint8_t)(((fg) & 15u) | (((bg) & 7u) << 4)))

#define SC_HLINE 196u
#define SC_VLINE 179u
#define SC_ULCORNER 218u
#define SC_URCORNER 191u
#define SC_LLCORNER 192u
#define SC_LRCORNER 217u
#define SC_TEE_LEFT 195u
#define SC_TEE_RIGHT 180u
#define SC_TEE_TOP 194u
#define SC_TEE_BOTTOM 193u
#define SC_CROSS 197u
#define SC_SHADE_LIGHT 176u
#define SC_SHADE_MEDIUM 177u
#define SC_SHADE_DARK 178u
#define SC_BLOCK 219u
#define SC_ARROW_UP 24u
#define SC_ARROW_DOWN 25u
#define SC_ARROW_RIGHT 26u
#define SC_ARROW_LEFT 27u

#define SC_BOX_SINGLE 0u
#define SC_BOX_DOUBLE 1u

typedef struct {
    unsigned top, left, height, width;
} sc_window_t;

int sc_init(int input_fd, int output_fd);
void sc_end(void);
sc_window_t sc_window(unsigned top, unsigned left, unsigned height, unsigned width);
void sc_put(const sc_window_t* win, unsigned row, unsigned col, uint8_t glyph, uint8_t attr);
void sc_text(const sc_window_t* win, unsigned row, unsigned col, const char* text, uint8_t attr);
void sc_fill(const sc_window_t* win, uint8_t glyph, uint8_t attr);
void sc_hline(const sc_window_t* win, unsigned row, unsigned col, unsigned len, uint8_t glyph, uint8_t attr);
void sc_vline(const sc_window_t* win, unsigned row, unsigned col, unsigned len, uint8_t glyph, uint8_t attr);
void sc_box(const sc_window_t* win, unsigned style, uint8_t attr);
void sc_cursor(const sc_window_t* win, unsigned row, unsigned col);
void sc_hide_cursor(void);
/* Force a redraw after external output or a redraw key. */
void sc_invalidate(void);
int sc_refresh(void);
int sc_getch(void);

#endif
