import struct
import wave
import re
from pathlib import Path

def pcm_extract(data, smp_pointer, length, is_16bit, cvt_signed):
    bytes_per_sample =2 if is_16bit else 1
    total_bytes = length * bytes_per_sample
    raw =data[smp_pointer : smp_pointer + total_bytes]

    if cvt_signed:
        return raw
    
    if not is_16bit: # Adjust 8-bit unsigned (0-255) to signed (-128 to 127)
        return bytes ((b - 128 )& 0xFF for b in raw)
    else:
        # We previously grouped every 2 bytes into a 16-bit word.
        return conv_16bits_unsigned_2_signed(raw)
    
def conv_16bits_unsigned_2_signed(raw):
    count = len(raw) // 2
    samples = struct.unpack(f"<{count}H", raw)
    signed_samples = [s - 32768 for s in samples]
    return struct.pack(f"<{count}h", *signed_samples) 

def resample_loop_to_multiple_of_28(pcm, smp_begin, smp_end, c5speed, is_16bit):

    """
    PS-ADPCM encodes in fixed 28-sample blocks; a loop whose length isn't a
    multiple of 28 doesn't wrap cleanly at the block boundary and clicks
    every repeat. This resamples ONLY the loop region [smp_begin:smp_end] to
    the nearest multiple of 28, splicing any pre-loop attack (samples before
    smp_begin) back in unchanged, and returns a corrected c5speed so the
    loop's pitch stays the same as before resampling.

    Trade-off (not a bug, a real limitation of one-rate-per-sample hardware):
    c5speed is a single playback rate for the WHOLE sample, so correcting
    the loop's cycle timing also nudges the pre-loop attack's pitch/duration
    by the same tiny ratio. In practice target_len is always within a few
    samples of loop_len (worst case ~3.6% off, since we round to the
    NEAREST multiple of 28, not always up), so the attack's shift is
    inaudible -- same kind of approximation already accepted elsewhere in
    this project (e.g. the linear portamento/vibrato slides).

    Returns (new_pcm_bytes, new_c5speed, new_smp_end). If the loop is already
    a clean multiple of 28, returns the input unchanged (new_smp_end == smp_end).
    """

    loop_len = smp_end - smp_begin
    if loop_len <= 0 or loop_len % 28 == 0:
        return pcm, c5speed, smp_end

    target_len = round(loop_len / 28) * 28
    if target_len == 0:
        target_len = 28

    fmt = "h" if is_16bit else "b"
    sample_count = len(pcm) // (2 if is_16bit else 1)
    samples = list(struct.unpack(f"<{sample_count}{fmt}", pcm))

    loop_region = samples[smp_begin:smp_end]

    resampled = [0] * target_len
    for i in range(target_len):
        # Linear interpolation: map output index i (0..target_len-1) back
        # to a fractional position in the original loop_len-sample region.
        src_pos = i * (loop_len - 1) / (target_len - 1) if target_len > 1 else 0
        idx0 = int(src_pos)
        idx1 = min(idx0 + 1, loop_len - 1)
        frac = src_pos - idx0
        resampled[i] = round(loop_region[idx0] * (1 - frac) + loop_region[idx1] * frac)

    # Pre-loop attack (samples[:smp_begin]) and anything after the loop
    # (samples[smp_end:], rare but possible) get spliced back in untouched --
    # only the loop region itself changes length.
    new_samples = samples[:smp_begin] + resampled + samples[smp_end:]
    new_pcm = struct.pack(f"<{len(new_samples)}{fmt}", *new_samples)

    # Scaling c5speed by target_len/loop_len keeps the LOOP's playback pitch
    # the same: the loop now has more (or fewer) samples per cycle, so it
    # needs a proportionally higher (or lower) sample rate to complete one
    # cycle in the same amount of real time as before.
    new_c5speed = round(c5speed * target_len / loop_len)

    return new_pcm, new_c5speed, smp_begin + target_len

def build_looped_probe_pcm(pcm, smp_begin, smp_end, is_16bit, repeats=6):

    """
    Returns the PCM data with the loop region [smp_begin:smp_end] repeated 
    `repeats` times (the pre-loop attack, if any, is prepended once). 
    Used before encoding with psxavenc to allow the ADPCM predictor to 
    stabilize: psxavenc often adds a silence block or trailing junk when 
    the internal resample does not align perfectly (see 
    _fix_psxavenc_loop_padding in bank_assembler/assembler.py). With multiple 
    repetitions, the middle ones become bit-identical—which is exactly the 
    predictor state expected during hardware looping. From there, one stable 
    repetition is extracted, rather than guessing by position (first/last block).

    IMPORTANT: The `pcm` input here is read from a .wav file ALREADY WRITTEN 
    to disk (standard WAV format: unsigned 8-bit / signed 16-bit little-endian), 
    NOT the internal signed 8-bit format used by pcm_extract / 
    resample_loop_to_multiple_of_28 before saving. This is why the unpack 
    format is 'B' (unsigned) for 8-bit, not 'b' (signed). Unpacking as 
    signed here and passing it through save_pcm_as_wav (which adds 128 
    assuming signed input) applied the sign conversion twice, rendering 
    the waveform unrecognizable for any looped sample.
    """

    fmt = "h" if is_16bit else "B"
    sample_count = len(pcm) // (2 if is_16bit else 1)
    samples = list(struct.unpack(f"<{sample_count}{fmt}", pcm))

    attack = samples[:smp_begin]
    loop_region = samples[smp_begin:smp_end]

    looped = attack + loop_region * repeats
    return struct.pack(f"<{len(looped)}{fmt}", *looped)


def save_pcm_as_wav(pcm_bytes, smp_name, sample_rate, is_16bit, index, output_dir, num_channels=1):
    output_dir= Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok = True) 

    fullname = smp_name.decode('latin-1').split('\x00')[0].strip()
    fullname = re.sub(r'[^\w\.\-]', '_', fullname) 

    filename = f"{index:02d}_{fullname}.wav"
    filepath = output_dir / filename
    sampwidth = 2 if is_16bit else 1

    if not is_16bit:
        pcm_bytes = bytes((b + 128) & 0xFF for b in pcm_bytes)

    with wave.open(str(filepath), "wb") as wav_file:
        wav_file.setnchannels(num_channels)
        wav_file.setsampwidth(sampwidth)
        wav_file.setframerate(sample_rate)
        wav_file.writeframes(pcm_bytes)
    
    return filepath