#pragma once
#include <stdint.h>

// Global configuration of slide mode, parsed throug the .tnt header (bit-flags
// from the original .it). 0 = period (Amiga/ST3), 1 = semitone ratio.
// See the comments in effects to learn why.
void effects_configure(int linear_slides, int old_effects);

// Sinewave vibrato table, (64 entries, ~-127...~127) readed from the  
// .tnt -- see sequencer_bind() in main.c
void effects_set_vibrato_table(const int8_t *table);

// --- Commanos: Called from sequencer.c when processing a row --------
// Those only update the STATUS of every channel (Speed/objetive/delta) --
// the real advance tick-to-tick is made by  effects_advance_tick().
void apply_volume_slide(int channel, uint8_t param);
void apply_porta_raw(int channel, uint8_t param, int sign);
void apply_vibrato_params(int channel, uint8_t param);

// --- Tick: Call from tempo.c (timer_isr) one time per musical tick --
// Advance portamento/porta-raw/vibrato for ONE channel. Returns 1 if the
// pitch changed on that tick ( and in that case, writes the final sample rate,
// vibrato included, in *out_final_sr) -- the caller decides if there is any 
// need for a SpuSetVoicePitch in that case.
int effects_advance_pitch_tick(int channel, uint32_t *out_final_sr);

// Igual que arriba pero para volume slide. Devuelve 1 si el volumen (escala
// IT 0-64) cambio este tick, dejando el nuevo valor en *out_volume.
int effects_advance_volume_tick(int channel, uint8_t *out_volume);

// Called from triger_note on a fresh key-on: cancels any slide in 
// progress and resets the vibrato phase -- there isn't need to keep
// sliding before the sample resets from frame 0.
void effects_reset_channel(int channel, uint32_t new_sr);
