#pragma once
#include <stdint.h>



typedef struct __attribute__((packed)) {
    char     magic[4];
    char     song_name[26];
    uint8_t  _pad_name[2];
    uint16_t num_samples;
    uint16_t num_patterns;
    uint16_t num_orders;
    uint8_t  initial_speed;
    uint8_t  initial_tempo;
    uint32_t offset_pitch_table;
    uint32_t offset_tempo_table;
    uint32_t offset_orders;
    uint32_t offset_patterns;
    uint8_t  num_channels;   // 0-24: voices reserved for music playback
    uint8_t  slide_flags;    // bit0: linear_slides, bit1: old_effects (IT Flags 0x08/0x10)
    uint8_t  _reserved[2];
    uint32_t offset_vibrato_table;
} TNTHeader;

typedef struct __attribute__((packed)) {
    uint32_t offset_adpcm;
    uint32_t c5speed;
    uint8_t  has_loop;
    uint8_t  _pad[3];
} TNTSampleEntry;

typedef struct __attribute__((packed)) {
    uint8_t note;
    uint8_t instrument;
    uint8_t command;
    uint8_t commandvalue;
    uint8_t volpan; // 0-64 = volume, 128-192 = panning (panning not handled yet), 255 = none
} TNTCell;

#define VOLPAN_NONE 255 // sentinel: no volpan on this cell

// Command IDs match IT's own effect letters, 1-indexed (A=1, B=2, ... G=7).
// Only the ones this runtime actually understands get a name here; anything
// else just falls through as "no recognized effect".
#define CMD_NONE          0
#define CMD_SET_SPEED     1   // letter A
#define CMD_POSITION_JUMP 2   // letter B
#define CMD_PATTERN_BREAK 3   // letter C
#define CMD_VOLUME_SLIDE  4   // letter D
#define CMD_PORTA_DOWN    5   // letter E
#define CMD_PORTA_UP      6   // letter F
#define CMD_TONE_PORTA    7   // letter G
#define CMD_VIBRATO       8   // letter H
#define CMD_TEMPO         20  // letter T

#define TNT_PITCH_ENTRIES        120
#define TNT_ROWS_PER_PATTERN      64


#define IT_ORDER_SKIP 254
#define IT_ORDER_END  255
