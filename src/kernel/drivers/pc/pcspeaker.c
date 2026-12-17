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
static void stop(void) {
    outb(0x61, (uint8_t)(inb(0x61) & ~3u));
}
void pcspeaker_timer_rate(uint32_t hz) {
    stop();
    remaining = 0;
    timer_hz = hz ? hz : 100u;
}
void pcspeaker_beep(void) {
    unsigned long flags;
    const uint16_t divisor = 1193182u / 880u;
    __asm__ volatile ("pushf; pop %0; cli" : "=r"(flags) : : "memory");
    if (timer_hz) {
        outb(0x43, 0xB6);
        outb(0x42, (uint8_t)divisor);
        outb(0x42, (uint8_t)(divisor >> 8));
        outb(0x61, (uint8_t)(inb(0x61) | 3u));
        remaining = timer_hz / 10u + 1u;
    }
    __asm__ volatile ("push %0; popf" : : "r"(flags) : "memory", "cc");
}
void pcspeaker_tick(void) {
    if (remaining && --remaining == 0) stop();
}
