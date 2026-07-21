// hw_init.h — Bare-metal replacements for PSn00bSDK runtime calls.
// Covers: SPU init + DMA upload, Timer 2 setup, VBlank polling.
// Depends only on spu.h (already in include/) which pulls hwregs.h with HW_U16/HW_U32.

#pragma once
#include <stdint.h>
#include "spu.h"

// ---------------------------------------------------------------------------
// SPU DMA (channel 4)
// ---------------------------------------------------------------------------

// DMA channel layout: each channel is 16 bytes (MADR, BCR, CHCR + pad).
struct BareDMARegs { uintptr_t MADR; uint32_t BCR; uint32_t CHCR; uint32_t pad; };
#define DMA_CTRL  ((volatile struct BareDMARegs *)0x1f801080)
#define DMA_SPU   4

// DMA Priority Control Register: bit 19 enables SPU DMA channel 4.
#define DPCR      HW_U32(0x1f8010f0)

// SPU bus timing tweak applied before each DMA transfer (from reverse-eng.).
#define SBUS_SPU  HW_U32(0x1f801014)

// ---------------------------------------------------------------------------
// Timer 2
// ---------------------------------------------------------------------------

// Timer 2 register layout (value/mode/target) is already declared as
// `struct Counter` + `COUNTERS` in counters.h, pulled in transitively via
// spu.h -> hwregs.h -> counters.h. Reuse that instead of redefining it here.

// ---------------------------------------------------------------------------
// IRQ registers and bitmask constants
// ---------------------------------------------------------------------------

// IREG: interrupt status. Clear a bit by writing 0 to it; writes of 1 are no-ops.
// IMASK: interrupt enable mask. A bit must be set here for its IRQ to reach the CPU.
#define IREG   HW_U32(0xbf801070)
#define IMASK  HW_U32(0xbf801074)

#define IRQ_BIT_VBLANK  (1u << 0)
#define IRQ_BIT_TIMER2  (1u << 6)
#define IRQ_IDX_TIMER2  6   // index passed to setInterruptCallback() for Timer 2

// ---------------------------------------------------------------------------
// BIOS critical section wrappers
// ---------------------------------------------------------------------------

// Disables interrupts. Returns non-zero if they were enabled before this call.
// Always pair with leaveCriticalSection() when the return was non-zero.
static inline int enterCriticalSection(void) {
    register int r asm("v0");
    __asm__ volatile("syscall 1" : "=r"(r) : : "a0", "a1", "a2");
    return r;
}

// Re-enables interrupts. Call only if enterCriticalSection() returned non-zero.
static inline void leaveCriticalSection(void) {
    __asm__ volatile("syscall 2");
}

// ---------------------------------------------------------------------------
// SPU helpers
// ---------------------------------------------------------------------------

// Converts a playback frequency in Hz to the SPU pitch register value.
// SPU hardware: 0x1000 (4096) = 44100 Hz. Relationship is linear.
static inline uint16_t getSPUSampleRate(uint32_t hz) {
    return (uint16_t)((uint64_t)hz * 4096u / 44100u);
}

// Full SPU init: enables DMA channel, silences all 24 voices, brings SPU up
// in a known state. Must be called once at startup before any spuUpload().
static inline void spuInit(void) {
    DPCR           |= 0x000b0000u;   // enable SPU DMA ch4, set priority bits

    SPU_VOL_MAIN_LEFT   = 0;
    SPU_VOL_MAIN_RIGHT  = 0;
    SPU_REVERB_LEFT     = 0;
    SPU_REVERB_RIGHT    = 0;
    SPU_CTRL            = 0;         // disable SPU before reconfiguring voices

    SPU_KEY_OFF_LOW     = 0xffff;    // key-off voices 0-15
    SPU_KEY_OFF_HIGH    = 0x00ff;    // key-off voices 16-23
    SPU_KEY_ON_LOW      = 0;
    SPU_KEY_ON_HIGH     = 0;
    SPU_RAM_DTC         = 4;         // DMA transfer control: standard value

    SPU_PITCH_MOD_LOW   = 0;  SPU_PITCH_MOD_HIGH  = 0;
    SPU_NOISE_EN_LOW    = 0;  SPU_NOISE_EN_HIGH   = 0;
    SPU_REVERB_EN_LOW   = 0;  SPU_REVERB_EN_HIGH  = 0;
    SPU_VOL_CD_LEFT     = 0;  SPU_VOL_CD_RIGHT    = 0;

    SPU_CTRL            = 0x8000u;   // SPU enabled, still muted (bit14=0) until unmuted below

    // Master mix volume -- left/right were zeroed above to avoid a startup
    // click while voices/DMA are being configured.
    SPU_VOL_MAIN_LEFT   = 0x3fff;
    SPU_VOL_MAIN_RIGHT  = 0x3fff;

    // THE ACTUAL BUG: SPU_CTRL's bit 14 is the real master mute (0=Mute,
    // 1=Unmute per the SPU hardware docs), separate from SPU_VOL_MAIN_*
    // (which is a mix gain, not a mute switch). 0x8000 alone (bit15 SPU
    // enable, bit14 clear) leaves the whole SPU muted at the SPU_CTRL
    // level regardless of what SPU_VOL_MAIN_*/per-voice volumes are set
    // to -- confirmed against Nugget's real modplayer.c, whose SPUUnMute()
    // does exactly this: SPU_CTRL = 0xc000 (bits 15+14 both set).
    SPU_CTRL            = 0xc000u;   // SPU enabled AND unmuted
}

