#include "tty_core.h"
#include "platform.h"
#include "types.h"
#include "input.h"
#include "signals.h"
#include "display.h"
#include "usermode.h"

#define TTY_TAB_WIDTH 8u

void tty_core_init(void) {
    display_init();
}

void tty_core_clear(void) {
    display_init();
}

void tty_core_set_color(tty_color_t new_color) {
    display_set_color((uint8_t)new_color);
}

void tty_core_putc(char c) {
    uint16_t row = 0u;
    uint16_t col = 0u;
    uint16_t spaces;
    uint16_t i;

    if (c == '\t') {
        display_get_cursor(&row, &col);
        spaces = (uint16_t)(TTY_TAB_WIDTH - ((uint32_t)col % TTY_TAB_WIDTH));
        if (spaces == 0u) {
            spaces = TTY_TAB_WIDTH;
        }

        for (i = 0u; i < spaces; ++i) {
            display_putc(' ');
        }
        return;
    }

    display_putc(c);
}

void tty_core_puts(const char* s) {
    display_puts(s);
}

void tty_core_hex_u32(uint32_t value) {
    display_hex_u32(value);
}

void tty_core_get_cursor(uint16_t* out_row, uint16_t* out_col) {
    display_get_cursor(out_row, out_col);
}

void tty_core_text_begin(uint16_t row, uint16_t col) {
    display_text_begin(row, col);
}

static int tty_insert_char(char* buf, uint32_t cap, uint32_t* len, uint32_t* cursor, uint8_t insert_mode, char c) {
    uint32_t i;

    if (cap == 0u || *len >= (cap - 1u)) {
        return 0;
    }

    if (insert_mode == 0u && *cursor < *len) {
        buf[*cursor] = c;
        (*cursor)++;
        return 1;
    }

    for (i = *len; i > *cursor; --i) {
        buf[i] = buf[i - 1u];
    }

    buf[*cursor] = c;
    (*len)++;
    (*cursor)++;
    return 1;
}

static void tty_delete_left(char* buf, uint32_t* len, uint32_t* cursor) {
    uint32_t i;

    if (*cursor == 0u) {
        return;
    }

    for (i = *cursor; i < *len; ++i) {
        buf[i - 1u] = buf[i];
    }

    (*cursor)--;
    (*len)--;
}

static void tty_delete_at_cursor(char* buf, uint32_t* len, uint32_t cursor) {
    uint32_t i;

    if (cursor >= *len) {
        return;
    }

    for (i = (uint32_t)(cursor + 1u); i < *len; ++i) {
        buf[i - 1u] = buf[i];
    }

    (*len)--;
}

static void tty_redraw_line(char* buf, uint32_t len, uint32_t cursor, uint16_t row, uint16_t col) {
    uint32_t i;

    display_text_begin(row, col);
    for (i = 0u; i < len; ++i) {
        display_text_putc(buf[i]);
    }

    for (i = len; i > cursor; --i) {
        display_text_left();
    }
}

void tty_core_line_redraw(const char* buf, uint32_t len, uint32_t cursor, uint16_t row, uint16_t col) {
    tty_redraw_line((char*)buf, len, cursor, row, col);
}

int tty_core_readline(char* buf, uint32_t cap) {
    return tty_core_readline_ex(buf, cap, 0);
}

int tty_core_readline_ex(char* buf, uint32_t cap, const tty_readline_hooks_t* hooks) {
    int key;
    uint32_t len = 0u;
    uint32_t cursor = 0u;
    uint8_t insert_mode = 1u;
    uint16_t row = 0u;
    uint16_t col = 0u;
    int i;

    if (buf == 0 || cap == 0u) {
        return 0;
    }

    buf[0] = '\0';
    display_get_cursor(&row, &col);
    display_text_begin(row, col);

    for (;;) {
        input_poll();
        key = input_take_key();
        if (key == KEY_NONE) {
#if !defined(SYSTEM1_FLOPPY_BOOT)
            usermode_pause();
#else
            platform_cpu_idle();
#endif
            continue;
        }

        if (key == KEY_CTRL_ALT_DEL) {
            signal_raise(HW_RESET);
            continue;
        }

        if (key == 0x03) {
            buf[0] = '\0';
            display_putc('^');
            display_putc('C');
            display_putc('\n');
            return 0;
        }

        if (key == '\n') {
            buf[len] = '\0';
            display_putc('\n');
            return (int)len;
        }

        if (key == '\b') {
            if (cursor > 0u) {
                tty_delete_left(buf, &len, &cursor);
                display_text_backspace();
            }
            continue;
        }

        if (key == KEY_LEFT) {
            if (cursor > 0u) {
                cursor--;
                display_text_left();
            }
            continue;
        }

        if (key == KEY_RIGHT) {
            if (cursor < len) {
                cursor++;
                display_text_right();
            }
            continue;
        }

        if (key == KEY_DELETE) {
            if (cursor < len) {
                tty_delete_at_cursor(buf, &len, cursor);
                display_text_delete();
            }
            continue;
        }

        if (key == KEY_INSERT) {
            insert_mode = (uint8_t)(insert_mode ? 0u : 1u);
            display_text_toggle_insert();
            continue;
        }

        if (key == KEY_UP) {
            if (hooks != 0 && hooks->history_hook != 0) {
                if (hooks->history_hook(-1, buf, cap, &len, &cursor, hooks->ctx) != 0) {
                    tty_redraw_line(buf, len, cursor, row, col);
                }
            }
            continue;
        }

        if (key == KEY_DOWN) {
            if (hooks != 0 && hooks->history_hook != 0) {
                if (hooks->history_hook(1, buf, cap, &len, &cursor, hooks->ctx) != 0) {
                    tty_redraw_line(buf, len, cursor, row, col);
                }
            }
            continue;
        }

        if (key == '\t') {
            if (hooks != 0 && hooks->tab_hook != 0) {
                hooks->tab_hook(buf, cap, &len, &cursor, hooks->ctx);
                tty_redraw_line(buf, len, cursor, row, col);
                continue;
            }

            for (i = 0; i < 4; ++i) {
                if (tty_insert_char(buf, cap, &len, &cursor, insert_mode, ' ') == 0) {
                    break;
                }
                display_text_putc(' ');
            }
            continue;
        }

        if (key > 0 && key < 128) {
            if (tty_insert_char(buf, cap, &len, &cursor, insert_mode, (char)key) != 0) {
                display_text_putc((char)key);
            }
            continue;
        }
    }
}
