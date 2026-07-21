import struct

# Command IDs match IT's own 1-indexed effect letters (A=1, B=2, ... G=7...).
# Only the ones actually used by this song matter for the runtime, but we
# serialize all of them raw so the C side can decide what to honor.

CMD_NONE       = 0
CMD_TONE_PORTA = 7   # letter G

VOLPAN_NONE = 255  # sentinel: this cell carries no volume/panning value

def write_patterns(f, patterns, samples, channel_num):
    # it_parser.read_samples() SKIPS empty IT sample slots entirely instead
    # of leaving a gap, so the Python `samples` list is COMPACTED -- its
    # list position no longer matches the original 1-based IT instrument
    # number whenever a song has any empty slot before a real one (e.g.
    # willy.it: slots 3 and 6 are empty, so samples[3] in the list is really
    # original IT sample #4, not #3). Build the real mapping once here
    # instead of assuming "instrument - 1 == list position", which silently
    # pointed every note past the first gap at the wrong sample.

    original_index_to_position = {s["index"]: pos for pos, s in enumerate(samples)}

    for pattern in patterns:
        pattern_data = pattern["data"]

        if pattern_data == None:
            empty_pattern_handler(f, channel_num)
            continue

        for row in range(64):
            row_events = pattern_data[row]
    
            for channel in range(channel_num):
                event = row_events.get(channel, {})
                
                note = event.get("note", 255)
                raw_instrument = event.get("instrument", 0)
                # raw_instrument is the ORIGINAL 1-based IT sample number.
                # 0 means "no instrument resolved" (see note below on why
                # this should always pair with note==255 in practice).

                if raw_instrument > 0:
                    original_index = raw_instrument - 1
                    # A pattern should never legitimately reference an empty
                    # slot in a valid file; the 0 fallback here is defensive,
                    # not an expected case.

                    instrument = original_index_to_position.get(original_index, 0)
                else:
                    instrument = 0

                command = event.get("command", CMD_NONE) or CMD_NONE
                commandvalue = event.get("commandvalue", 0) or 0

                # 0-64 = volume, 128-192 = panning (panning not consumed by
                # the C runtime yet). None means the row didn't carry one.
                volpan = event.get("volpan")
                if volpan is None:
                    volpan = VOLPAN_NONE

                entry = struct.pack("<BBBBB", note, instrument, command, commandvalue, volpan)
                f.write(entry)


def empty_pattern_handler(f, channel_num):
    for row in range(64):
        for channel in range(channel_num):
            note = 255
            instrument = 0
            command = CMD_NONE
            commandvalue = 0
            volpan = VOLPAN_NONE
            entry = struct.pack("<BBBBB", note, instrument, command, commandvalue, volpan)
            f.write(entry)