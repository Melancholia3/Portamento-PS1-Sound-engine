#include "spu.h"
#include "hw_init.h"
#include "sequencer.h"
#include "channel_state.h"
#include "effects.h"
#include "tempo.h"

// Initial default: identity mapping, channel N always plays on voice N.
// Kept as a table (not hardcoded) in case a future song ever needs a
// different arrangement (e.g. reserving a voice for a fixed sound effect).
static const int VOICE_FOR_CHANNEL[NUM_LOGICAL_CHANNELS] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11,
    12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23
};

ChannelState g_channel_state[NUM_LOGICAL_CHANNELS];

static int g_num_channels = NUM_LOGICAL_CHANNELS; // from header, see sequencer_configure()

static int current_order = 0;
static int current_row   = 0;

// Set when a B (Position Jump) or C (Pattern Break) command fires this row.
// Applied at the end of sequencer_advance_row instead of the normal
// row/order increment. target_order == -1 means "no explicit order from B
// -- default to current_order+1", which is C's own default when it appears
// alone.
static int g_jump_pending      = 0;
static int g_jump_target_order = -1;
static int g_jump_target_row   = 0;

static const uint8_t         *g_orders;
static uint16_t               g_num_orders;
static const TNTCell        *g_patterns;
static const TNTSampleEntry *g_samples;
static const uint32_t        *g_pitch_table;

static volatile int g_row_count = 0;

static int g_debug_order   = 0;
static int g_debug_pattern = 0;

void sequencer_bind(const uint8_t *orders, uint16_t num_orders,
                     const TNTCell *patterns, const TNTSampleEntry *samples,
                     const uint32_t *pitch_table, const int8_t *vibrato_sine_table) {
    g_orders      = orders;
    g_num_orders  = num_orders;
    g_patterns    = patterns;
    g_samples     = samples;
    g_pitch_table = pitch_table;
    effects_set_vibrato_table(vibrato_sine_table);
}

void sequencer_configure(int num_channels, int linear_slides, int old_effects) {
    // 0 => old .TNT without this camp must be regenerated, or, the song doesn´t 
    // really have notes; NUM_LOGICAL_CHANNELS => safety threshold if there is a
    // corrupt value more high than the defined channels used 
    g_num_channels = num_channels;
    if (g_num_channels == 0 || g_num_channels > NUM_LOGICAL_CHANNELS) {
        g_num_channels = NUM_LOGICAL_CHANNELS;
    }
    effects_configure(linear_slides, old_effects);
}

static uint32_t compute_voice_sr(uint8_t note, uint8_t instrument,
                                  const TNTSampleEntry *samples, const uint32_t *pitch_table) {
    uint32_t c5speed  = samples[instrument].c5speed;
    uint32_t mult_q16 = pitch_table[note];
    return (uint32_t)(((uint64_t)c5speed * mult_q16) >> 16);
}

static void trigger_note(int channel, uint8_t note, uint8_t instrument, uint8_t command, uint8_t commandvalue,
                          uint8_t volpan, const TNTSampleEntry *samples, const uint32_t *pitch_table) {
    ChannelState *state = &g_channel_state[channel];
    int voice = VOICE_FOR_CHANNEL[channel];

    // Tone portamento: memorize the effect speed (0 means "reuse last"),
    // set a new slide target if a note came with it, and let
    // sequencer_on_tick's effects_advance_pitch_tick do the actual sliding
    // on every timer tick. No key-on here -- that would hard-restart the
    // sample instead of gliding into the new pitch.
    if (command == CMD_TONE_PORTA && state->current_sr != 0) {
        if (commandvalue != 0) {
            state->last_porta_param = commandvalue;
        }
        if (note != 255) {
            state->target_sr = compute_voice_sr(note, instrument, samples, pitch_table);
        }
        return;
    }

    if (note == 255 || note > 119) return;

    uint32_t sr = compute_voice_sr(note, instrument, samples, pitch_table);

    // Real per-note volume from the .it volume column (0-64). Panning
    // values (128-192) and "no volpan on this row" both fall back to max --
    // no test song uses panning yet (confirmed by scanning every volpan in
    // it_parser), and IT's real fallback would be the sample/instrument's
    // own default volume, which we don't parse yet 

    state->current_volume = (volpan <= IT_VOLUME_MAX) ? volpan : IT_VOLUME_MAX;
    state->volslide_delta = 0;
    uint16_t spu_vol = (uint16_t)((uint32_t)state->current_volume * SPU_VOLUME_MAX / IT_VOLUME_MAX);

    // sampleStartAddr and sampleRepeatAddr both take byte_address >> 3.
    // sampleRepeatAddr is set to match sampleStartAddr here; the SPU hardware
    // overwrites it automatically to the actual loop-start point when it
    // encounters a loop-start flag in the ADPCM stream.

    uint16_t spu_addr = (uint16_t)(samples[instrument].offset_adpcm >> 3);
    SPU_VOICES[voice].sampleStartAddr  = spu_addr;
    SPU_VOICES[voice].sampleRepeatAddr = spu_addr;
    SPU_VOICES[voice].sampleRate       = getSPUSampleRate(sr);
    SPU_VOICES[voice].volumeLeft       = spu_vol;
    SPU_VOICES[voice].volumeRight      = spu_vol;

    // TODO: generic ADSR for all of the samples,
    // 
    SPU_VOICES[voice].adsrLo = 0x00ff;  // SPU_CH_ADSR1 equivalent
    SPU_VOICES[voice].adsrHi = 0x5f00;  // SPU_CH_ADSR2 equivalent


    // Key-on covers all 24 voices split across two 16-bit registers:
    // voices 0-15 go in KEY_ON_LOW, voices 16-23 go in KEY_ON_HIGH (bits 0-7).
    if (voice < 16) {
        SPU_KEY_ON_LOW = (uint16_t)(1u << voice);
    } else {
        SPU_KEY_ON_HIGH = (uint16_t)(1u << (voice - 16));
    }   

    // Fresh key-on always cancels any slide in progress -- there is nothing
    // sensible to glide from once the sample restarted from frame 0.
    effects_reset_channel(channel, sr);
}

