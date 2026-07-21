#pragma once
#include <stdint.h>

// Sub-tick period. IMPORTANT: this value is used with a signed-16-bit-
// subtraction wraparound trick in checkTimer2Tick() (hw_init.h) -- the
// same pattern Nugget's own demo.c uses for timer1. That trick is only
// valid when the reload period is UNDER HALF of the 16-bit range (32768):
// as an int16_t, any value >= 32768 is negative, which breaks the "has
// this tick already passed" comparison and causes runaway over-firing.

// The previous value here (33869) exceeded this and fired at ~10.5x the
// intended rate (confirmed both by simulation and by measuring real
// hardware ticks/sec against real VBlanks). 16000 keeps sub-millisecond-
// scale resolution while staying safely under the 32768 limit -- at the
// full system clock (33,868,800 Hz) this is ~472 microseconds/sub-tick.
#define TIMER2_RELOAD 16000

// tempo_init() must be called before starting the timer (SetRCnt/StartRCnt
// are still a responsability of main.c -- this module only carries the status 
// of Speed/Tempo and decides when a musical tick "really" happened while playing 

void tempo_init(uint8_t initial_speed, uint8_t initial_tempo,
                 const uint32_t *subticks_per_tick_q16);

// We call from sequencer.c while procesing the commands Axx (Set Speed) / Txx
// (Tempo) from a row
void tempo_apply_speed(uint8_t new_speed);
void tempo_apply_tempo(uint8_t new_tempo);

int tempo_get_ticks_per_row(void);

// Counters for the diagnostic print for 1 second on the main() -- see TIMER2_RELOAD 
// above, functions to confirm that the clock runs at the expected speed 
int tempo_get_isr_fire_count(void);

// The real ISR, hooked by main() via InterruptCallback(IRQ_TIMER2, ...).
// Decides when a real musical tick has already happend (Q16.16 accumulator against
// the sub-ticks-per-tempo table), and in that case we call sequencer_on_tick()
// and, every g_ticks_per_row ticks, an sequencer_advance_row().
void timer_isr(uint32_t delta_subticks_q16);