#include "tempo.h"
#include "sequencer.h"

static const uint32_t *g_subticks_per_tick_q16; // table from .tnt, indexed by (tempo-32)
static uint32_t g_subtick_accum = 0;
static uint8_t  g_tempo = 125;   // IT default; overwritten by tempo_init()'s initial_tempo
static uint8_t  g_speed = 6;
static int      g_ticks_per_row = 6; // mirrors g_speed, see tempo_apply_speed()
static int      g_tick = 0;
static volatile int g_isr_fire_count = 0; // raw hardware ISR firings, for measuring real period

void tempo_init(uint8_t initial_speed, uint8_t initial_tempo,
                 const uint32_t *subticks_per_tick_q16) {
    g_subticks_per_tick_q16 = subticks_per_tick_q16;
    tempo_apply_speed(initial_speed);
    tempo_apply_tempo(initial_tempo);
}

void tempo_apply_tempo(uint8_t new_tempo) {
    if (new_tempo < 32) new_tempo = 32; // tempo slide values not supported, clamp
    g_tempo = new_tempo;
}

void tempo_apply_speed(uint8_t new_speed) {
    if (new_speed == 0) return; // IT treats Speed=0 as invalid/no-op
    g_speed = new_speed;
    g_ticks_per_row = new_speed;
}

int tempo_get_ticks_per_row(void) {
    return g_ticks_per_row;
}

int tempo_get_isr_fire_count(void) {
    return g_isr_fire_count;
}

void timer_isr(uint32_t delta_subtick_q16) {
    g_isr_fire_count++;
    // g_tempo is 32-255 by construction (tempo_apply_tempo clamps), so the
    // index below is always in range without an extra bounds check here.
    g_subtick_accum += delta_subtick_q16; // += 1.0 in Q16.16: one sub-tick elapsed
    uint32_t threshold = g_subticks_per_tick_q16[g_tempo - 32];

    while (g_subtick_accum >= threshold) {
        g_subtick_accum -= threshold;

        sequencer_on_tick();

        g_tick++;
        if (g_tick >= g_ticks_per_row) {
            g_tick = 0;
            sequencer_advance_row();
        }
    }
}
