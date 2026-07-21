#include "effects.h"
#include "channel_state.h"

// Minimum raw sample rate a Porta Down (or a runaway slide of any kind) is
// allowed to reach. Without a floor, repeated slides-down could underflow
// past 0 and wrap to a huge unsigned value -- an audible, ugly glitch, not
// a graceful silence. This isn't a value IT specifies; it's a defensive
// floor for our own linear approximation.
#define MIN_RAW_SR 100

// Linear slide step per tick. IT's real formula is logarithmic
// (2^(param*4/768)) which needs a fractional exponent -- not affordable
// without an FPU. We approximate with a straight linear step on the raw
// sample rate instead; for slides under ~1s the audible difference is
// negligible. Tune this constant by ear against a reference player.
#define PORTA_STEP_SCALE 32

// Same spirit as PORTA_STEP_SCALE: IT's real Porta Down/Up formula
// operates in period units (Amiga-style), not linear sample-rate units.
// Since we already approximate Tone Portamento linearly, Porta Down/Up
// reuses the exact same scale for consistency -- both move through the
// same current_sr space, so a mismatched scale would make G glides and E/F
// glides feel like two different speeds for what should be comparable
// effect magnitudes.
#define RAW_PORTA_STEP_SCALE PORTA_STEP_SCALE

// Vibrato depth-to-sample-rate scale -- ONLY used when linear_slides = 1
// (semitone ratio), a path no test song exercises yet.
// For linear_slides = 0 (the tested case, see IT_PERIOD_CONST below) there
// isn't any constant to tune: the period formula gives the correct
// magnitude with exact reciprocal arithmetic.
#define VIBRATO_STEP_SCALE 24

// Fixed constant of the IT format to convert between frequency and period
// in the old slide model (ST3/Amiga) -- NOT a value to calibrate, it's the
// same constant for every song that uses this mode
// (period = IT_PERIOD_CONST / freq). Confirmed against sirens.it,
// willy.it and cantstopcoming.it (all three converted to .it from
// trackers using this mode, linear_slides=0 in their header).
#define IT_PERIOD_CONST 3546895UL

static int g_linear_slides = 0; // 0 = periodo (Amiga/ST3), 1 = ratio de semitono
static int g_old_effects   = 0; // afecta el calculo de vibrato, ver effects_advance_pitch_tick

void effects_configure(int linear_slides, int old_effects) {
    g_linear_slides = linear_slides;
    g_old_effects   = old_effects;
}

static uint32_t freq_to_period(uint32_t freq) {
    if (freq == 0) return 0xFFFFFFFFUL;
    return IT_PERIOD_CONST / freq;
}

static uint32_t period_to_freq(uint32_t period) {
    if (period == 0) return 0xFFFFFFFFUL;
    return IT_PERIOD_CONST / period;
}

// Decodes IT's Dxy Volume Slide param: hi nibble = slide up amount, lo
// nibble = slide down amount, exactly one of them is nonzero for a valid
// slide. hi==0xF or lo==0xF (with the other nonzero) means a "fine" slide,
// applied once immediately instead of per-tick.
// commandvalue==0 (effect memory / "reuse last param") is NOT handled yet:
// an open gap, not exercised by any test song so far.
void apply_volume_slide(int channel, uint8_t param) {
    ChannelState *state = &g_channel_state[channel];
    uint8_t hi = (param >> 4) & 0xF;
    uint8_t lo = param & 0xF;

    if (hi == 0xF && lo != 0xF) {
        int new_vol = (int)state->current_volume - lo; // fine slide down, once
        state->current_volume = (new_vol < 0) ? 0 : (uint8_t)new_vol;
        state->volslide_delta = 0;
    } else if (lo == 0xF && hi != 0xF) {
        int new_vol = (int)state->current_volume + hi; // fine slide up, once
        state->current_volume = (new_vol > IT_VOLUME_MAX) ? IT_VOLUME_MAX : (uint8_t)new_vol;
        state->volslide_delta = 0;
    } else if (hi == 0 && lo != 0) {
        state->volslide_delta = -(int8_t)lo; // regular slide down, per tick
    } else if (lo == 0 && hi != 0) {
        state->volslide_delta = (int8_t)hi;  // regular slide up, per tick
    }
}

// Porta Down (sign=-1) / Porta Up (sign=+1). Unlike Tone Portamento, these
// have no destination note -- raw_porta_delta just keeps pushing current_sr
// every tick until a fresh key-on cancels it (see effects_reset_channel).
void apply_porta_raw(int channel, uint8_t param, int sign) {
    ChannelState *state = &g_channel_state[channel];

    if (param >= 0xE0) {
        // Fine (0xE0-0xEF) / extra-fine (0xF0-0xFF): applied once, right
        // now, not per tick -- untested by any current test song (every
        // real E/F value seen so far is <=0xDF), but costs nothing to
        // have ready.
        int magnitude = (param & 0x0F) * ((param >= 0xF0) ? 1 : 4);
        int32_t new_sr = (int32_t)state->current_sr + sign * magnitude * RAW_PORTA_STEP_SCALE;
        state->current_sr = (new_sr < MIN_RAW_SR) ? MIN_RAW_SR : (uint32_t)new_sr;
        state->raw_porta_delta = 0;
    } else {
        // Regular: whole byte is the per-tick magnitude (unlike Volume
        // Slide, this isn't split into hi/lo nibbles).
        state->raw_porta_delta = sign * (int32_t)param * RAW_PORTA_STEP_SCALE;
    }
}

