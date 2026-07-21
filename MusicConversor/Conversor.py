from pathlib import Path
from it_parser import parser_it, InvalidITFile, read_instruments, read_patterns, read_samples, count_channels_used
from tnt_writter.writer import convert_to_tnt
from bank_assembler import assemble_bank, BankAssemblyError
from bank_assembler.assembler import get_encoded_path
from bank_assembler.cmake_helper import write_incbin_txt, write_samples_header
from constants import SPU_BANK_BASE, SAMPLE_RATE_CAP


def process_all(folder="songs", output_dir="output"):
    out_path = Path(output_dir)
    out_path.mkdir(exist_ok=True)

    processed_count = 0
    search_path = Path(folder)

    if not search_path.exists():
        print(f"[ERROR] Folder '{folder}' not found. Place your .it files there.")
        return

    for route in search_path.glob("*.it"):
        try:
            info = parser_it(route)
        except InvalidITFile as e:
            print(f"[SKIPPED] {route.name}: {e}")
            continue
        except (OSError, PermissionError) as e:
            print(f"[READ ERROR] {route.name}: {e}")
            continue

        song_output_dir = out_path / route.stem
        song_output_dir.mkdir(parents=True, exist_ok=True)

        print(f"[OK] {route.name}: {info['smpnum']} samples, {info['patnum']} patterns, {info['insnum']} instruments")

        patterns = read_patterns(info["data"], info["ordnum"], info["insnum"], info["smpnum"], info["patnum"])
        samples = read_samples(info["data"], info["ordnum"], info["insnum"], info["smpnum"], info["is215"], song_output_dir)

        if info["hasInstruments"]:
            instruments = read_instruments(info["data"], info["ordnum"], info["insnum"])
        else:
            print(f"    [INFO] Parsed file uses samples directly, no need for instrument")
            instruments = None

        print(f"    Orders: {info['orders']}")

        try:
            offsets = assemble_bank(samples, spu_bank_base=SPU_BANK_BASE, sample_rate_cap=SAMPLE_RATE_CAP)
        except BankAssemblyError as e:
            print(f"    [BANK ERROR] {route.name}: {e}")
            continue
        
        channels_used = count_channels_used(patterns)
        print(f"   Song uses at least {channels_used} voices")

        if channels_used > 24:
            print(f"    [ERROR] The provided IT has more voices than the SPU can handle, skipping...")
            continue
        
        output_file = song_output_dir / (route.stem + ".tnt")
        convert_to_tnt(info, samples, patterns, output_file, offsets, channels_used, info["sngnam"])
        write_incbin_txt(song_output_dir, output_file, samples, get_encoded_path)
        write_incbin_txt(song_output_dir, output_file, samples, get_encoded_path)
        write_samples_header(song_output_dir, samples)

        print(f"Written: {output_file}\n")
        processed_count += 1

    print(f"{processed_count} valid file(s) processed")


if __name__ == "__main__":
    # Ahora busca en 'songs/' por defecto, no en '.'
    process_all("songs", output_dir="output")