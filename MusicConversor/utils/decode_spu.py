"""
Standalone SPU-ADPCM to 16-bit PCM decoder, used for comparison against the 
source .wav without relying on external tools. Implements the logic documented 
in psx-spx: 16-byte blocks, header (shift/filter + flags), and 14 bytes (28 
4-bit nibbles) using the standard SPU filter table.

Usage:
    python3 decode_spu.py input.spu output.wav

The resulting output.wav can be auditioned or compared directly against the 
original .wav in any media player, or processed with the existing 
byte-by-byte comparison script used previously for .wav files.
"""

import sys
import struct
import wave

# SPU-ADPCM filter table (psx-spx), scaled by 256 to avoid floating-point math.
FILTER_K1 = [0, 60, 115, 98, 122]
FILTER_K2 = [0, 0, -52, -55, -60]


def decode_spu_adpcm(data: bytes) -> list[int]:
    samples = []
    hist1 = 0
    hist2 = 0

    for block_off in range(0, len(data) - 15, 16):
        block = data[block_off:block_off + 16]
        shift_filter = block[0]
        flags = block[1]
        shift = shift_filter & 0x0F
        filt = (shift_filter >> 4) & 0x0F
        if filt > 4:
            filt = 0  # invalid filter, treat as 0 (Fail-safe) 

        k1 = FILTER_K1[filt]
        k2 = FILTER_K2[filt]

        nibbles = []
        for b in block[2:16]:
            nibbles.append(b & 0x0F)
            nibbles.append((b >> 4) & 0x0F)

        for nib in nibbles:
            # sign-extend the nibble of 4 bits to 16 bits, an then, shift
            val = nib << 12
            if val & 0x8000:
                val -= 0x10000
            val = val >> shift

            # prediction with historial data (arithmetic similar to that of the actual SPU)
            predicted = (hist1 * k1 + hist2 * k2) >> 6
            sample = val + predicted

            # clamp to a 16-bit signed
            if sample > 32767:
                sample = 32767
            elif sample < -32768:
                sample = -32768

            samples.append(sample)
            hist2 = hist1
            hist1 = sample

        # flags byte: bit0=loop end, bit1=loop repeat, bit2=loop start
        # (We don't use them for the signal, we only need to know where to cut/loop
        # when playing; We'll set that aside for now)
        if flags & 0x01:
            break  # loop end / last real block of audio

    return samples


def main():
    if len(sys.argv) != 3:
        print("Use: python decode_spu.py file.spu output.wav")
        sys.exit(1)

    spu_path, wav_path = sys.argv[1], sys.argv[2]
    with open(spu_path, "rb") as f:
        data = f.read()

    samples = decode_spu_adpcm(data)
    print(f"{spu_path}: {len(data)} bytes -> {len(samples)} samples decoded")

    with wave.open(wav_path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)  # 16-bit
        w.setframerate(44100)  # placeholder -- the spu doesn't have its own samplerate,

        # See note below about why 44khz is the correct value for this puntual comparation
        
        w.writeframes(struct.pack(f"<{len(samples)}h", *samples))

    print(f"Written {wav_path}")
    print()
    print("Note on sample rate: the .spu format does not contain an intrinsic sample rate.")
    print("-- The SPU hardware ALWAYS plays back blocks at a native 44100Hz; the 'pitch'")
    print("controlled via SpuSetVoicePitch determines playback speed. Therefore, this")
    print("wav is written at 44100Hz so you can hear EXACTLY what is stored in the chip")
    print("without any pitch modification—this is the most direct way to compare it against")
    print("the source .wav (which declares its own framerate). If the waveform period does")
    print("not match the expected result after accounting for any intentional psxavenc")
    print("resampling, you have concrete proof that the .spu does not contain the intended data.")


if __name__ == "__main__":
    main()