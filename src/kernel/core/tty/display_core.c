#include "display.h"
#include "module.h"

static const system_display_ops_t* active_display;
static uint8_t boot_mirror = 1u;
void display_end_boot_mirror(void) { boot_mirror = 0u; }

int display_register(const system_display_ops_t* ops) {
    if (!ops || ops->abi != SYSTEM_DISPLAY_ABI ||
        !ops->init || !ops->set_color || !ops->get_cursor ||
        !ops->putc || !ops->puts || !ops->hex_u32 ||
        !ops->text_begin || !ops->text_putc ||
        !ops->text_backspace || !ops->text_left ||
        !ops->text_right || !ops->text_delete ||
        !ops->text_toggle_insert) return -1;
    active_display = ops;
    return 0;
}
void display_init(void) { if (active_display) active_display->init(); }
void display_set_color(uint8_t c) { if (active_display) active_display->set_color(c); }
void display_get_cursor(uint16_t* r, uint16_t* c) {
    if (active_display) active_display->get_cursor(r,c);
    else { if (r) *r=0; if (c) *c=0; }
}
int display_has_driver(void) { return active_display != 0; }
void display_device_putc(char c) { if (active_display) active_display->putc(c); }
void display_putc(char c) {
    display_device_putc(c);
    if (boot_mirror) smod_serial_write(c);
}
void display_puts(const char* s) {
    if (!s) return;
    while (*s) display_putc(*s++);
}
void display_hex_u32(uint32_t n) {
    static const char digits[] = "0123456789ABCDEF";
    int i;
    display_puts("0x");
    for (i = 7; i >= 0; --i) display_putc(digits[(n >> (i * 4)) & 15u]);
}
void display_text_begin(uint16_t r,uint16_t c) { if (active_display) active_display->text_begin(r,c); }
void display_text_putc(char c) { if (active_display) active_display->text_putc(c); }
void display_text_backspace(void) { if (active_display) active_display->text_backspace(); }
void display_text_left(void) { if (active_display) active_display->text_left(); }
void display_text_right(void) { if (active_display) active_display->text_right(); }
void display_text_delete(void) { if (active_display) active_display->text_delete(); }
void display_text_toggle_insert(void) { if (active_display) active_display->text_toggle_insert(); }
