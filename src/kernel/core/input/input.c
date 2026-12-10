#include "input.h"
#include "module.h"

static const system_input_ops_t* active_input;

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
int input_take_key(void) {
    return active_input ? active_input->take_key() : KEY_NONE;
}
char input_take_char(void) {
    return active_input ? active_input->take_char() : 0;
}
char input_last_char(void) {
    return active_input ? active_input->last_char() : 0;
}

/* Serial terminal input is deliberately not merged with the PS/2 queue. */
int input_take_serial_key(void) {
    static uint8_t escape_state, suppress_lf;
    unsigned budget = 32u;
    int ch;
    while (budget-- && (ch = smod_serial_read()) >= 0) {
        if (escape_state == 1u) {
            escape_state = (ch == '[' || ch == 'O') ? 2u : 0u;
            if (escape_state) continue;
        } else if (escape_state == 2u) {
            escape_state = 0u;
            switch (ch) {
                case 'A': return KEY_UP;
                case 'B': return KEY_DOWN;
                case 'C': return KEY_RIGHT;
                case 'D': return KEY_LEFT;
                case '2': escape_state = 3u; continue;
                case '3': escape_state = 4u; continue;
                default: continue;
            }
        } else if (escape_state >= 3u) {
            uint8_t state = escape_state;
            escape_state = 0u;
            if (ch == '~') return state == 3u ? KEY_INSERT : KEY_DELETE;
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
