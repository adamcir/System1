#include "pcspeaker.h"

static volatile uint32_t remaining;
static uint32_t timer_hz;

static void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}
static uint8_t inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}
static void stop_hw(void) {
    outb(0x61, (uint8_t)(inb(0x61) & ~3u));
}
void pcspeaker_timer_rate(uint32_t hz) {
    stop_hw();
    remaining = 0;
    timer_hz = hz ? hz : 100u;
}
static void start_hw(uint32_t hz) {
    uint32_t divisor = (1193182u + hz / 2u) / hz;
    outb(0x43, 0xB6);
    outb(0x42, (uint8_t)divisor);
    outb(0x42, (uint8_t)(divisor >> 8));
    outb(0x61, (uint8_t)(inb(0x61) | 3u));
}
int pcspeaker_play(uint32_t hz) {
    unsigned long flags;
    if (hz && (hz < 19u || hz > 65535u)) return -1;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory", "cc");
    remaining = 0;
    if (hz) start_hw(hz); else stop_hw();
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory", "cc");
    return 0;
}
void pcspeaker_stop(void) {
    (void)pcspeaker_play(0);
}
void pcspeaker_beep(void) {
    unsigned long flags;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory", "cc");
    if (timer_hz) {
        start_hw(880u);
        remaining = timer_hz / 10u + 1u;
    }
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory", "cc");
}
void pcspeaker_tick(void) {
    if (remaining && --remaining == 0) stop_hw();
}
