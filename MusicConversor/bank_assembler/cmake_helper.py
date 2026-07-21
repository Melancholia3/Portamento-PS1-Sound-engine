# TODO, add a makefile compatible with bare-metal/nugget

from pathlib import Path

def write_incbin_txt(song_output_dir, tnt_path, samples, get_spu_path_fn):
    song_output_dir = Path(song_output_dir)
    txt_path = song_output_dir / "include_in_cmake.txt"

    lines = [
        f'psn00bsdk_target_incbin(soundengine PRIVATE song_data ${{CMAKE_SOURCE_DIR}}/{tnt_path.as_posix()})'
    ]
    for i, sample in enumerate(samples):
        spu_path = get_spu_path_fn(sample)
        var_name = f"sample_{i:02d}"
        lines.append(
            f'psn00bsdk_target_incbin(soundengine PRIVATE {var_name} ${{CMAKE_SOURCE_DIR}}/{spu_path.as_posix()})'
        )

    with open(txt_path, "w") as f:
        f.write("\n".join(lines) + "\n")

    return txt_path

def write_samples_header(song_output_dir, samples):
    song_output_dir = Path(song_output_dir)
    header_path = song_output_dir / "samples_manifest.h"

    with open(header_path, "w") as f:
        f.write("#ifndef SAMPLES_MANIFEST_H\n#define SAMPLES_MANIFEST_H\n\n")
        f.write("#include <stdint.h>\n\n")

        for i, sample in enumerate(samples):
            var_name = f"sample_{i:02d}"
            f.write(f"extern const uint8_t {var_name}[];\n")
            f.write(f"extern const uint32_t {var_name}_size;\n")

        f.write("\ntypedef struct {\n")
        f.write("    const uint8_t *data;\n")
        f.write("    uint32_t size;\n")
        f.write("} SampleBlob;\n\n")

        f.write(f"#define NUM_SAMPLES {len(samples)}\n\n")
        f.write("static SampleBlob g_sample_blobs[NUM_SAMPLES];\n\n")

        # No se puede inicializar el array con los _size directo (no son
        # constantes de compilación -- son símbolos que el linker resuelve
        # recién en el link final). Por eso se llena en runtime, acá.
        f.write("static inline void init_sample_blobs(void) {\n")
        for i, sample in enumerate(samples):
            var_name = f"sample_{i:02d}"
            f.write(f"    g_sample_blobs[{i}].data = {var_name};\n")
            f.write(f"    g_sample_blobs[{i}].size = {var_name}_size;\n")
        f.write("}\n")

        f.write("\n#endif\n")

    return



