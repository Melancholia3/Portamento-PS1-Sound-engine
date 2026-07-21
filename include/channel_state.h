#pragma once
#include <stdint.h>

#define NUM_LOGICAL_CHANNELS 24

#define IT_VOLUME_MAX  64      // IT's own volume scale is 0-64, not 0-255
#define SPU_VOLUME_MAX 0x3fff  // max value SpuSetVoiceVolume accepts

// Per-channel playback state needed for tone portamento, raw porta,
// volume slide and vibrato. None of this has a concept in the SPU itself
// -- SpuSetVoicePitch/SpuSetVoiceVolume just set a value each call -- so we
// have to walk/oscillate these ourselves, one tick at a time. Owned and
// mutated by effects.c; sequencer.c reads current_sr/current_volume to
// decide what to actually write to hardware each tick.
typedef struct {
    uint32_t current_sr;        // raw SPU sample rate currently playing
    uint32_t target_sr;         // where a slide is heading, 0 = no slide active
    uint8_t  last_porta_param;  // effect memory: last nonzero portamento speed

    // Porta Down/Up (E/F): unlike Tone Portamento (G), these have no
    // destination note -- they just push current_sr in one direction every
    // tick until something else stops them (a fresh key-on, or another
    // command). Signed: negative for Porta Down, positive for Porta Up.
    int32_t raw_porta_delta;

    uint8_t current_volume;     // 0-64, IT's own volume scale
    int8_t  volslide_delta;     // signed units per tick, 0 = no slide active

    // Vibrato (H): oscillates AROUND current_sr, never permanently changes
    // it -- unlike every other effect above, which mutate current_sr
    // directly, vibrato's offset is added only at the moment of the
    // SpuSetVoicePitch call and forgotten immediately after.
    uint8_t vibrato_speed;  // phase advance per tick
    uint8_t vibrato_depth;  // 0 = no vibrato active
    uint8_t vibrato_phase;  // 0-63, index into the vibrato sine table
} ChannelState;

extern ChannelState g_channel_state[NUM_LOGICAL_CHANNELS];