// Vibrato (Hxy): x = speed (phase advance per tick), y = depth. 0 in either
// nibble means "reuse the last nonzero value" (effect memory).
void apply_vibrato_params(int channel, uint8_t param) {
    ChannelState *state = &g_channel_state[channel];
    uint8_t speed = (param >> 4) & 0xF;
    uint8_t depth = param & 0xF;
    if (speed != 0) state->vibrato_speed = speed;
    if (depth != 0) state->vibrato_depth = depth;
}

void effects_reset_channel(int channel, uint32_t new_sr) {
    ChannelState *state = &g_channel_state[channel];
    state->current_sr = new_sr;
    state->target_sr  = 0;
    state->raw_porta_delta = 0;
    // Vibrato phase resets on a new note (common tracker convention), but
    // speed/depth are intentionally left untouched -- real IT vibrato is
    // "sticky" per channel, not cancelled by every plain note the way a
    // slide is. It only changes when a new H command explicitly sets it.
    state->vibrato_phase = 0;
}

// Table indexed by an external vibrato sine table, set once at startup --
// see sequencer_bind(). Kept here (not duplicated) since only vibrato needs it.
static const int8_t *g_vibrato_sine_table;

void effects_set_vibrato_table(const int8_t *table) {
    g_vibrato_sine_table = table;
}

int effects_advance_pitch_tick(int channel, uint32_t *out_final_sr) {
    ChannelState *state = &g_channel_state[channel];
    int pitch_dirty = 0;

    if (state->target_sr != 0) {
        int32_t step = (int32_t)state->last_porta_param * PORTA_STEP_SCALE;
        int32_t diff = (int32_t)state->target_sr - (int32_t)state->current_sr;

        if (diff > 0) {
            state->current_sr += (diff < step) ? diff : step;
        } else {
            state->current_sr -= (-diff < step) ? -diff : step;
        }

        if (state->current_sr == state->target_sr) {
            state->target_sr = 0; // arrived, stop sliding
        }
        pitch_dirty = 1;
    }

    // Porta Down/Up: same idea as tone portamento's step, but with no
    // destination -- just keeps pushing current_sr until something else
    // stops it (a fresh key-on, or the natural MIN_RAW_SR floor).
    if (state->raw_porta_delta != 0) {
        int32_t new_sr = (int32_t)state->current_sr + state->raw_porta_delta;
        state->current_sr = (new_sr < MIN_RAW_SR) ? MIN_RAW_SR : (uint32_t)new_sr;
        pitch_dirty = 1;
    }

    // Vibrato: computed fresh every tick as a temporary offset on top of
    // current_sr, never folded into current_sr itself -- otherwise the
    // oscillation would permanently drift the pitch instead of wobbling
    // around it.
    //
    // Follows the real flowchart of IT (ITTECH.TXT / wiki.multimedia.cx):
    //   v = wave * depth
    //   if old_effects: v = ~(v<<1)      // compat quirk inherited from ST3
    //   sign = (v<0) ? -1 : +1; v = abs(v)
    //   v = (v+32) >> 6
    // In linear_slides mode the result is in 1/16 (or 1/64 fine) semitone
    // units, which would need a Q16.16 ratio lookup table (2^(unit/192))
    // not yet built -- VIBRATO_STEP_SCALE is a placeholder for that path.
    // No test song exercises it (all three use linear_slides=0).
    //
    // In period mode (Amiga/ST3 native -- sirens.it/willy.it/
    // cantstopcoming.it), 'v' is direct period units: no calibrated
    // constant needed, exact reciprocal arithmetic
    // (period = IT_PERIOD_CONST / freq).
    int32_t vibrato_offset = 0;
    if (state->vibrato_depth != 0) {
        int8_t wave = g_vibrato_sine_table[state->vibrato_phase];
        int32_t v = (int32_t)wave * (int32_t)state->vibrato_depth;
        if (g_old_effects) {
            v = ~(v << 1); // == -(v*2 + 1), ST3 compatibility quirk
        }
        int sign = (v < 0) ? -1 : 1;
        if (v < 0) v = ~v; // == -(v+1), unsigned magnitude
        v = (v + 32) >> 6;

        if (g_linear_slides) {
            vibrato_offset = sign * v * VIBRATO_STEP_SCALE; // placeholder, see above
        } else {
            uint32_t base_period = freq_to_period(state->current_sr);
            // sign>0 (upswing) reduces the period -> increases the pitch.
            uint32_t new_period = (uint32_t)((int32_t)base_period - sign * v);
            vibrato_offset = (int32_t)period_to_freq(new_period) - (int32_t)state->current_sr;
        }
        state->vibrato_phase = (state->vibrato_phase + state->vibrato_speed) & 63;
        pitch_dirty = 1;
    }

    if (pitch_dirty) {
        *out_final_sr = (uint32_t)((int32_t)state->current_sr + vibrato_offset);
    }
    return pitch_dirty;
}

int effects_advance_volume_tick(int channel, uint8_t *out_volume) {
    ChannelState *state = &g_channel_state[channel];
    if (state->volslide_delta == 0) return 0;

    int new_vol = (int)state->current_volume + state->volslide_delta;
    if (new_vol < 0) new_vol = 0;
    if (new_vol > IT_VOLUME_MAX) new_vol = IT_VOLUME_MAX;
    state->current_volume = (uint8_t)new_vol;

    *out_volume = state->current_volume;
    return 1;
}