// Waits for the SPU to be idle (SPUSTAT busy/transfer bits clear), matching
// Nugget's real modplayer.c SPUWaitIdle(). Call before key-on if a DMA
// upload or mode change just happened, so the SPU isn't still mid-transfer.
static inline void spuWaitIdle(void) {
    do {
        for (unsigned c = 0; c < 2045; c++) __asm__ volatile("");
    } while ((SPU_STATUS & 0x07ffu) != 0);
}

// Uploads 'size' bytes from 'data' to SPU RAM at byte address 'spuAddr'
// via DMA channel 4. spuAddr must be 8-byte aligned.
//
// SPU RAM addressing: every address register (SPU_RAM_DTA, sampleStartAddr,
// sampleRepeatAddr) takes byte_address >> 3. Forgetting the shift is the
// single most common bare-metal SPU bug — a wrong >> 3 plays noise or silence.
static inline void spuUpload(uint32_t spuAddr, const void *data, uint32_t size) {
    uint32_t blocks = (size + 63u) >> 6;         // ceil(size / 64): one block = 64 bytes
    uint32_t bcr    = (blocks << 16) | 0x10u;    // [31:16]=block count, [15:0]=16 words/block

    SPU_RAM_DTA = (uint16_t)(spuAddr >> 3);
    // Set DMA write mode in CTRL bits 5:4 (10 = DMA write). SPUCNT changes
    // apply with a delay -- the SPU docs are explicit that the correct way
    // to wait for the mode to actually latch is to poll SPUSTAT's low bits
    // (the read-only status register), not read back SPUCNT itself (which
    // is a write register and reflects the last value written immediately,
    // regardless of whether the hardware has actually applied it yet).
    // Polling SPU_CTRL here could pass instantly without DMA-write mode
    // having really taken effect, silently corrupting or dropping the
    // upload that follows.
    SPU_CTRL    = (uint16_t)((SPU_CTRL & ~0x0030u) | 0x0020u);
    while ((SPU_STATUS & 0x0030u) != 0x0020u);

    SBUS_SPU &= ~0x0f000000u;   // SPU bus timing adjustment (empirical)

    DMA_CTRL[DMA_SPU].MADR = (uint32_t)data;
    DMA_CTRL[DMA_SPU].BCR  = bcr;
    DMA_CTRL[DMA_SPU].CHCR = 0x01000201u;        // SPU write, 32-bit, auto-inc, start
    while (DMA_CTRL[DMA_SPU].CHCR & 0x01000000u); // spin until DMA completion bit clears
}

// ---------------------------------------------------------------------------
// IRQ and timer
// ---------------------------------------------------------------------------

