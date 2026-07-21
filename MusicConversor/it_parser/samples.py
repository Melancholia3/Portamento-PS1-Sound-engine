from utils.pcm_treatment import save_pcm_as_wav, pcm_extract, conv_16bits_unsigned_2_signed, resample_loop_to_multiple_of_28
import struct

def read_samples(data, ordnum, insnum, smpnum, is215, song_output_dir):
    samples = []
    for i in range(smpnum):
        #offset is get from where smpptr[i] is in file
        ptr_offset = 0xC0 + ordnum + (insnum * 4) + (i * 4)
        sample_offset = struct.unpack_from("<I", data, ptr_offset)[0]


        if sample_offset ==0 or sample_offset + 80 > len(data):
            print(f"[WARN] Sample {i} has invalid offset {sample_offset:#x}, skipping")
            continue

        
        magic_smp = struct.unpack_from("<4s", data, sample_offset)[0]
        flags    = struct.unpack_from( "<B", data, sample_offset + 0x12)[0] #1 byte
        smp_name = struct.unpack_from("<26s", data, sample_offset + 0x14)[0]
        cvt     = struct.unpack_from("<B", data, sample_offset + 0x2E)[0]
        length   = struct.unpack_from("<I", data, sample_offset + 0x30)[0] #4 bytes 
        smp_begin = struct.unpack_from("<I", data, sample_offset + 0x34)[0]
        smp_end = struct.unpack_from("<I", data, sample_offset + 0x38)[0]
        c5speed = struct.unpack_from("<I", data, sample_offset + 0x3C)[0]
        smp_pointer = struct.unpack_from("<I", data, sample_offset + 0x48)[0]
        
        is_signed = cvt & (1 << 0)
        
        if magic_smp != b"IMPS":
            print(f"[WARN] Sample {i} has invalid IMPS magic, skipping")
            continue

        sample_exists = flags & (1 << 0)
        if not sample_exists:
            print(f" sample {i}: empty slot, skipping")
            continue
        
        
        is_looped = flags & (1 << 4)

        is_compressed = flags & (1 << 3)
        is_16bit = flags & (1 <<1)

        if not is_compressed and is_16bit:
            print(f"  sample {i}: uncompressed 16-bit, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pcm = pcm_extract(data, smp_pointer, length, is_16bit, is_signed)
            if is_looped:
                old_loop_len = smp_end - smp_begin
                pcm, c5speed, smp_end = resample_loop_to_multiple_of_28(pcm, smp_begin, smp_end, c5speed, is_16bit)
                length += (smp_end - smp_begin) - old_loop_len
            wav_path = save_pcm_as_wav(pcm, smp_name, c5speed, is_16bit, i, song_output_dir / "pcm" )
            pass

        if not is_compressed and not is_16bit:
            print(f"  sample {i}: uncompressed 8-bit, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pcm = pcm_extract(data, smp_pointer, length, is_16bit, is_signed)
            if is_looped:
                old_loop_len = smp_end - smp_begin
                pcm, c5speed, smp_end = resample_loop_to_multiple_of_28(pcm, smp_begin, smp_end, c5speed, is_16bit)
                length += (smp_end - smp_begin) - old_loop_len
            wav_path = save_pcm_as_wav(pcm, smp_name, c5speed, is_16bit, i, song_output_dir / "pcm" )
            pass

        #TODO, is215 and is214 decompression is still missing

        if is_compressed and is215 and is_16bit:
            print(f"  sample {i}: IT215 16-bit compressed, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pass

        if is_compressed and is215 and not is_16bit:
            print(f"  sample {i}: IT215 8-bit compressed, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pass

        if is_compressed and not is215 and is_16bit:
            print(f"  sample {i}: IT214 16-bit compressed, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pass

        if is_compressed and not is215 and not is_16bit:
            print(f"  sample {i}: IT214 8-bit compressed, {length} samples, {'signed' if is_signed else 'unsigned'}")
            pass
    
        samples.append({
            "index": i,
            "length": length,
            "c5speed": c5speed,
            "is_16bit": bool(is_16bit),
            "is_compressed": bool(is_compressed),
            "is_signed": bool(is_signed),
            "is_looped": bool(is_looped),
            "smp_begin": smp_begin,
            "smp_end": smp_end,
            "wav_path": wav_path
        })
    return samples