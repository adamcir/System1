#ifndef SYSTEM1_PCSPEAKER_H
#define SYSTEM1_PCSPEAKER_H
#include "types.h"
void pcspeaker_beep(void);
void pcspeaker_tick(void);
void pcspeaker_timer_rate(uint32_t hz);
int pcspeaker_play(uint32_t hz);
void pcspeaker_stop(void);
#endif
