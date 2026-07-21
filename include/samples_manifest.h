#ifndef SAMPLES_MANIFEST_H
#define SAMPLES_MANIFEST_H

#include <stdint.h>

extern const uint8_t sample_00[];
extern const uint32_t sample_00_size;
extern const uint8_t sample_01[];
extern const uint32_t sample_01_size;
extern const uint8_t sample_02[];
extern const uint32_t sample_02_size;
extern const uint8_t sample_03[];
extern const uint32_t sample_03_size;
extern const uint8_t sample_04[];
extern const uint32_t sample_04_size;
extern const uint8_t sample_05[];
extern const uint32_t sample_05_size;
extern const uint8_t sample_06[];
extern const uint32_t sample_06_size;
extern const uint8_t sample_07[];
extern const uint32_t sample_07_size;
extern const uint8_t sample_08[];
extern const uint32_t sample_08_size;
extern const uint8_t sample_09[];
extern const uint32_t sample_09_size;
extern const uint8_t sample_10[];
extern const uint32_t sample_10_size;
extern const uint8_t sample_11[];
extern const uint32_t sample_11_size;
extern const uint8_t sample_12[];
extern const uint32_t sample_12_size;

typedef struct {
    const uint8_t *data;
    uint32_t size;
} SampleBlob;

#define NUM_SAMPLES 13

static SampleBlob g_sample_blobs[NUM_SAMPLES];

static inline void init_sample_blobs(void) {
    g_sample_blobs[0].data = sample_00;
    g_sample_blobs[0].size = sample_00_size;
    g_sample_blobs[1].data = sample_01;
    g_sample_blobs[1].size = sample_01_size;
    g_sample_blobs[2].data = sample_02;
    g_sample_blobs[2].size = sample_02_size;
    g_sample_blobs[3].data = sample_03;
    g_sample_blobs[3].size = sample_03_size;
    g_sample_blobs[4].data = sample_04;
    g_sample_blobs[4].size = sample_04_size;
    g_sample_blobs[5].data = sample_05;
    g_sample_blobs[5].size = sample_05_size;
    g_sample_blobs[6].data = sample_06;
    g_sample_blobs[6].size = sample_06_size;
    g_sample_blobs[7].data = sample_07;
    g_sample_blobs[7].size = sample_07_size;
    g_sample_blobs[8].data = sample_08;
    g_sample_blobs[8].size = sample_08_size;
    g_sample_blobs[9].data = sample_09;
    g_sample_blobs[9].size = sample_09_size;
    g_sample_blobs[10].data = sample_10;
    g_sample_blobs[10].size = sample_10_size;
    g_sample_blobs[11].data = sample_11;
    g_sample_blobs[11].size = sample_11_size;
    g_sample_blobs[12].data = sample_12;
    g_sample_blobs[12].size = sample_12_size;
}

#endif
