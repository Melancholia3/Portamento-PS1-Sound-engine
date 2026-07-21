import struct


def read_patterns(data, ordnum, insnum, smpnum, patnum):
    patterns = []
    for k in range(patnum):
        ptr_offset = 0xc0 + ordnum + (insnum * 4) + (smpnum * 4) + (k * 4)
        pat_offset = struct.unpack_from("<I", data, ptr_offset)[0]

        if pat_offset == 0:
            print(f" [INFO] Empty pattern")
            patterns.append({"rows":64, "data": None })
            continue

        
        length  = struct.unpack_from("<H", data, pat_offset + 0x00)[0]
        rows    = struct.unpack_from("<H", data, pat_offset + 0x02)[0]

        packed_start = pat_offset + 8
        packed_end  = packed_start + length

        pattern_data = decode_pattern_block(data, packed_start, packed_end, rows)

        patterns.append({
           "length": length,
           "rows": rows,
           "data": pattern_data,
        })

    return patterns

def count_channels_used(patterns):

    """
    Counts the highest channel actually referenced in any song pattern
    and returns max_channel + 1. This is used to inform the runtime how many 
    of the slots contain actual data, and to detect if the song exceeds the 
    24-channel limit (data is otherwise silently dropped in pattern_writer.write_patterns).
    """

    max_channel = -1
    for pattern in patterns:
        if pattern["data"] is None:
            continue
        for row in pattern["data"]:
            if row:
                max_channel = max(max_channel, max(row.keys()))
    return max_channel + 1

def decode_pattern_block(data, packed_start, packed_end, rows):
    cursor = packed_start
    pattern_rows = []

    last_mask = {} # Channel Memory
    last_note = {}
    last_instrument = {}
    last_volpan = {}
    last_command = {}
    last_commandvalue = {}

    for row_number in range(rows): # Repeat rows (not present in the pseudocode)
        row_events = {}

        while True: # GetNextChannelMarker

            if cursor >= packed_end:
                print(f"    [WARN] Pattern block ended unexpectedly at row {row_number}, cursor {cursor}")
                break

            channelvariable = data[cursor]
            cursor += 1

            if channelvariable == 0:
                break #End of row

            channel = (channelvariable - 1) & 63 
            event = {}

            if channelvariable & 128:
                # Read a new mask byte
                mask = data[cursor]
                cursor += 1
                last_mask[channel] = mask

            else:
                # Use previous mask
                mask = last_mask.get(channel, 0)

            if mask & 1:
                note = data[cursor]
                cursor += 1
                last_note[channel] = note
                event["note"] = note
                # si hay nota pero no instrumento explícito, heredar el último
                if not (mask & 2) and not (mask & 32):
                    if channel in last_instrument:
                        event["instrument"] = last_instrument[channel]

            if mask & 2:
                # Read Byte value for Instrument, ranges from 1 -> 99
                instrument = data[cursor]
                cursor += 1
                last_instrument[channel] = instrument
                event["instrument"] = instrument

            if mask & 4:
                # Read Byte value for Volume/Panning 
                # Ranges from 0 -> 64 for volume, 128 -> 192 for panning (0 -> 64)
                volpan = data[cursor]
                cursor += 1
                last_volpan[channel] = volpan
                event["volpan"] = volpan

            if mask & 8:
                # Read byte value for Command and command Value
                # Ranges from 0 -> 31, with 0 being no effect
                command = data[cursor]
                commandvalue = data[cursor + 1]
                cursor += 2
                last_command[channel] = command
                last_commandvalue[channel] = commandvalue
                event["command"] = command
                event["commandvalue"] = commandvalue

            if mask & 16:
                event["note"] = last_note.get(channel)

            if mask & 32:
                event["instrument"] = last_instrument.get(channel)
            
            if mask & 64:
                event["volpan"] = last_volpan.get(channel)
            
            if mask & 128:
                event["command"] = last_command.get(channel)
                event["commandvalue"] = last_commandvalue.get(channel)
            
            row_events[channel] = event
    
        pattern_rows.append(row_events)
    
    return pattern_rows