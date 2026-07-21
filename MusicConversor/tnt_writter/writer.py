import struct
from .pattern_writer import write_patterns



def write_header(f, num_samples, num_patterns, num_orders,
                  offset_pitch_table, offset_tempo_table,
                  offset_orders, offset_patterns,
                  initial_speed, initial_tempo, num_channels,
                  offset_vibrato_table, linear_slides, old_effects,
                  song_name=None):
    magic = b"TNT\0"
    
    if song_name is None:
       name_bytes = b"\x00" * 26
    else:
        name_bytes = song_name.split(b"\x00")[0][:26].ljust(26, b"\x00") 
    # initial_speed/initial_tempo ocupy what there was before in the padding "2x": 
    # Speed=0 is invalid in the IT so 0 works as a sentinel to check if someday 
    # there is need to detect an old .tnt without this field. 
    # num_channels + 3x reserved: how much of the slots reserverd per row really  
    # have data in their songs. The runtime is used to avoid iterations/reserve 
    # channles for songs with less than the max reserved channels (for example, sirens.it uses only 4)
    
# offset_vibrato_table: Sine wave table (64 int8 entries) for the 
    # Vibrato (H) effect. Header size increases from 32 to 36 bytes.
    # slide_flags (1 of the 3 reserved bytes, 2 bytes remaining): bit0 = 
    # linear_slides, bit1 = old_effects (IT header Flags 0x2C, bits 3-4).
    # Determines whether portamento/vibrato use the period formula (Amiga/
    # ST3 -- used by sirens/willy/cantstopcoming, all with 
    # linear_slides=0) or the semitone ratio formula (linear_slides=1, 
    # currently no actual tracks exercising this).

    slide_flags = (1 if linear_slides else 0) | (2 if old_effects else 0)
    header = struct.pack(
        "<4s26s2xHHHBBIIIIBB2xI",
        magic, name_bytes, num_samples, num_patterns, num_orders,
        initial_speed, initial_tempo,
        offset_pitch_table, offset_tempo_table,
        offset_orders, offset_patterns,
        num_channels, slide_flags,
        offset_vibrato_table,
    )
    f.write(header)


def write_sample_table(f, samples, offsets):
    for sample, offset_adpcm in zip(samples, offsets):
        # encoded_rate = real rate recorded on the .spu (post sample_rate_cap).
        # If for any motive this isn't configured (shouldn't happend if assemble_bank has 
        # already run before) we fallback to c5speed original as a last resort.

        c5speed  = sample.get("encoded_rate", sample["c5speed"])
        has_loop = 1 if sample.get("is_looped") else 0
        # IIBxxx = 4+4+1+3 = 12 bytes per entry, alligned
        entry = struct.pack("<IIBxxx", offset_adpcm, c5speed, has_loop)
        f.write(entry)

def write_pitch_table(f):
    i = 0
    for note in range(120):
        mult = 2**((note - 60) / 12)
        Q16Value = round(mult*65536)
        table = struct.pack("<I", Q16Value)
        f.write(table)

def write_tempo_table(f):
    # Measured empirically on emulator (PCSX-Redux + OpenBIOS):
    # RCntCNT2 via the BIOS SetRCnt() API runs at the FULL system clock
    # (33,868,800 Hz), not sysclock/8 as psx-spx's raw hardware doc implies --
    # confirmed by counting real ISR firings against a VSync-based 1-second
    # reference.
    #
    # TIMER2_RELOAD is 16000 (not the ~1ms/33869 originally used): the C
    # side's tick-detection (checkTimer2Tick() in hw_init.h) uses a signed-
    # 16-bit-subtraction wraparound trick (the same one Nugget's own demo.c
    # uses for timer1) that is only valid when the reload period is UNDER
    # HALF of the 16-bit range (32768). 33869 exceeds that -- as an int16_t
    # it's negative (-31667), which broke the "has this tick already
    # passed" check and caused the real build to fire ticks at ~10.5x the
    # intended rate (confirmed both by simulation and by measuring real
    # hardware ticks/sec against real VBlanks). 16000 stays safely under
    # the limit while keeping sub-millisecond resolution.
    #
    # The runtime accumulates this Q16.16 value every HW_SUBTICK_MS sub-tick
    # and fires a musical tick whenever the accumulator crosses the
    # threshold, carrying the remainder forward so error never compounds.
    HW_SUBTICK_MS = 16000 / 33868800 * 1000  # ~0.4724 ms, matches TIMER2_RELOAD=16000 in tempo.h

    # Tempo values below 32 mean "tempo slide" in IT, not absolute tempo,
    # and this song doesn't use them (confirmed via it_parser scan), so the
    # table only covers the absolute range 32-255 (224 entries).
    # Runtime index = tempo_value - 32.
    for tempo in range(32, 256):
        tick_ms = 2500 / tempo
        subticks_per_tick = tick_ms / HW_SUBTICK_MS
        q16 = round(subticks_per_tick * 65536)
        f.write(struct.pack("<I", q16))