// Called every timer tick (not just on row boundaries) to advance any
// per-tick effects in progress: tone portamento, raw porta, vibrato and
// volume slide. This is the piece that must run independent of row
// boundaries, so a per-tick glide has somewhere to advance every tick, not
// just once per row.

void sequencer_on_tick(void) {
    for (int ch = 0; ch < g_num_channels; ch++) {
        int voice = VOICE_FOR_CHANNEL[ch];

        uint32_t final_sr;
        if (effects_advance_pitch_tick(ch, &final_sr)) {
            SPU_VOICES[voice].sampleRate = getSPUSampleRate(final_sr);
        }

        uint8_t new_volume;
        if (effects_advance_volume_tick(ch, &new_volume)) {
            uint16_t spu_vol = (uint16_t)((uint32_t)new_volume * SPU_VOLUME_MAX / IT_VOLUME_MAX);
            SPU_VOICES[voice].volumeLeft  = spu_vol;
            SPU_VOICES[voice].volumeRight = spu_vol;
        }
    }
}

static const TNTCell *get_pattern(const TNTCell *patterns_base, int pattern_index) {
    return patterns_base + (pattern_index * TNT_ROWS_PER_PATTERN * g_num_channels);
}

void sequencer_advance_row(void) {
    g_row_count++;
    uint8_t pattern_index;

    // Resolve the active pattern, skipping markers in the order list.
    // Bounded by g_num_orders: a malformed .TNT whose orders[] contains
    // only IT_ORDER_SKIP/IT_ORDER_END (no real pattern index at all) must
    // never spin here forever -- this runs inside the Timer2 ISR, so an
    // unbounded loop here hangs the whole system with interrupts disabled.
    int guard = g_num_orders + 1;
    for (;;) {
        pattern_index = g_orders[current_order];
        if (pattern_index == IT_ORDER_END) {
            current_order = 0; // End of the song -- loop from the start
        } else if (pattern_index == IT_ORDER_SKIP) {
            current_order = (current_order + 1) % g_num_orders;
        } else {
            break; // pattern_index is the real pattern index
        }
        if (--guard <= 0) return; // no real pattern anywhere in orders[]; bail out this tick
    }

    const TNTCell *pattern = get_pattern(g_patterns, pattern_index);
    const TNTCell *row     = pattern + (current_row * g_num_channels);
    g_debug_order   = current_order;
    g_debug_pattern = pattern_index;

    // Speed/Tempo are global, not per-channel, but IT still encodes them on
    // whichever channel's cell happened to carry the effect that row -- so
    // we scan all channels for these two before doing any note triggers.

    for (int ch = 0; ch < g_num_channels; ch++) {
        if (row[ch].command == CMD_SET_SPEED) {
            tempo_apply_speed(row[ch].commandvalue);

        } else if (row[ch].command == CMD_TEMPO && row[ch].commandvalue >= 32) {
            // values 0-31 are "tempo slide", not an absolute tempo -- not
            // supported yet 
            tempo_apply_tempo(row[ch].commandvalue);

        } else if (row[ch].command == CMD_VOLUME_SLIDE) {
            apply_volume_slide(ch, row[ch].commandvalue);

        } else if (row[ch].command == CMD_POSITION_JUMP) {
            // B sets the target order explicitly. If a C also fires this
            // row (checked below/above independent of scan order), its row
            // wins over the default row 0.
            g_jump_pending = 1;
            g_jump_target_order = row[ch].commandvalue;

        } else if (row[ch].command == CMD_PATTERN_BREAK) {
            // C alone means "go to the NEXT order in sequence" (not order
            // 0!) at the given row. If a B also fired this row, its order
            // takes precedence -- see the resolve step below.
            g_jump_pending = 1;
            g_jump_target_row = row[ch].commandvalue;

        } else if (row[ch].command == CMD_PORTA_DOWN) {
            apply_porta_raw(ch, row[ch].commandvalue, -1);

        } else if (row[ch].command == CMD_PORTA_UP) {
            apply_porta_raw(ch, row[ch].commandvalue, +1);

        } else if (row[ch].command == CMD_VIBRATO) {
            apply_vibrato_params(ch, row[ch].commandvalue);
        }
    }

    for (int ch = 0; ch < g_num_channels; ch++) {
        trigger_note(ch, row[ch].note, row[ch].instrument,
                     row[ch].command, row[ch].commandvalue,
                     row[ch].volpan, g_samples, g_pitch_table);
    }

    if (g_jump_pending) {
        // C alone (target_order still -1) means "next order in sequence",
        // never "back to order 0" -- that distinction is exactly the bug
        // this fixes: the old wraparound-to-0 behavior only applies when
        // there's genuinely no B/C and we naturally hit the song end.
        int target_order = (g_jump_target_order >= 0) ? g_jump_target_order : (current_order + 1);
        current_order = (target_order < g_num_orders) ? target_order : 0; // defensive clamp
        current_row   = g_jump_target_row;

        g_jump_pending      = 0;
        g_jump_target_order = -1;
        g_jump_target_row   = 0;
    } else {
        current_row++;
        if (current_row >= TNT_ROWS_PER_PATTERN) {
            current_row = 0;
            current_order = (current_order + 1) % g_num_orders;
        }
    }
}

int sequencer_get_row_count(void) {
    return g_row_count;
}