// Timer2-driven tick checking, modeled directly on Nugget's own official
// pattern (see demo.c's checkMusic()/waitVSync(), which does the same thing
// for timer1+modplayer). This project does NOT install a hardware IRQ
// handler for Timer2 -- see the history below for why -- and instead polls
// COUNTERS[2].value directly, called from inside waitVBlank()'s spin loop.
//
// HISTORY / why this ended up here instead of a real IRQ handler:
//   1. A raw jalr to B0:0x17 assumed it was "SetInterruptCallback". It's
//      actually syscall_returnFromException() (noreturn) -- the call never
//      returned, hanging the program right there.
//   2. openEvent(EVENT_RTC1, ...) via the kernel's event mechanism compiled
//      and returned, but the ISR never fired (confirmed via the 1-second
//      diagnostic counter) -- the spec value needed to select "Timer2,
//      counter-reached-target" wasn't available to verify anywhere.
//   3. sysEnqIntRP (C0:0x02) with a HandlerInfo node was attempted, but
//      the kernel's second-level dispatch chain likely needs additional
//      setup calls (installExceptionHandler / enqueueIrqHandler) whose
//      exact order isn't documented in anything available here -- guessing
//      that sequence risks a third silent failure.
//   4. Nugget's own demo.c settles this: its author explicitly polls
//      timer1's raw counter value from inside the VBlank wait loop instead
//      of using a real IRQ, noting "this might make a few emulators sad...
//      this is a perfectly valid and common solution." That's the pattern
//      below, adapted to Timer2 and TIMER2_RELOAD.
//
// IMPORTANT: this does NOT block on the framerate. checkTimer2Tick() is
// called from *inside* waitVBlank()'s spin loop, which polls IREG many
// times per VBlank period while waiting -- so Timer2 gets checked at a
// rate far higher than 60Hz, not once per frame. No sequencer ticks are
// lost by this approach as long as the spin loop itself never stalls.
static uint16_t s_nextTimer2Target = 0;
static uint16_t s_timer2Reload     = 0;
static uint16_t s_lastCounter2Value = 0;
static uint32_t s_rawTimer2TickAccum = 0;

// Checks whether Timer2's free-running counter has passed the next target
// and, if so, calls the ISR and advances the target. Signed 16-bit
// subtraction handles counter wraparound correctly (same trick as
// demo.c's checkMusic()).
static inline void checkTimer2Tick(void) {
    extern void timer_isr(uint32_t delta_subtick_q16);

    uint16_t now = COUNTERS[2].value;
    s_rawTimer2TickAccum += (uint16_t)(now - s_lastCounter2Value);
    s_lastCounter2Value = now;

    // Count how many timer periods elapsed since the last check
    uint32_t missed = 0;
    while ((int16_t)(s_nextTimer2Target - COUNTERS[2].value) <= 0) {
        missed++;
        s_nextTimer2Target += s_timer2Reload;
    }

    // Single call carrying ALL the accumulated elapsed time
    if (missed > 0) {
        timer_isr(missed * 0x10000);
    }
}

// Returns raw Timer2 hardware ticks accumulated since the last call, then
// resets the accumulator. Diagnostic only.
static inline uint32_t getAndResetRawTimer2TickAccum(void) {
    uint32_t v = s_rawTimer2TickAccum;
    s_rawTimer2TickAccum = 0;
    return v;
}

// Kept for call-site compatibility with main.c; no longer registers a
// kernel-level callback (see history above). The actual ISR is invoked
// from checkTimer2Tick(), called inside waitVBlank(). 'handler' is unused
// and accepted as void* so callers don't need to match timer_isr's exact
// signature here.
static inline void setInterruptCallback(int irqIdx, void *handler) {
    (void)irqIdx;
    (void)handler;
}

// Configures Timer 2 as a free-running counter at the full system clock
// (33,868,800 Hz, no TM_CLK_DIV8) and initializes the polling state used by
// checkTimer2Tick(). Mode 0 = free-running, no target/reset/IRQ bits set --
// unlike the earlier IRQ-target approach, ticks are detected by comparing
// COUNTERS[2].value against a running target in software (see
// checkTimer2Tick() above), the same way demo.c drives timer1.
static inline void timer2Start(uint16_t reload) {
    COUNTERS[2].mode    = 0x0000u;
    s_timer2Reload      = reload;
    s_nextTimer2Target  = (uint16_t)(COUNTERS[2].value + reload);
    s_lastCounter2Value = COUNTERS[2].value;
}

// Blocks until the next VBLANK pulse by polling IREG. While waiting, also
// polls Timer2 on every spin iteration (checkTimer2Tick()) so sequencer
// ticks are never missed between VBlanks -- same pattern as demo.c's
// waitVSync() calling checkMusic() on every spin iteration.
static inline void waitVBlank(void) {
    int was = enterCriticalSection();
    uint32_t prev = IMASK;
    IMASK = prev | IRQ_BIT_VBLANK;          // ensure VBLANK is unmasked while we wait
    while (!(IREG & IRQ_BIT_VBLANK)) {
        checkTimer2Tick();
    }
    IREG &= ~IRQ_BIT_VBLANK;               // acknowledge: write 0 to the bit
    IMASK = prev;
    if (!was) leaveCriticalSection();
}

// Thin wrapper so call sites can name the intent ("update music") instead
// of the underlying implementation detail (polling Timer2).
static inline void updateMusic(void) {
    checkTimer2Tick();
}