import math

def write_vibrato_table(f):

    # 64-entry sine wave, one full cycle, values roughly -127..127. Used by
    # the C runtime as a lookup (g_vibrato_sine_table[phase]) instead of
    # computing sin() at runtime -- same "precompute in Python, lookup in C"
    # approach already used for the pitch and tempo tables, since the PS1
    # has no FPU and this table's contents never change per-song.
    for i in range(64):
        value = round(127 * math.sin(2 * math.pi * i / 64))
        f.write(struct.pack("<b", value))


def write_orders(f, orders):
    for order in orders:
        ordbytes = struct.pack("<B", order)
        f.write(ordbytes)

    
import tempfile
import os
from it_parser.patterns import count_channels_used

def convert_to_tnt(info, samples, patterns, output_path, offsets, channels_used, song_name=None):
    num_samples = len(samples)
    num_patterns = info["patnum"]
    orders = info["orders"]
    num_orders = len(orders)


    # Fixed-size section layout, in write order. Every size here is known
    # up front, so offsets are computed once in Python instead of being
    # recomputed (and possibly getting out of sync) on the C side.
    HEADER_SIZE = 64          # matches struct.pack format in write_header
    SONG_NAME_SIZE = 26
    SAMPLE_ENTRY_SIZE = 12    # matches write_sample_table entry layout
    PITCH_TABLE_ENTRIES = 120
    PITCH_ENTRY_SIZE = 4
    TEMPO_TABLE_ENTRIES = 224  # tempo 32..255
    TEMPO_ENTRY_SIZE = 4       # Q16.16 fixed point (uint32), not a raw reload
    VIBRATO_TABLE_ENTRIES = 64
    VIBRATO_ENTRY_SIZE = 1     # signed 8-bit sine sample

    
    sample_table_size = num_samples * SAMPLE_ENTRY_SIZE
    pitch_table_size = PITCH_TABLE_ENTRIES * PITCH_ENTRY_SIZE
    tempo_table_size = TEMPO_TABLE_ENTRIES * TEMPO_ENTRY_SIZE
    vibrato_table_size = VIBRATO_TABLE_ENTRIES * VIBRATO_ENTRY_SIZE
    orders_size = num_orders  # 1 byte per order

    offset_pitch_table = HEADER_SIZE + sample_table_size
    offset_tempo_table = offset_pitch_table + pitch_table_size
    offset_vibrato_table = offset_tempo_table + tempo_table_size
    offset_orders = offset_vibrato_table + vibrato_table_size
    offset_patterns = offset_orders + orders_size

    tmp_fd, tmp_path = tempfile.mkstemp(dir=os.path.dirname(output_path) or ".", suffix=".tnt.tmp")
    try:
        with os.fdopen(tmp_fd, "wb") as f:
            write_header(f, num_samples, num_patterns, num_orders,
                         offset_pitch_table, offset_tempo_table,
                         offset_orders, offset_patterns,
                         info["initial_speed"], info["initial_tempo"],
                         channels_used, offset_vibrato_table,
                         info["linear_slides"], info["old_effects"], song_name)
            write_sample_table(f, samples, offsets)
            write_pitch_table(f)
            write_tempo_table(f)
            write_vibrato_table(f)
            write_orders(f, orders)
            write_patterns(f, patterns, samples, channels_used)
        os.replace(tmp_path, output_path)  # 
    except Exception:
        os.remove(tmp_path)  # clean if there is any temporal/broken file 
        raise  # let the error scale 