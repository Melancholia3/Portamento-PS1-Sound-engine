from pathlib import Path
import struct
import wave

from .psxavenc_runner import resolve_psxavenc, encode_sample, BankAssemblyError
from constants import SPU_BANK_BASE, SAMPLE_RATE_CAP
from utils.pcm_treatment import build_looped_probe_pcm


def get_spu_addr(byte_addr):
    """Espejo en Python del macro getSPUAddr del lado C: bytes -> unidad de 8 bytes."""
    return (byte_addr + 7) // 8


def get_encoded_path(sample):
    # The .spu lives on output/{it_name}/adpcm/, with the same base name as the .wav, 
    # which in turn is located on output/{it_name}/wav/
    # they are separated to maintain a clear pipeline for intermediate artifacts
    wav_path = Path(sample["wav_path"])
    adpcm_dir = wav_path.parent.parent / "adpcm"
    adpcm_dir.mkdir(parents=True, exist_ok=True)
    return adpcm_dir / wav_path.with_suffix(".spu").name


def build_psxavenc_command(psxavenc_exe, sample, output_path, target_rate):
    if sample["is_looped"]:
        # smp_begin comes in samples, in the ORIGINAL sample frequency 
        # (c5speed, before any downsample) -- that is why c5speed is used here
        # and not target_rate, the loop point is a value in real time (ms),
        # doesn't depends on what sample rate gets encoded here
        loop_start_ms = round(sample["smp_begin"] / sample["c5speed"] * 1000)
        loop_args = ["-l", str(loop_start_ms)]
    else:
        loop_args = ["-n"]

    return [
        psxavenc_exe, "-t", "spu", "-f", str(target_rate), "-a", "16",
        *loop_args,
        str(sample["wav_path"]), str(output_path),
    ]


# --- Content-based block detection (robust approach) --------------------------
#
# Motivation: psxavenc performs internal resampling before ADPCM encoding 
# (blocks of 28 samples). When the target frequency doesn't align with this 
# internal conversion, it introduces padding/artifacts. Empirical tests show 
# inconsistent patterns: sometimes a single silent block is prepended to the 
# actual signal (loop flag set); other times, a 3-block sequence [silent] 
# [signal] [junk] is generated. Consequently, assuming a fixed position 
# (e.g., "the last block is always the correct one") is unreliable.
#
# Robust detection logic: We encode a looped probe PCM (build_looped_probe_pcm). 
# Since the ADPCM predictor converges quickly, the middle repetitions become 
# bit-identical; this represents the exact state of the predictor when hardware 
# looping occurs. We extract one of these stable repetitions—specifically, the 
# last one identified as identical to the next—instead of guessing by position.


_FILTER_K1 = [0, 60, 115, 98, 122]
_FILTER_K2 = [0, 0, -52, -55, -60]


def _decode_spu_adpcm_blocks(data):

    """
    Decodes SPU-ADPCM blocks of 16 bytes with continious prediction status  
    (same as the real SPU reading an stream). Returns an list of lits: 28 PCM 
    samples per block. doesn't cut the flag in loop- end -- decodes ALL the present
    blocks, the caller decides what to do with the flag
    """
    
    hist1 = hist2 = 0
    blocks_pcm = []

    for off in range(0, len(data) - 15, 16):
        block = data[off:off + 16]
        shift = block[0] & 0x0F
        filt = (block[0] >> 4) & 0x0F
        if filt > 4:
            filt = 0
        k1, k2 = _FILTER_K1[filt], _FILTER_K2[filt]

        nibbles = []
        for b in block[2:16]:
            nibbles.append(b & 0x0F)
            nibbles.append((b >> 4) & 0x0F)

        block_samples = []
        for nib in nibbles:
            val = nib << 12
            if val & 0x8000:
                val -= 0x10000
            val >>= shift
            predicted = (hist1 * k1 + hist2 * k2) >> 6
            sample = val + predicted
            sample = max(-32768, min(32767, sample))
            block_samples.append(sample)
            hist2, hist1 = hist1, sample

        blocks_pcm.append(block_samples)

    return blocks_pcm


