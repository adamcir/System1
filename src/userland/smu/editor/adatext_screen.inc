/* Full-screen editor built on the native scurses window API. */
#define EDIT_ROWS 19u
#define EDIT_COLS 72u
#define EDIT_TAB 4u
#define EDIT_NO_COLUMN 0xffffffffu
#define EDIT_TEXT SC_ATTR(TTY_COLOR_LIGHT_GREY, TTY_COLOR_BLACK)
#define EDIT_FRAME SC_ATTR(TTY_COLOR_LIGHT_CYAN, TTY_COLOR_BLACK)
#define EDIT_GUTTER SC_ATTR(TTY_COLOR_DARK_GREY, TTY_COLOR_BLACK)
#define EDIT_HEADER SC_ATTR(TTY_COLOR_WHITE, TTY_COLOR_BLUE)
#define EDIT_STATUS SC_ATTR(TTY_COLOR_BLACK, TTY_COLOR_LIGHT_GREY)
#define EDIT_DIALOG SC_ATTR(TTY_COLOR_WHITE, TTY_COLOR_BLUE)

typedef struct {
    unsigned cursor, top, left, preferred;
    int overwrite;
    const char* message;
    char search[ADATEXT_PATH_CAP];
} editor_t;

static unsigned editor_line_start(unsigned at) {
    while (at && g_text[at - 1u] != '\n') --at;
    return at;
}

static unsigned editor_line_end(unsigned at) {
    while (at < g_text_len && g_text[at] != '\n') ++at;
    return at;
}

static unsigned editor_line_of(unsigned at) {
    unsigned line = 0u;
    for (unsigned i = 0u; i < at; ++i) if (g_text[i] == '\n') ++line;
    return line;
}

static unsigned editor_offset(unsigned line) {
    unsigned at = 0u;
    while (line) {
        at = editor_line_end(at);
        if (at == g_text_len) return g_text_len + 1u;
        ++at;
        --line;
    }
    return at;
}

static unsigned editor_width(char ch, unsigned column) {
    return ch == '\t' ? EDIT_TAB - column % EDIT_TAB : 1u;
}

static unsigned editor_column(unsigned at) {
    unsigned col = 0u;
    for (unsigned i = editor_line_start(at); i < at; ++i) col += editor_width(g_text[i], col);
    return col;
}

static unsigned editor_at_column(unsigned at, unsigned wanted) {
    unsigned col = 0u;
    while (at < g_text_len && g_text[at] != '\n') {
        unsigned width = editor_width(g_text[at], col);
        if (width > wanted - col) break;
        col += width;
        ++at;
    }
    return at;
}

static void editor_move_vertical(editor_t* editor, int delta) {
    unsigned line = editor_line_of(editor->cursor), last = editor_line_of(g_text_len);
    if (editor->preferred == EDIT_NO_COLUMN) editor->preferred = editor_column(editor->cursor);
    int target = (int)line + delta;
    if (target < 0) target = 0;
    if ((unsigned)target > last) target = (int)last;
    editor->cursor = editor_at_column(editor_offset((unsigned)target), editor->preferred);
}

static void editor_number(const sc_window_t* win, unsigned row, unsigned col,
                          unsigned value, unsigned width, uint8_t attr) {
    char digits[10];
    unsigned n = 0u;
    do { digits[n++] = (char)('0' + value % 10u); value /= 10u; } while (value);
    if (width > n) col += width - n;
    while (n) sc_put(win, row, col++, (uint8_t)digits[--n], attr);
}

