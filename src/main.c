#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "hw_init.h"
#include "tnt_format.h"
#include "sequencer.h"
#include "tempo.h"
#include "samples_manifest.h"

// Diagnostic mode: uploads each sample and plays it alone on voice 0 for
// ~1 second, printing c5speed/offset/has_loop per sample. Runs before the
// main sequencer loop; set to 0 to skip and go straight to song playback.
#define SAMPLE_DIAGNOSTIC_MODE 0

#if SAMPLE_DIAGNOSTIC_MODE
    #define DPRINTF(fmt, ...) printf(fmt, ##__VA_ARGS__)
#else
    #define DPRINTF(fmt, ...) ((void)0)
#endif


extern const uint8_t song_data[];

int main(void) {
    // GPU reset via GP1 command 0x00. No DISPENV/DRAWENV needed -- this engine
    // drives audio only. The single GP1 write silences any stale GPU state
    // inherited from the BIOS splash screen without touching display output.
    HW_U32(0x1f801814) = 0x00000000u;





    spuInit();
    init_sample_blobs();

    const TNTHeader *header = (const TNTHeader *) song_data;
    if (memcmp(header->magic, "TNT\0", 4) != 0) {
        for (int i = 0; i <60; i++){
            printf("Incorrect File loaded, Maybe it's Corrupt? \n");
                    printf("magic: %c%c%c%c (hex: %02x %02x %02x %02x)\n",
               header->magic[0] >= 32 && header->magic[0] < 127 ? header->magic[0] : '?',
               header->magic[1] >= 32 && header->magic[1] < 127 ? header->magic[1] : '?',
               header->magic[2] >= 32 && header->magic[2] < 127 ? header->magic[2] : '?',
               header->magic[3] >= 32 && header->magic[3] < 127 ? header->magic[3] : '?',
               (unsigned char)header->magic[0],
               (unsigned char)header->magic[1],
               (unsigned char)header->magic[2],
               (unsigned char)header->magic[3]);
            waitVBlank();
        }
        while (1) {}
        
    }
    
    const TNTSampleEntry *samples =
        (const TNTSampleEntry *)(song_data + sizeof(TNTHeader));
    const uint32_t *pitch_table =
        (const uint32_t *)(song_data + header->offset_pitch_table);
    const uint32_t *subticks_per_tick_q16 =
        (const uint32_t *)(song_data + header->offset_tempo_table);
    const int8_t *vibrato_sine_table =
        (const int8_t *)(song_data + header->offset_vibrato_table);
    const uint8_t *orders =
        (const uint8_t *)(song_data + header->offset_orders);
    const TNTCell *patterns =
        (const TNTCell *)(song_data + header->offset_patterns);

    SPU_VOL_MAIN_LEFT  = 0x3fff;
    SPU_VOL_MAIN_RIGHT = 0x3fff;

    uint32_t prev_end = 0;
    for (int i = 0; i < header->num_samples; i++) {
        uint32_t start = samples[i].offset_adpcm;
        uint32_t size  = g_sample_blobs[i].size;
        uint32_t end   = start + size;
        printf("sample %d -> SPU 0x%x, size %u, end 0x%x%s\n",
               i, start, size, end,
               (i > 0 && start < prev_end) ? "  <-- OVERLAP with previous!" : "");
        prev_end = end;

        spuUpload(start, g_sample_blobs[i].data, size);
    }



#if SAMPLE_DIAGNOSTIC_MODE
    printf("=== SAMPLE_DIAGNOSTIC_MODE: %d samples ===\n", header->num_samples);
    for (int i = 0; i < header->num_samples; i++) {
        printf("sample %d: c5speed=%u has_loop=%d offset=0x%x\n",
               i, samples[i].c5speed, samples[i].has_loop, samples[i].offset_adpcm);

        // Set voice 0 address, pitch, and volume before key-on.
        // sampleRepeatAddr mirrors sampleStartAddr for non-looping playback here.
        SPU_VOICES[0].sampleStartAddr  = (uint16_t)(samples[i].offset_adpcm >> 3);
        SPU_VOICES[0].sampleRepeatAddr = (uint16_t)(samples[i].offset_adpcm >> 3);
        SPU_VOICES[0].sampleRate       = getSPUSampleRate(samples[i].c5speed);
        SPU_VOICES[0].volumeLeft       = 0x3fff;
        SPU_VOICES[0].volumeRight      = 0x3fff;
        SPU_VOICES[0].adsrHi           = 0x00cf;  // ADSR1: fast attack, decay_shift=0xc, sustain_level=0xf max -- see sequencer.c trigger_note for the full explanation of the adsrLo/adsrHi swap bug this fixes
        SPU_VOICES[0].adsrLo           = 0x00e0;  // ADSR2: sustain held, fast release
        SPU_KEY_ON_LOW  = 1u;  // key-on voice 0
        SPU_KEY_ON_HIGH = 0;

        for (int frame = 0; frame < 60; frame++) waitVBlank();

        SPU_KEY_OFF_LOW  = 1u; // key-off voice 0
        SPU_KEY_OFF_HIGH = 0;
        for (int frame = 0; frame < 15; frame++) waitVBlank();
    }
    printf("=== SAMPLE_DIAGNOSTIC_MODE: done, starting song ===\n");
#endif

    DPRINTF("DEBUG: calling sequencer_bind\n");
    sequencer_bind(orders, header->num_orders, patterns, samples, pitch_table, vibrato_sine_table);
    DPRINTF("DEBUG: calling sequencer_configure\n");
    sequencer_configure(header->num_channels, header->slide_flags & 1, (header->slide_flags >> 1) & 1);
    DPRINTF("DEBUG: calling tempo_init\n");
    tempo_init(header->initial_speed, header->initial_tempo, subticks_per_tick_q16);
    DPRINTF("DEBUG: tempo_init done, num_channels=%d\n", header->num_channels);

    // Timer2 is driven as a free-running counter, polled from inside
    // waitVBlank()'s spin loop (checkTimer2Tick()) rather than via a
    // hardware IRQ handler -- see hw_init.h for why. setInterruptCallback()
    // is now a no-op kept only for call-site compatibility.
    DPRINTF("DEBUG: calling setInterruptCallback\n");
    setInterruptCallback(IRQ_IDX_TIMER2, timer_isr);
    DPRINTF("DEBUG: setInterruptCallback RETURNED\n");
    DPRINTF("DEBUG: setInterruptCallback done, calling timer2Start\n");
    timer2Start(TIMER2_RELOAD);
    DPRINTF("DEBUG: timer2Start done, entering main loop\n");

    // --- NOW PLAYING INFO ---
    printf("========================================\n");
    printf("  Now Playing: %.26s\n", header->song_name);
    printf("  Tempo: %d  |  Speed: %d\n", header->initial_tempo, header->initial_speed);
    printf("  Channels: %d  |  Patterns: %d  |  Orders: %d\n",
           header->num_channels, header->num_patterns, header->num_orders);
    printf("  Samples: %d  |  Linear slides: %s  |  Old effects: %s\n",
           header->num_samples,
           (header->slide_flags & 1) ? "ON" : "OFF",
           (header->slide_flags & 2) ? "ON" : "OFF");
    printf("========================================\n");

    while (1) {
        checkTimer2Tick();

        /*

        waitVBlank();

        static int vsync_count    = 0;
        static int last_isr_count = 0;
        static int last_row_count = 0;
        vsync_count++;

        if (vsync_count >= 60) {
            vsync_count = 0;
            int isr_now = tempo_get_isr_fire_count();
            int row_now = sequencer_get_row_count();
            printf("1s real: ISR fired %d times, rows advanced %d, raw timer2 ticks/sec=%u mode=0x%x\n",
                   isr_now - last_isr_count, row_now - last_row_count,
                   (unsigned)getAndResetRawTimer2TickAccum(), (unsigned)COUNTERS[2].mode);
            last_isr_count = isr_now;
            last_row_count = row_now;
        }
            */   
    }
         
    return 0;
}