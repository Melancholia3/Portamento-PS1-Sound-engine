#pragma once
#include <stdint.h>
#include "tnt_format.h"

// Fixes the pointers to the .TNT that is already loaded in memory (song_data + offsets present in the
// header) -- we just call only one time in the main, before starting the timer. 
void sequencer_bind(const uint8_t *orders, uint16_t num_orders,
                     const TNTCell *patterns, const TNTSampleEntry *samples,
                     const uint32_t *pitch_table, const int8_t *vibrato_sine_table);

// num_channels: 1-24, how much of the 24 slots per row has the song.
// linear_slides/old_effects: Bit Flags from the .it

void sequencer_configure(int num_channels, int linear_slides, int old_effects);

// Called from  tempo.c (timer_isr): a real tick happend (advance
// portamento/vibrato/volume slide of each channel), or a complete row happend 
// (trigger new notes, procces commands, resolve the next order/flow).
void sequencer_on_tick(void);
void sequencer_advance_row(void);

// Played row counter, used for the diagnostic print for every 1 second in main() 
int sequencer_get_row_count(void);