static void editor_draw(editor_t* editor) {
    unsigned line = editor_line_of(editor->cursor);
    unsigned column = editor_column(editor->cursor);
    unsigned last_line = editor_line_of(g_text_len);
    if (line < editor->top) editor->top = line;
    if (line >= editor->top + EDIT_ROWS) editor->top = line - EDIT_ROWS + 1u;
    if (column < editor->left) editor->left = column;
    if (column >= editor->left + EDIT_COLS) editor->left = column - EDIT_COLS + 1u;

    sc_window_t screen = sc_window(0, 0, SC_ROWS, SC_COLS);
    sc_window_t title = sc_window(0, 0, 1, SC_COLS);
    sc_window_t file_title = sc_window(0, 16, 1, 53);
    sc_window_t box = sc_window(1, 0, 21, SC_COLS);
    sc_window_t body = sc_window(2, 7, EDIT_ROWS, EDIT_COLS);
    sc_window_t status = sc_window(22, 0, 1, SC_COLS);
    sc_window_t keys = sc_window(23, 0, 2, SC_COLS);
    sc_fill(&screen, ' ', EDIT_TEXT);
    sc_fill(&title, ' ', EDIT_HEADER);
    sc_text(&title, 0, 1, "AdaText " ADATEXT_VERSION, EDIT_HEADER);
    sc_text(&file_title, 0, 0, g_path[0] ? g_path : "[Untitled]", EDIT_HEADER);
    if (g_dirty) sc_text(&title, 0, 70, "Modified", EDIT_HEADER);
    sc_box(&box, SC_BOX_SINGLE, EDIT_FRAME);
    sc_vline(&box, 1, 6, EDIT_ROWS, SC_VLINE, EDIT_GUTTER);
    sc_put(&box, 0, 6, SC_TEE_TOP, EDIT_FRAME);
    sc_put(&box, 20, 6, SC_TEE_BOTTOM, EDIT_FRAME);
    if (editor->top) sc_put(&box, 1, 79, SC_ARROW_UP, EDIT_FRAME);
    if (editor->top + EDIT_ROWS <= last_line) sc_put(&box, 19, 79, SC_ARROW_DOWN, EDIT_FRAME);

    unsigned at = editor_offset(editor->top);
    for (unsigned row = 0u; row < EDIT_ROWS && at <= g_text_len; ++row) {
        editor_number(&box, row + 1u, 1, editor->top + row + 1u, 4,
                      editor->top + row == line ? EDIT_FRAME : EDIT_GUTTER);
        unsigned visual = 0u, end = editor_line_end(at);
        for (unsigned i = at; i < end; ++i) {
            uint8_t ch = (uint8_t)g_text[i];
            unsigned width = editor_width((char)ch, visual);
            for (unsigned j = 0u; j < width; ++j) {
                unsigned pos = visual + j;
                if (pos >= editor->left && pos - editor->left < EDIT_COLS)
                    sc_put(&body, row, pos - editor->left, ch == '\t' ? ' ' : ch < 32u || ch == 127u ? 250u : ch, EDIT_TEXT);
            }
            visual += width;
        }
        if (visual > editor->left + EDIT_COLS) sc_put(&box, row + 1u, 79, SC_ARROW_RIGHT, EDIT_FRAME);
        at = end + 1u;
    }

    sc_fill(&status, ' ', EDIT_STATUS);
    if (editor->message) sc_text(&status, 0, 1, editor->message, EDIT_STATUS);
    else {
        sc_text(&status, 0, 1, "Ln", EDIT_STATUS);
        editor_number(&status, 0, 4, line + 1u, 4, EDIT_STATUS);
        sc_text(&status, 0, 10, "Col", EDIT_STATUS);
        editor_number(&status, 0, 14, column + 1u, 4, EDIT_STATUS);
        editor_number(&status, 0, 21, g_text_len, 4, EDIT_STATUS);
        sc_text(&status, 0, 26, "bytes", EDIT_STATUS);
    }
    sc_text(&status, 0, 75, editor->overwrite ? "OVR" : "INS", EDIT_STATUS);
    sc_text(&keys, 0, 1, "^G Help   ^S Save   ^O Save As   ^W Find   ^T Symbols   ^X Exit", EDIT_TEXT);
    sc_text(&keys, 1, 1, "Arrows Move   Home/End Line   PgUp/PgDn Page   Ins Toggle", EDIT_TEXT);
    sc_cursor(&body, line - editor->top, column - editor->left);
}

static sc_window_t editor_dialog(editor_t* editor, const char* title) {
    editor_draw(editor);
    sc_window_t dialog = sc_window(8, 8, 8, 64);
    sc_fill(&dialog, ' ', EDIT_DIALOG);
    sc_box(&dialog, SC_BOX_DOUBLE, EDIT_DIALOG);
    sc_text(&dialog, 1, 2, title, EDIT_DIALOG);
    return dialog;
}

/* Input in a clipped window, including cursor editing and horizontal scroll. */
static int editor_prompt(editor_t* editor, const char* title, char* text, unsigned cap) {
    unsigned len = u_strlen(text), at = len;
    for (;;) {
        sc_window_t dialog = editor_dialog(editor, title);
        sc_window_t field = sc_window(dialog.top + 3u, dialog.left + 2u, 1, dialog.width - 4u);
        unsigned left = at >= field.width ? at - field.width + 1u : 0u;
        sc_fill(&field, ' ', EDIT_STATUS);
        sc_text(&field, 0, 0, text + left, EDIT_STATUS);
        sc_text(&dialog, 5, 2, "Enter: confirm   Ctrl-C: cancel", EDIT_DIALOG);
        sc_cursor(&field, 0, at - left);
        if (sc_refresh() < 0) return -1;
        int k = sc_getch();
        if (k < 0) return -1;
        if (k == 3 || k == 27) return 0;
        if (k == '\n' || k == '\r') return len ? 1 : 0;
        if (k == TTY_KEY_LEFT && at) --at;
        else if (k == TTY_KEY_RIGHT && at < len) ++at;
        else if (k == TTY_KEY_HOME) at = 0u;
        else if (k == TTY_KEY_END) at = len;
        else if ((k == '\b' && at) || (k == TTY_KEY_DELETE && at < len)) {
            if (k == '\b') --at;
            for (unsigned i = at; i < len; ++i) text[i] = text[i + 1u];
            --len;
        } else if (k >= 32 && k < 127 && len + 1u < cap) {
            for (unsigned i = len + 1u; i > at; --i) text[i] = text[i - 1u];
            text[at++] = (char)k;
            ++len;
        }
    }
}