def _extract_settled_cycle(spu_data, blocks_per_cycle):

    """
    Finds the first repetition within an .spu file containing multiple looped 
    probes (see build_looped_probe_pcm) that decodes identically to its successor. 
    This indicates that the ADPCM predictor has stabilized, shedding the silence/junk 
    artifacts introduced by psxavenc's internal resampling. Returns the raw bytes 
    of two consecutive stable cycles—never just one (see note below)—ready to be 
    used as the final looped .spu. Returns None if no suitable pair is found 
    (the file remains untouched as a safety measure).

    NOTE: A single 16-byte block is NEVER returned. A single-block loop puts 
    loop-start and loop-end on the same block (flags 0x07). Hardware testing 
    and PCSX-Redux verification confirm this case fails to loop; it plays the 
    block once and cuts out (producing a short, noisy beep rather than the 
    actual waveform). A two-block cycle places loop-start and loop-end in 
    separate blocks, a pattern that loops correctly (confirmed via Triangle 
    Wave, which, due to a truncation warning, resulted in this pattern).
    """

    total_blocks = len(spu_data) // 16
    num_cycles = total_blocks // blocks_per_cycle
    if num_cycles < 2:
        return None

    decoded = _decode_spu_adpcm_blocks(spu_data[:num_cycles * blocks_per_cycle * 16])

    def cycle_pcm(cycle_idx):
        start = cycle_idx * blocks_per_cycle
        out = []
        for b in decoded[start:start + blocks_per_cycle]:
            out.extend(b)
        return out

    def cycle_diff(a_idx, b_idx):
        pcm_a, pcm_b = cycle_pcm(a_idx), cycle_pcm(b_idx)
        return sum(abs(x - y) for x, y in zip(pcm_a, pcm_b))

    min_cycles_out = 2 if blocks_per_cycle == 1 else 1

    # Scrolls from back to front: we prefer the pair closests to the end 
    # as there is a greater chance that the predictor has already settled 
    # (avoiding the very end, which can introduce closing garbage)

    best = None
    for cycle_idx in range(num_cycles - 1 - min_cycles_out, 0, -1):
        a, b = cycle_idx, cycle_idx + 1

        if cycle_pcm(a) == cycle_pcm(b):
            # If there is an exact coincidence, we cut directly as is the best case.
            start_byte = a * blocks_per_cycle * 16
            end_byte = start_byte + min_cycles_out * blocks_per_cycle * 16
            return spu_data[start_byte:end_byte]
        
        if min_cycles_out > 1:
            # There isn't any identical-bit (expected for 1 block cycles, the predictor
            # ADPCM almost never converges there) -- we save the par with minor diference
            # as a backup candidate.
            diff = cycle_diff(a, b)
            if best is None or diff < best[0]:
                best = (diff, a)

    if best is not None:
        _, a = best
        start_byte = a * blocks_per_cycle * 16
        end_byte = start_byte + min_cycles_out * blocks_per_cycle * 16
        return spu_data[start_byte:end_byte]

    return None


def _fix_psxavenc_loop_padding(sample, output_path):
    """
    Trims the decoded .spu (That in reality, had come from a .wav with the loop 
    repeated N times, see assemble_bank) to already stable cycles and puts the  
    loop flags correctly (loop-start in the first block, loop-end + repeat in the last)
    so that the sample is ready to loop on it's own. Never cuts to one block of 16 bytes
    See _extract_settled_cycle.
    """

    if not sample.get("is_looped"):
        return

    loop_len = sample["smp_end"] - sample["smp_begin"]
    if loop_len <= 0 or loop_len % 28 != 0:
        print(f"  [WARN] {output_path.name}: Loop length {loop_len} is not a multiple of 28 "
              f"Data should have been resampled before this stage; skipping file. ")
        return
    blocks_per_cycle = loop_len // 28

    with open(output_path, "rb") as f:
        data = f.read()

    settled = _extract_settled_cycle(data, blocks_per_cycle)
    if settled is None:
        print(f"  [WARN] {output_path.name}: No usable loop repetitions found. Skipping trim; "
              f"please verify with manual inspection (is the loop probe generated correctly?) " )
        return

    settled = bytearray(settled)

    # Clear any pre-existing loop flags (bits 0-2 of byte 1 in each block)
    # before re-marking: the trimmed content may come from loops that already had 
    # their own loop-complete flag in the intermediate .spu file (e.g., 0x07 in each block, 
    # if the probe was encoded as a 1-block repeating loop). A simple |= operation on 
    # that leaves loop-start AND loop-end mixed in both blocks -- the very single block 
    # pattern we're trying to avoid. Block 0: ONLY loop-start.  Last block: ONLY loop-end + repeat.
    # Intermediate block (if any) = no flags.
   

    for i in range(0, len(settled), 16):
        settled[i + 1] &= ~0x07 & 0xFF
    # First Block: bit2 = loop start.
    settled[1] |= 0x04
    # Last Block: bit0 = loop end, bit1 = loop repeat (don't cut on silence).
    last = len(settled) - 16
    settled[last + 1] |= 0x03

    print(f"  [FIX] {output_path.name}: trimmed to {len(settled)} bytes "
          f"({blocks_per_cycle} block(s)), stable loop detected "
          f"by content, not by position.")
    with open(output_path, "wb") as f:
        f.write(bytes(settled))


