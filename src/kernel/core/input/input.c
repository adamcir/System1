#include "input.h"
#include "module.h"

static const system_input_ops_t* active_input;
#define INPUT_PENDING_CAP 64u
typedef struct { uint8_t keys[INPUT_PENDING_CAP]; unsigned head, count; } pending_keys_t;
static pending_keys_t pending_keys[2];

static int pending_pop(pending_keys_t* q) {
    int key;
    if (!q->count) return KEY_NONE;
    key = q->keys[q->head];
    q->head = (q->head + 1u) % INPUT_PENDING_CAP;
    --q->count;
    return key;
}
static void pending_push(pending_keys_t* q, int key) {
    if (q->count == INPUT_PENDING_CAP) (void)pending_pop(q);
    q->keys[(q->head + q->count) % INPUT_PENDING_CAP] = (uint8_t)key;
    ++q->count;
}


int input_has_driver(void) { return active_input != 0; }

int input_register(const system_input_ops_t* ops) {
    if (!ops || ops->abi != SYSTEM_INPUT_ABI ||
        !ops->init || !ops->poll || !ops->irq_handler ||
        !ops->set_poll_fallback || !ops->take_key ||
        !ops->take_char || !ops->last_char) {
        return -1;
    }
    active_input = ops;
    return 0;
}
void input_init(void) { if (active_input) active_input->init(); }
void input_poll(void) { if (active_input) active_input->poll(); }
void input_irq_handler(void) { if (active_input) active_input->irq_handler(); }
void input_set_poll_fallback(uint8_t v) {
    if (active_input) active_input->set_poll_fallback(v);
}
static int input_take_local_raw(void) {
    return active_input ? active_input->take_key() : KEY_NONE;
}
char input_take_char(void) {
    return active_input ? active_input->take_char() : 0;
}
char input_last_char(void) {
    return active_input ? active_input->last_char() : 0;
}

/* Serial terminal input is deliberately not merged with the PS/2 queue. */
static int input_take_serial_raw(void) {
    static uint8_t escape_state, escape_number, suppress_lf;
    unsigned budget = 32u;
    int ch;
    while (budget-- && (ch = smod_serial_read()) >= 0) {
        if (escape_state == 1u) {
            escape_state = (ch == '[' || ch == 'O') ? 2u : 0u;
            if (escape_state) continue;
        } else if (escape_state == 2u) {
            escape_state = 0u;
            if (ch >= '0' && ch <= '9') {
                escape_number = (uint8_t)(ch - '0');
                escape_state = 3u;
                continue;
            }
            switch (ch) {
                case 'A': return KEY_UP;
                case 'B': return KEY_DOWN;
                case 'C': return KEY_RIGHT;
                case 'D': return KEY_LEFT;
                case 'H': return KEY_HOME;
                case 'F': return KEY_END;
                case 'P': return KEY_F1;
                case 'Q': return KEY_F2;
                case 'R': return KEY_F3;
                case 'S': return KEY_F4;
                default: continue;
            }
        } else if (escape_state == 3u) {
            if (ch >= '0' && ch <= '9' && escape_number < 10u) {
                escape_number = (uint8_t)(escape_number * 10u + ch - '0');
                continue;
            }
            escape_state = 0u;
            if (ch == '~') {
                switch (escape_number) {
                    case 1: case 7: return KEY_HOME;
                    case 2: return KEY_INSERT;
                    case 3: return KEY_DELETE;
                    case 4: case 8: return KEY_END;
                    case 5: return KEY_PAGEUP;
                    case 6: return KEY_PAGEDOWN;
                    case 11: return KEY_F1;
                    case 12: return KEY_F2;
                    case 13: return KEY_F3;
                    case 14: return KEY_F4;
                    case 21: return KEY_F10;
                    default: break;
                }
            } else if (ch < 0x40) escape_state = 4u;
            continue;
        } else if (escape_state == 4u) {
            if (ch >= 0x40 && ch <= 0x7e) escape_state = 0u;
            continue;
        }
        if (ch == 0x1b) { escape_state = 1u; suppress_lf = 0u; continue; }
        if (ch == '\r') { suppress_lf = 1u; return '\n'; }
        if (ch == '\n' && suppress_lf) { suppress_lf = 0u; continue; }
        suppress_lf = 0u;
        if (ch == 0x7f) return '\b';
        if (ch > 0 && ch < 128) return ch;
    }
    return KEY_NONE;
}

int input_take_key(void) {
    int key = pending_pop(&pending_keys[0]);
    return key != KEY_NONE ? key : input_take_local_raw();
}
int input_take_serial_key(void) {
    int key = pending_pop(&pending_keys[1]);
    return key != KEY_NONE ? key : input_take_serial_raw();
}

/* Called with IRQs disabled, at a scheduler-safe point. A foreground job
 * can be interrupted even when it never calls read() or ioctl(). */
int input_take_interrupt(int serial) {
    pending_keys_t* q = &pending_keys[serial ? 1 : 0];
    unsigned count = q->count, budget = INPUT_PENDING_CAP;
    int key;
    while (count--) {
        key = pending_pop(q);
        if (key == 3) { q->count = 0u; return 1; }
        pending_push(q, key);
    }
    if (!serial) input_poll();
    while (budget--) {
        key = serial ? input_take_serial_raw() : input_take_local_raw();
        if (key == KEY_NONE) break;
        if (key == 3) { q->count = 0u; return 1; }
        pending_push(q, key);
    }
    return 0;
}