static int editor_confirm(editor_t* editor, const char* title, const char* options) {
    sc_window_t dialog = editor_dialog(editor, title);
    sc_text(&dialog, 3, 2, options, EDIT_DIALOG);
    sc_hide_cursor();
    if (sc_refresh() < 0) return -1;
    for (;;) {
        int key = sc_getch();
        if (key < 0) return -1;
        if (key == 'y' || key == 'Y') return 1;
        if (key == 'n' || key == 'N') return 2;
        if (key == 3 || key == 27 || key == 'c' || key == 'C') return 0;
    }
}

static int editor_save(editor_t* editor, int save_as) {
    char path[ADATEXT_PATH_CAP];
    (void)u_copy(path, sizeof(path), g_path);
    if (save_as || !path[0]) {
        int rc = editor_prompt(editor, "Write file as", path, sizeof(path));
        if (rc <= 0) { editor->message = "Save cancelled"; return rc; }
        struct stat st;
        if (!u_streq(path, g_path) && stat(path, &st) == 0) {
            rc = editor_confirm(editor, "Overwrite existing file?", "Y: overwrite   N: cancel   Ctrl-C: cancel");
            if (rc != 1) { editor->message = "Save cancelled"; return rc < 0 ? -1 : 0; }
        }
    }
    const char* error = save_data(path);
    editor->message = error ? error : "File saved";
    return error ? 0 : 1;
}

static void editor_find(editor_t* editor, int repeat) {
    if (!repeat) {
        char query[ADATEXT_PATH_CAP];
        (void)u_copy(query, sizeof(query), editor->search);
        if (editor_prompt(editor, "Find text", query, sizeof(query)) != 1) return;
        (void)u_copy(editor->search, sizeof(editor->search), query);
    }
    unsigned length = u_strlen(editor->search);
    if (!length || length > g_text_len) { editor->message = "Text not found"; return; }
    unsigned start = editor->cursor + (repeat ? 1u : 0u);
    for (unsigned step = 0u; step < g_text_len; ++step) {
        unsigned at = (start + step) % g_text_len;
        if (length > g_text_len - at) continue;
        unsigned i = 0u;
        while (i < length && g_text[at + i] == editor->search[i]) ++i;
        if (i == length) {
            editor->cursor = at;
            editor->message = "Match found";
            return;
        }
    }
    editor->message = "Text not found";
}

static void editor_help(editor_t* editor) {
    editor_draw(editor);
    sc_window_t help = sc_window(4, 9, 16, 62);
    sc_fill(&help, ' ', EDIT_DIALOG);
    sc_box(&help, SC_BOX_DOUBLE, EDIT_DIALOG);
    static const char* const lines[] = {
        "AdaText - keyboard shortcuts", "", "Arrows / Home / End    Move cursor",
        "Page Up / Page Down    Scroll by a page", "Insert                 Insert / overwrite",
        "Backspace / Delete     Remove characters", "Ctrl-S / F2            Save file",
        "Ctrl-O                 Save as", "Ctrl-W / F3            Find / next match",
        "Ctrl-T / F4            Insert CP437 symbol", "Ctrl-L                 Redraw screen", "Ctrl-X / F10           Quit",
        "Press any key to return"
    };
    for (unsigned i = 0u; i < sizeof(lines) / sizeof(lines[0]); ++i)
        sc_text(&help, i + 1u, 2, lines[i], EDIT_DIALOG);
    sc_hide_cursor();
    if (sc_refresh() == 0) (void)sc_getch();
}

static void editor_delete(unsigned at) {
    if (at >= g_text_len) return;
    for (unsigned i = at; i < g_text_len; ++i) g_text[i] = g_text[i + 1u];
    --g_text_len;
    g_dirty = 1;
}

