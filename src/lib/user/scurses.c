#include "system1/scurses.h"
#include "system1/unistd.h"

static struct system1_tty_frame frame;
static uint16_t shown[TTY_SCREEN_CELLS];
static int input_fd, output_fd, active, force_redraw;

int sc_init(int input, int output) {
    int in_backend = ioctl(input, TIOCSCREENINFO, 0u);
    int out_backend = ioctl(output, TIOCSCREENINFO, 0u);
    if (in_backend <= 0 || in_backend != out_backend) return -1;
    if (ioctl(output, TIOCCLEAR, 0u) < 0) return -1;
    (void)ioctl(input, TIOCSINTR, 0u);
    input_fd = input;
    output_fd = output;
    active = 1;
    frame.cursor = 0u;
    frame.reserved = 0u;
    force_redraw = 1;
    for (unsigned i = 0u; i < TTY_SCREEN_CELLS; ++i)
        frame.cells[i] = ((uint16_t)SC_ATTR(TTY_COLOR_LIGHT_GREY, TTY_COLOR_BLACK) << 8) | ' ';
    return 0;
}

void sc_end(void) {
    if (!active) return;
    (void)ioctl(input_fd, TIOCSINTR, 1u);
    (void)ioctl(output_fd, TIOCCLEAR, 0u);
    active = 0;
}

sc_window_t sc_window(unsigned top, unsigned left, unsigned height, unsigned width) {
    if (top >= SC_ROWS || left >= SC_COLS) return (sc_window_t){0, 0, 0, 0};
    if (height > SC_ROWS - top) height = SC_ROWS - top;
    if (width > SC_COLS - left) width = SC_COLS - left;
    return (sc_window_t){top, left, height, width};
}

static int sc_inside(const sc_window_t* win, unsigned row, unsigned col) {
    return win && win->top < SC_ROWS && win->left < SC_COLS &&
        row < win->height && row < SC_ROWS - win->top &&
        col < win->width && col < SC_COLS - win->left;
}

void sc_put(const sc_window_t* win, unsigned row, unsigned col, uint8_t glyph, uint8_t attr) {
    if (!sc_inside(win, row, col)) return;
    unsigned pos = (win->top + row) * SC_COLS + win->left + col;
    frame.cells[pos] = ((uint16_t)(attr & 0x7fu) << 8) | glyph;
}

void sc_text(const sc_window_t* win, unsigned row, unsigned col, const char* text, uint8_t attr) {
    if (!text) return;
    while (*text && sc_inside(win, row, col)) sc_put(win, row, col++, (uint8_t)*text++, attr);
}

void sc_hline(const sc_window_t* win, unsigned row, unsigned col, unsigned len, uint8_t glyph, uint8_t attr) {
    while (len-- && sc_inside(win, row, col)) sc_put(win, row, col++, glyph, attr);
}

void sc_vline(const sc_window_t* win, unsigned row, unsigned col, unsigned len, uint8_t glyph, uint8_t attr) {
    while (len-- && sc_inside(win, row, col)) sc_put(win, row++, col, glyph, attr);
}

void sc_fill(const sc_window_t* win, uint8_t glyph, uint8_t attr) {
    if (!win) return;
    for (unsigned row = 0u; sc_inside(win, row, 0u); ++row)
        sc_hline(win, row, 0u, win->width, glyph, attr);
}

void sc_box(const sc_window_t* win, unsigned style, uint8_t attr) {
    static const uint8_t glyphs[2][6] = {
        {SC_HLINE, SC_VLINE, SC_ULCORNER, SC_URCORNER, SC_LLCORNER, SC_LRCORNER},
        {205u, 186u, 201u, 187u, 200u, 188u}
    };
    if (!win || win->height < 2u || win->width < 2u || style > SC_BOX_DOUBLE) return;
    const uint8_t* g = glyphs[style];
    unsigned bottom = win->height - 1u, right = win->width - 1u;
    sc_hline(win, 0u, 1u, right - 1u, g[0], attr);
    sc_hline(win, bottom, 1u, right - 1u, g[0], attr);
    sc_vline(win, 1u, 0u, bottom - 1u, g[1], attr);
    sc_vline(win, 1u, right, bottom - 1u, g[1], attr);
    sc_put(win, 0u, 0u, g[2], attr);
    sc_put(win, 0u, right, g[3], attr);
    sc_put(win, bottom, 0u, g[4], attr);
    sc_put(win, bottom, right, g[5], attr);
}

void sc_cursor(const sc_window_t* win, unsigned row, unsigned col) {
    if (sc_inside(win, row, col))
        frame.cursor = (uint16_t)((win->top + row) * SC_COLS + win->left + col);
}

void sc_hide_cursor(void) { frame.cursor = TTY_CURSOR_HIDDEN; }
void sc_invalidate(void) { force_redraw = 1; }

int sc_refresh(void) {
    if (!active) return -1;
    frame.dirty_rows = force_redraw ? TTY_SCREEN_ALL_ROWS : 0u;
    for (unsigned row = 0u; row < SC_ROWS && !force_redraw; ++row) {
        for (unsigned col = 0u; col < SC_COLS; ++col) {
            unsigned pos = row * SC_COLS + col;
            if (frame.cells[pos] != shown[pos]) {
                frame.dirty_rows |= 1u << row;
                break;
            }
        }
    }
    if (ioctl(output_fd, TIOCDRAWFRAME, (uint32_t)(uintptr_t)&frame) < 0) return -1;
    for (unsigned row = 0u; row < SC_ROWS; ++row) {
        if (!(frame.dirty_rows & (1u << row))) continue;
        for (unsigned col = 0u; col < SC_COLS; ++col) {
            unsigned pos = row * SC_COLS + col;
            shown[pos] = frame.cells[pos];
        }
    }
    force_redraw = 0;
    return 0;
}

int sc_getch(void) {
    if (!active) return -1;
    return ioctl(input_fd, TIOCGETKEY, 0u);
}
