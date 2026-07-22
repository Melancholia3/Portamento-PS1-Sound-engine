# Portamento, a ps1 soundengine

A bare-metal PS1 music engine that converts and plays back Impulse Tracker 
(`.it`) modules in real time, dependant on Bare metal implementation of audio, 
timer, and interrupt runtime - SPU access, DMA, and timing are all done through
direct MMIO register writes based on [Nugget](https://github.com/pcsx-redux/nugget) implementation.

---

## 1. What this is

`.it` files (made in a tracker like OpenMPT or Schism Tracker) are
converted offline, on a PC, into a compact custom binary format (`.tnt`)
that a small C playback engine streams to the PS1's SPU in real time.
The goal is a music engine that's small, dependency-free, and easy to
reason about hardware-wise, this project deliberately avoids linking
`libpsxetc`/`libpsxapi` (see  section 6.3 below).

If you just want to compile the project and play a song, skip to
**section 4 (Quick Start)**. If you want to understand or modify the
engine itself, section 6 is written for that.

---

## 2. How it works

Portamento is composed of two folders, `/MusicConversor` and `/src`

`/MusicConversor` is a python exclusive modular program that is made to process
the `.it` files into a binary compatible `.tnt` (aka. trascendental noise tracker)
that is made with the same structure that the `.it` has

```
   your .it file
        |
        v
  MusicConversor/ (Python, runs on your PC)
    it_parser/      -- reads the real IT format: header, samples,
                        instruments, patterns
    TNT_writer/     -- packs everything into the .tnt binary layout
    bank_assembler/  -- writes the incbin line CMake needs
        |
        v
   output/<song>/<song>.tnt   (binary blob)
   output/<song>/samples_manifest.h  (per-song sample list)
        |
        v
  CMake incbin's the .tnt straight into the PS1 executable
        |
        v
  src/ + include/ (C, runs on the PS1 / emulator)
    main.c         -- startup: SPU init, sample upload, hand off to sequencer
    sequencer.c     -- reads patterns/orders, triggers notes, drives effects
    tempo.c         -- converts Timer2 hardware ticks into musical ticks
    effects.c       -- portamento, vibrato, volume slide
        |
        v
     SPU hardware -> audio out
```

Nothing about the `.tnt` file or the C engine is IT-specific at
playback time, the Python side does all the format-specific parsing
once, offline. The C side only ever sees the flat, pre-resolved `.tnt`
layout described in section 5.

---

## 3. Requirements

**To run `MusicConversor` (PC side):**
- Python 3.x — standard library only (`os`, `struct`, `wave`, `subprocess`, etc.), no `requirements.txt` or pip dependencies.
- `psxavenc` — resolved in this order: bundled binary at `MusicConversor/utils/psxavenc(.exe)`, then system `PATH`, then an interactive prompt asking for a manual path. If neither the bundled binary nor `PATH` resolves it, the script **will block on terminal input** — keep this in mind if you ever run the conversor unattended or in CI. You can find psxavenc [here](https://github.com/WonderfulToolchain/psxavenc)

**To build (PS1 side):**
- CMake ≥ 3.21.
- PSn00bSDK + Nugget installed and configured (MIPS GCC toolchain).
- C and ASM language support enabled in your toolchain.

> **Note on PSn00bSDK:** this README assumes PSn00bSDK/Nugget are already installed and discoverable by CMake (`psn00bsdk_add_executable`, `psn00bsdk_target_incbin`) — setting that up (toolchain path, environment variables, SDK version) is outside the scope of this document. See PSn00bSDK's own installation instructions if you haven't set it up yet. For the moment, PSn00bsdk is used to make the elf, next updates should remove this prerequisite

**To run the result:**
- An emulator with bare-metal-level SPU/DMA support (PCSX-Redux, DuckStation) or real hardware via a flashcart/dev cartridge.

## 4. Capabilities

Since PS1 is the objective platform for portamento, some limitations
must be taken into account

- 24-voice polyphony (PS1 SPU hardware limit), configurable per song via
  `num_channels` in the `.tnt` header.
- ADPCM sample playback with looping.
- Per-row pattern data: note, instrument, volume/pan column, one effect
  command per cell -- matching IT's own per-cell layout.
- Effects: tone portamento (`G`), raw pitch slide up/down (`E`/`F`),
  vibrato (`H`), volume slide (`D`).
- Both of IT's pitch-slide modes are supported in principle (Amiga/ST3
  period-based, and linear/semitone-ratio-based) via the `linear_slides`
  header flag, though only the period-based mode has been tuned against
  real songs so far (see section 7).
- Tempo and speed changes, pattern jump/break, order-list skip/end markers.
- Timer2-driven tick detection currently runs from inside waitVBlank()'s spin loop (see section 6.3) as a transitional measure — the end goal is a real hardware IRQ handler for Timer2, not polling.
- No capabilities for low/high pass filters on the ps1

Not yet implemented: panning, tempo slides, per-sample default volume,
effect memory for volume slide. Full list with context in section 7.

---

## 5. Quick start

### 5.1 Convert a song

The first step is to put your .it songs on the folder `/songs`

Then, execute the conversor.py from music conversor

```
cd MusicConversor
python Conversor.py 
```

This writes `output/yoursong/yoursong.tnt`,
`output/yoursong/samples_manifest.h`, and
`output/yoursong/include_in_cmake.txt` (regenerated every run,
don't hand-edit it).

This also creates the samples on a compatible ps1 format (`.spu`)
with the use of the tool `psxavenc` that you can find it [here](https://github.com/WonderfulToolchain/psxavenc)

### 5.2 Point the build at it

Copy the one line from `output/yoursong/include_in_cmake.txt` into
`CMakeLists.txt`, replacing whichever song is currently there:

```
psn00bsdk_target_incbin(soundengine PRIVATE song_data ${CMAKE_SOURCE_DIR}/output/yoursong/yoursong.tnt)
```

You'll also need to update `#include "samples_manifest.h"` wiring in
`main.c` if the new song's sample count/layout differs,  each song
folder gets its own generated `samples_manifest.h`.

### 5.3 Build

Standard PSn00bSDK/CMake build:

```
cmake -B build
cmake --build build
```

Produces `build/soundengine.elf` and `build/soundengine.exe` (PS-EXE).

### 5.4 Run

Load `soundengine.exe` in an emulator (PCSX-Redux, DuckStation) or on
real hardware via a flashcart/dev cartridge.

---

## 6. The `.tnt` format

### 6.1 Header

For simplification reasons, the header must be in sync byte-to-byte between 
the code, being the references to the `.tnt` header in:

- Python side: `MusicConversor/TNT_writer/writer.py`, function `write_header()`
- C side: `include/TNT_format.h`, `struct TNTHeader`

If you add, remove, resize, or reorder a field in one, you must make the
identical change in the other, in the same order. There is no validation
that catches a mismatch other than the C side reading garbage.

| Field | Type | Notes |
| :--- | :--- | :--- |
| `magic` | `char[4]` | `"TNT\0"`. Checked in `main.c` before touching anything else; a mismatch means the `.tnt` on disk predates a header change and needs regenerating. |
| `song_name` | `char[26]` | Name or title of the song. |
| `_pad_name` | `uint8_t[2]` | Padding bytes for memory alignment. |
| `num_samples` | `uint16_t` | How many sample slots follow the header. |
| `num_patterns` | `uint16_t` | How many patterns exist (not how many are used in the order list -- some may be unreferenced). |
| `num_orders` | `uint16_t` | Length of the order list. |
| `initial_speed` | `uint8_t` | IT's Speed (ticks per row) at song start. |
| `initial_tempo` | `uint8_t` | IT's Tempo (BPM-like) at song start. |
| `offset_pitch_table` | `uint32_t` | Byte offset (from start of file) to the note→sample-rate-multiplier table. |
| `offset_tempo_table` | `uint32_t` | Byte offset to the per-tempo sub-tick threshold table (Q16.16), indexed by `tempo - 32`. |
| `offset_orders` | `uint32_t` | Byte offset to the raw order list (`num_orders` bytes). |
| `offset_patterns` | `uint32_t` | Byte offset to the pattern data. |
| `num_channels` | `uint8_t` | How many of the fixed 24 channel slots this song actually uses (e.g. `sirens.it` uses 4). |
| `slide_flags` | `uint8_t` | bit0 = `linear_slides`, bit1 = `old_effects` (from the IT header's own Flags field). |
| `_reserved` | `uint8_t[2]` | Reserved bytes for future use. |
| `offset_vibrato_table` | `uint32_t` | Byte offset to the 64-entry vibrato sine table (`int8_t[64]`). |


`num_samples`/`num_patterns`/`num_orders`/`initial_speed`/`initial_tempo`
are packed directly after the magic; everything else is an offset into the
same file, because the actual sample/pattern/table data has variable size
and can't be embedded inline in a fixed-size header.

### 6.2 What follows the header

Immediately after the header (see `sizeof(TNTHeader)` in `main.c`):

1. **Sample table** , `num_samples` entries of `TNTSampleEntry`
   (`include/TNT_format.h`): each holds `c5speed` (the sample's native
   playback rate), `has_loop`, and `offset_adpcm` (byte offset, from file
   start, to that sample's ADPCM data, separately DMA'd to SPU RAM at
   startup, not read directly from this table at playback time).
2. **Everything else** the header's offsets point to: pitch table, tempo
   table, orders, vibrato table, patterns. These are written in whatever
   order `writer.py` happens to emit them, there's no fixed layout beyond
   "wherever the header says it is," so always follow the offsets, never
   assume adjacency.

### 6.3 Pattern data (`TNTCell`)

Each pattern is `TNT_ROWS_PER_PATTERN` (64) rows × `num_channels` cells.
A cell (`TNTCell` in `TNT_format.h`) holds `note`, `instrument`,
`volpan`, `command`, `commandvalue`, the same five fields IT itself
uses per cell, just repacked into a fixed C struct instead of IT's
variable-length compressed row encoding.

`get_pattern()` in `sequencer.c` computes a pattern's start as
`patterns_base + pattern_index * TNT_ROWS_PER_PATTERN * num_channels`,
i.e. every pattern is assumed to be exactly 64 rows and `num_channels`
wide, with no per-pattern row-count variation (real IT allows patterns
shorter than 64 rows; this conversion normalizes them all to 64).

### 6.4 Regenerating a `.tnt`

Run `MusicConversor/Conversor.py` against a source `.it` file (see
section 4.1). **Always regenerate after any header/format change**, an
old `.tnt` on disk with a stale layout will either fail the magic check
(safe, hangs in `main.c`'s `while(1){}`) or, more dangerously, if you
changed field *sizes* without changing `magic`, silently misread every
offset after the point of change.

---

## 7. C-side playback pipeline

This section exists because the C side is the part most likely to feel
opaque if you mostly worked on the Python/conversion side. Read
`hw_init.h` top-to-bottom once; nearly every non-obvious hardware decision
in this project has its reasoning written as a comment right above the
code, including three dead-end attempts and why each failed (see
`setInterruptCallback`'s history comment).

### 7.1 Startup sequence (`main.c`)

1. GPU reset (`HW_U32(0x1f801814) = 0`), this engine is audio-only, no
   display, this just silences stale BIOS splash GPU state.
2. `spuInit()`, brings the SPU up in a known state: DMA channel enabled,
   all 24 voices keyed off, master volume and mute both explicitly set at
   the end (see 6.4 for why this is two separate things people usually
   conflate).
3. `init_sample_blobs()`, from `samples_manifest.h` (autogenerated per
   song by the Python side), gives `main.c` the raw ADPCM byte blobs to
   DMA into SPU RAM.
4. Magic check, then the header's offsets are used to get typed pointers
   into `song_data` (the `incbin`'d `.tnt`) for the pitch table, tempo
   table, vibrato table, orders, and patterns.
5. Every sample is DMA'd into SPU RAM at its `offset_adpcm` (`spuUpload()`
   in `hw_init.h`). The `printf` here also flags overlapping sample
   regions, a sign the Python side computed offsets wrong.
6. `sequencer_bind()` / `sequencer_configure()` / `tempo_init()` hand the
   loaded pointers and song-specific settings (channel count, slide mode)
   to the sequencer/tempo modules.
7. `timer2Start()` configures Timer 2 as a free-running counter (see 6.3).
8. Main loop calls waitVBlank(); checkTimer2Tick() runs from inside its 
spin loop while it waits for VBlank (see 6.3). This is temporary — 
the plan is to replace this with a proper Timer2 IRQ handler, removing 
the dependency on waitVBlank()'s polling entirely.

### 7.2 Sequencer (`sequencer.c` / `sequencer.h`)

Two entry points get called from `tempo.c`'s `timer_isr()`, at two
different granularities:

- **`sequencer_on_tick()`**, called every musical tick (there are
  `speed` ticks per row). Advances per-tick effects in progress: tone
  portamento, raw porta, vibrato, volume slide. This is the piece that
  has to run independent of row boundaries, or a slide would only ever
  update once per row instead of smoothly.
- **`sequencer_advance_row()`**, called every `speed` ticks (i.e. once
  per row). Resolves the current pattern from the order list (handling
  `IT_ORDER_SKIP`/`IT_ORDER_END` markers), scans the row for
  speed/tempo/position-jump/pattern-break/porta/vibrato commands, then
  triggers notes (`trigger_note()`) for every channel with one.

`VOICE_FOR_CHANNEL[]` is currently the identity mapping (channel N → voice
N) but is a real table specifically so a future song could reserve a
voice for something else (a fixed sound effect, for instance) without
restructuring anything else.

### 7.3 Timer 2 / tick timing (`hw_init.h`, `tempo.c`)

**There is no hardware IRQ handler for Timer 2 in this project. For now** 
Three different approaches were tried and failed before landing on polling,
the full history (raw `jalr` to a misidentified BIOS table entry, the
kernel event mechanism, `sysEnqIntRP`) is preserved as a comment directly
above `checkTimer2Tick()` in `hw_init.h`, including *why* each one failed.
This isn't a gap to fill later: Nugget's own `demo.c` uses the exact same
polling pattern for its own timer1-driven modplayer, with the author's own
comment calling it "a perfectly valid and common solution."

`checkTimer2Tick()` polls Timer 2's free-running counter
(`COUNTERS[2].value`) and detects elapsed periods via signed 16-bit
subtraction against a running target, **`TIMER2_RELOAD` (in `tempo.h`)
must stay under 32768.** At `33869` (the first value used here), the
reload interpreted as `int16_t` is negative, which breaks the "has this
period already elapsed" comparison and causes runaway over-firing,
confirmed both by simulation and by measuring real hardware ticks/sec
against real VBlanks (~10.5x over-firing was observed and traced to
exactly this). `16000` is the current value; if you ever need a different
sub-tick resolution, keep it under 32768 and update
`MusicConversor/TNT_writer/writer.py`'s `HW_SUBTICK_MS` to match (the
per-tempo threshold table baked into the `.tnt` is computed from this
value, so both sides have to agree, regenerate the `.tnt` after
changing it).

`checkTimer2Tick()` counts how many periods elapsed (`missed`) since the
last check and calls `timer_isr(missed * 0x10000)` **once**, carrying all
the elapsed time in one call, rather than calling it `missed` separate
times, this matters when the polling loop itself got delayed (e.g. by a
slow `printf`) and several periods elapsed between checks; batching avoids
firing `sequencer_on_tick()`/`sequencer_advance_row()` in a tight burst
with no real time between them.

`timer_isr()` itself (`tempo.c`) accumulates the passed-in delta into a
Q16.16 sub-tick counter and compares it against `g_subticks_per_tick_q16[tempo-32]`
(the tempo table from the `.tnt`) in a `while` loop, so if enough time
accumulated for multiple musical ticks to have passed, all of them fire,
each one properly calling `sequencer_on_tick()` and, every `speed` ticks,
`sequencer_advance_row()`.

**Current state, and why it's not final**: checkTimer2Tick() is polled from 
inside waitVBlank()'s spin loop rather than from a real IRQ handler, for 
the reasons in the history above. This works, but ties tick detection to 
however waitVBlank() is called, which is not the intended end state — a hardware 
IRQ handler for Timer2 is the planned replacement, removing the polling dependency entirely.

### 7.4 SPU init and the mute-vs-volume distinction (`hw_init.h`)

`spuInit()` intentionally zeroes `SPU_VOL_MAIN_LEFT/RIGHT` at the *start*
of init (avoids a startup click while voices/DMA are still being
configured), then raises them back to `0x3fff` near the end. Separately,
`SPU_CTRL` bit 14 is the SPU's actual master mute (0=Mute, 1=Unmute),
distinct from `SPU_VOL_MAIN_*`, which is a mix gain, not a mute switch.
`SPU_CTRL = 0x8000` (bit 15 SPU-enable set, bit 14 mute-bit clear) leaves
the whole SPU silent regardless of every other volume setting; this was a
real, previously-shipped bug in this codebase, found by comparing against
Nugget's own `modplayer.c`, whose `SPUUnMute()` does exactly
`SPU_CTRL = 0xc000` (both bits set). `spuInit()`'s final line does the same.

### 7.5 SPU upload (`spuUpload()` in `hw_init.h`)

Every SPU RAM address register (`SPU_RAM_DTA`, `sampleStartAddr`,
`sampleRepeatAddr`) takes `byte_address >> 3`, not the raw byte address.
Forgetting this shift is, per the code comment, "the single most common
bare-metal SPU bug", it plays either noise or silence depending on what
garbage ends up in the resulting address.

Before starting the DMA-write mode change, the code polls `SPU_STATUS`
(read-only, reflects the *actually applied* hardware state with a delay)
rather than reading back `SPU_CTRL` (a write register that reflects
whatever was last written to it immediately, regardless of whether the
hardware has caught up), polling the wrong one can pass the wait
instantly without DMA-write mode having really taken effect yet.

### 7.6 Effects (`effects.c` / `effects.h` / `channel_state.h`)

Implements, per channel: tone portamento (`G`), raw porta up/down (`E`/`F`),
vibrato (`H`), and volume slide (`D`). All of these are **linear
approximations** of IT's real logarithmic period-based formulas, there's
no FPU on the PS1, and the real formulas need fractional exponents. The
approximation constants (`PORTA_STEP_SCALE`, `VIBRATO_STEP_SCALE`, etc.)
are tuned by ear against the three test songs (`sirens`, `willy`,
`cantstopcoming`), not derived from IT's spec, if a new song's slides
sound off-speed, these are the first things to re-tune, not a sign of a
structural bug.

Vibrato in "old effects" mode (`old_effects` flag, from the IT header)
applies an ST3-compatibility quirk (`v = ~(v << 1)`) to match a real
tracker-history behavior, see the long comment in
`effects_advance_pitch_tick()` for the exact flowchart this follows.

`g_linear_slides` (the other slide-mode flag) selects between IT's two
pitch-slide formulas: period-based (Amiga/ST3, what all three current test
songs use) and semitone-ratio-based (`linear_slides=1`). **The
semitone-ratio path is unexercised**, no test song uses it yet, and its
constant (`VIBRATO_STEP_SCALE`, when `linear_slides=1`) is a placeholder,
not a calibrated value. If you convert a song with `linear_slides=1` in
its IT header, expect to actually tune this path for the first time.

---

## 8. What's missing / known bugs

These are called out in code comments as known gaps, not silent omissions:

- **Tempo slide** (`Txx` with `xx` 0-31, as opposed to an absolute tempo
  ≥32) is not supported; `sequencer.c` only acts on `Txx` when
  `commandvalue >= 32`.
- **Volume slide effect memory** (`Dxx` with `commandvalue == 0`, meaning
  "reuse the last slide parameter") is not handled, `apply_volume_slide()`
  silently does nothing in that case. No test song has exercised this yet.
- **Panning** is not implemented, `trigger_note()` treats any `volpan`
  value in IT's panning range (128-192) the same as "no volpan on this
  row," falling back to max volume rather than reading a real per-sample/
  instrument default volume (which also isn't parsed from the source `.it`
  yet).
- **Sample/instrument default volume** is not parsed from the `.it` file at
  all, the fallback above is a placeholder, not the real IT-spec fallback.
- **Per-pattern row counts** are normalized to a fixed 64 rows at
  conversion time; real IT allows shorter patterns.
- **Song name/title** is not read from the source `.it` (bytes 0x04-0x1D in
  real IT format) or stored anywhere in the `.tnt` header.
- **Header format has no version field.** A `.tnt` built against an older
  header layout will either fail the magic check (if you also changed
  `magic`) or, if you changed field sizes without changing `magic`, will
  silently misread everything after the changed field. Always regenerate
  every `.tnt` after any header change, for every song, not just the one
  you're actively testing.
- **Linear-slide mode (`linear_slides=1`) is untuned**, see section 6.6.
  Porta up/down/tone portamento don't check g_linear_slides — they use 
  PORTA_STEP_SCALE (linear approximation) unconditionally, even when the song's 
  IT header declares linear_slides=1, where the real log-based formula 
  (2^(SlideValue/768)) should apply. Same root issue as the vibrato bug above, different code path.

- `g_old_effects` is used without ever being confirmed against real data — 
the ST3-compat vibrato quirk (~(v<<1)) is applied based on this flag, but its 
-actual value in the test songs (sirens.it, willy.it, cantstopcoming.it) was never verified.

## 9. TODO

### Timing / architecture
- [ ] Replace `checkTimer2Tick()`-inside-`waitVBlank()` with a real IRQ handler for Timer2

### Bugs with confirmed root cause, unfixed
- [ ] Out-of-tune vibrato under `linear_slides=1` — `2^(unit/192)` Q16.16 table instead of `VIBRATO_STEP_SCALE`
- [ ] Porta up/down/tone portamento: same treatment, currently ignore `g_linear_slides`
- [ ] Confirm real `g_old_effects` value in `sirenita.it`/`willy.it`/`cantstopcoming.it`

### Conversion pipeline
- [ ] Document `psxavenc` in the README (where it fits in the pipeline)
- [ ] IT214/IT215 decompression (`samples.py`)
- [ ] Real IT instrument support (multisample, keymap, envelopes)
- [ ] NNA (New Note Action) — dynamic voice pool

### Runtime / hardware
- [ ] Generic per-sample ADSR (`sequencer.c` line 118)

### Build / infra
- [ ] Decouple the project from PSn00bSDK as the build system

### Remaining effects / format items (README section 7)
- [ ] Tempo slide (`Txx` with `xx<32`)
- [ ] Volume slide effect memory (`Dxx` with `commandvalue==0`)
- [ ] Panning
- [ ] Default sample/instrument volume
- [ ] Per-pattern variable row count
- [ ] Version field in the `.tnt` header

---

May everyone who uses this tool find in it a means to create more art. 

Melancholia3_ 2026