static int editor_symbol(editor_t* editor) {
    unsigned selected = 0u;
    for (;;) {
        editor_draw(editor);
        sc_window_t dialog = sc_window(5, 17, 15, 46);
        sc_fill(&dialog, ' ', EDIT_DIALOG);
        sc_box(&dialog, SC_BOX_DOUBLE, EDIT_DIALOG);
        sc_text(&dialog, 1, 2, "CP437 symbols", EDIT_DIALOG);
        for (unsigned i = 0u; i < 128u; ++i) {
            unsigned row = 3u + i / 16u, col = 6u + (i % 16u) * 2u;
            sc_put(&dialog, row, col, (uint8_t)(128u + i), i == selected ? EDIT_STATUS : EDIT_DIALOG);
        }
        sc_text(&dialog, 12, 2, "Arrows: select  Enter: insert  ^C: cancel", EDIT_DIALOG);
        sc_cursor(&dialog, 3u + selected / 16u, 6u + (selected % 16u) * 2u);
        if (sc_refresh() < 0) return -1;
        int key = sc_getch();
        if (key < 0) return -1;
        if (key == 3 || key == 27) return 0;
        if (key == '\n' || key == '\r') return (int)(128u + selected);
        if (key == TTY_KEY_LEFT && selected) --selected;
        else if (key == TTY_KEY_RIGHT && selected < 127u) ++selected;
        else if (key == TTY_KEY_UP && selected >= 16u) selected -= 16u;
        else if (key == TTY_KEY_DOWN && selected < 112u) selected += 16u;
    }
}

static void editor_insert(editor_t* editor, char ch) {
    if (editor->overwrite && ch != '\n' && editor->cursor < g_text_len && g_text[editor->cursor] != '\n') {
        g_text[editor->cursor++] = ch;
        g_dirty = 1;
    } else if (g_text_len + 1u < ADATEXT_BUFFER_CAP) {
        if (insert_bytes(editor->cursor, &ch, 1u) == 0) ++editor->cursor;
    } else editor->message = "Buffer full";
}

static int editor_run(void) {
    editor_t editor = {0, 0, 0, EDIT_NO_COLUMN, 0, 0, {0}};
    int result = 0, done = 0;
    while (!done) {
        editor_draw(&editor);
        if (sc_refresh() < 0) { result = 1; break; }
        int key = sc_getch();
        if (key < 0) { result = 1; break; }
        editor.message = 0;
        if (key == TTY_KEY_UP || key == TTY_KEY_DOWN || key == TTY_KEY_PAGEUP || key == TTY_KEY_PAGEDOWN) {
            editor_move_vertical(&editor, key == TTY_KEY_UP ? -1 : key == TTY_KEY_DOWN ? 1 :
                                 key == TTY_KEY_PAGEUP ? -(int)EDIT_ROWS : (int)EDIT_ROWS);
            continue;
        }
        editor.preferred = EDIT_NO_COLUMN;
        switch (key) {
            case TTY_KEY_LEFT: if (editor.cursor) --editor.cursor; break;
            case TTY_KEY_RIGHT: if (editor.cursor < g_text_len) ++editor.cursor; break;
            case TTY_KEY_HOME: case 1: editor.cursor = editor_line_start(editor.cursor); break;
            case TTY_KEY_END: case 5: editor.cursor = editor_line_end(editor.cursor); break;
            case TTY_KEY_INSERT: editor.overwrite = !editor.overwrite; break;
            case '\b': if (editor.cursor) editor_delete(--editor.cursor); break;
            case TTY_KEY_DELETE: editor_delete(editor.cursor); break;
            case 19: case TTY_KEY_F2: if (editor_save(&editor, 0) < 0) { result = 1; done = 1; } break;
            case 15: if (editor_save(&editor, 1) < 0) { result = 1; done = 1; } break;
            case 23: case 6: editor_find(&editor, 0); break;
            case TTY_KEY_F3: editor_find(&editor, 1); break;
            case 20: case TTY_KEY_F4: {
                int glyph = editor_symbol(&editor);
                if (glyph > 0) editor_insert(&editor, (char)glyph);
                else if (glyph < 0) { result = 1; done = 1; }
                break;
            }
            case 7: case TTY_KEY_F1: editor_help(&editor); break;
            case 12: sc_invalidate(); break;
            case 24: case 17: case TTY_KEY_F10:
                if (!g_dirty) done = 1;
                else {
                    int choice = editor_confirm(&editor, "Save changes?", "Y: save   N: discard   Ctrl-C: cancel");
                    if (choice == 2) done = 1;
                    else if (choice == 1) {
                        int saved = editor_save(&editor, 0);
                        if (saved == 1) done = 1;
                        else if (saved < 0) { result = 1; done = 1; }
                    } else if (choice < 0) { result = 1; done = 1; }
                }
                break;
            default:
                if ((key >= 32 && key < 127) || key == '\n' || key == '\t' || key == '\r') {
                    editor_insert(&editor, key == '\r' ? '\n' : (char)key);
                }
                break;
        }
    }
    sc_end();
    if (result) u_err("adatext: terminal input/output failed\n");
    return result;
}