def assemble_bank(samples, spu_bank_base=SPU_BANK_BASE,
                   psxavenc_path=None, sample_rate_cap=SAMPLE_RATE_CAP,
                   loop_probe_repeats=6):
    if psxavenc_path is None:
        psxavenc_path = resolve_psxavenc()

    # In manual mode (psxavenc_path is None after resolve_psxavenc) we still need 
    # a name for the executable to ensamble the command that is going to show to the 
    # user -- we use a generic placeholder
    exe_for_command = psxavenc_path or "psxavenc"

    pending_commands = []
    for sample in samples:

        # Calculated every time, BEFORE cache checking. write_sample_table needs to 
        # know the actual sample rate recorded in the .spu (post-capture), even when 
        # the .spu exists from a previous run and is not re-encoded. Without this, 
        # an incremental re-run leaves encoded_rate unset, causing tnt_writer to 
        # fallback to the original c5speed (resulting in a pitch/speed bug).
        target_rate = min(sample["c5speed"], sample_rate_cap)

        sample["encoded_rate"] = target_rate

        output_path = get_encoded_path(sample)
        wav_path = Path(sample["wav_path"])

        # Invalidate cache by mtime, not just by existence: if the .wav was 
        # regenerated after the last encode (e.g., after a fix in 
        # resample_loop_to_multiple_of_28), the old .spu becomes stale 
        # even if the filename remains unchanged. Without this check, 
        # an .spu corresponding to a previous version of the .wav (with a different 
        # loop length or sample rate) is never regenerated, causing the bug 
        # to persist in future runs even after the source .wav is correct.

        if output_path.is_file() and output_path.stat().st_mtime >= wav_path.stat().st_mtime:
            continue  # Already encoded and newer than the source .wav; skipping.

        # For looped samples: do not encode the raw .wav. Instead, encode a version
        # with the loop repeated several times (probe), allowing the ADPCM predictor 
        # enough headroom to stabilize before the final trimming in 
        # _fix_psxavenc_loop_padding. Not applicable to non-looped samples.

        encode_input_path = wav_path
        if sample.get("is_looped"):
            loop_len = sample["smp_end"] - sample["smp_begin"]
            if loop_len > 0 and loop_len % 28 == 0:
                with wave.open(str(wav_path), "rb") as wf:
                    pcm = wf.readframes(wf.getnframes())
                    is_16bit = wf.getsampwidth() == 2
                probe_pcm = build_looped_probe_pcm(
                    pcm, sample["smp_begin"], sample["smp_end"], is_16bit,
                    repeats=loop_probe_repeats)
                probe_path = wav_path.with_name(wav_path.stem + "_probe.wav")

                # Direct write using the wave module, NOT via save_pcm_as_wav: that function 
                # expects signed PCM (the output of pcm_extract) and adds 128 to convert it 
                # to unsigned before saving. Here, probe_pcm is already in WAV format 
                # (having been read directly from disk; see build_looped_probe_pcm)—passing 
                # it through save_pcm_as_wav would apply the +128 offset a second time.
                
                with wave.open(str(probe_path), "wb") as wf_out:
                    wf_out.setnchannels(1)
                    wf_out.setsampwidth(2 if is_16bit else 1)
                    wf_out.setframerate(target_rate)
                    wf_out.writeframes(probe_pcm)
                encode_input_path = probe_path

        cmd = build_psxavenc_command(exe_for_command, sample, output_path, target_rate)
        cmd[-2] = str(encode_input_path)  # The input is the .wav, second-to-last argument
        print(f"CMD: {' '.join(cmd)}")

        if psxavenc_path is None:
            pending_commands.append(cmd)
        else:
            encode_sample(cmd, label=str(sample["wav_path"]))
            _fix_psxavenc_loop_padding(sample, output_path)

    if pending_commands:
        print(f"\nMissing {len(pending_commands)} samples to encode. "
              f"Run this commands and retry executing this script :\n")
        for cmd in pending_commands:
            print(" ".join(cmd))
        raise BankAssemblyError(f"{len(pending_commands)} samples pending manual encoding.")

    # At this stage, all .spu files exist on disk as individual files in 
    # output/adpcm/—they are NOT concatenated. While offsets remain cumulative 
    # (each sample occupies SPU RAM space immediately after the previous one), 
    # the C runtime will upload each .spu separately using individual SpuWrite 
    # calls, rather than a single DMA transfer for the entire bank.

    offsets = []
    accumulated_offset = 0

    for sample in samples:
        spu_path = get_encoded_path(sample)
        offsets.append(spu_bank_base + accumulated_offset)  # raw bytes, without get_spu_addr()
        accumulated_offset += spu_path.stat().st_size

    return offsets