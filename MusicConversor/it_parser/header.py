import struct

class InvalidITFile(Exception):
    """ Throws up when there is an unvalid .it file (mising magic byte 49 4D 50 4D) or its corrupt """
    pass

def parser_it(route):
    with open(route, "rb") as f:
        data = f.read()

    if len(data) <= 0xC0:
        raise InvalidITFile(f"The file is to small to be a valid Impulse Tracker file ({len(data)} bytes)")

    magic = struct.unpack_from("<4s", data, 0x00)[0]
    if magic != b"IMPM":
        raise InvalidITFile(f"Incorrect Magic number, expected IMPM, found {magic}")

    sngnam = struct.unpack_from("<26s", data, 0x04)[0]

    ordnum  = struct.unpack_from("<H", data, 0x20)[0]
    insnum  = struct.unpack_from("<H", data, 0x22)[0]
    smpnum  = struct.unpack_from("<H", data, 0x24)[0]
    patnum  = struct.unpack_from("<H", data, 0x26)[0]
    cmpFlag = struct.unpack_from("<H", data, 0x2A)[0]
    istFlag = struct.unpack_from("<H", data, 0x2C)[0]
    initial_speed = struct.unpack_from("<B", data, 0x32)[0]
    initial_tempo = struct.unpack_from("<B", data, 0x33)[0]

    is215 = cmpFlag >= 0x215
    ist_exists = bool(istFlag & (1 << 0))
    hasInstruments = bool(istFlag & (1 << 2))
    linear_slides = bool(istFlag & (1 << 3))
    old_effects = bool(istFlag & (1 << 4))
    orders = list(data[0xc0 : 0xc0 + ordnum])

    return {
        "data": data,
        "sngnam": sngnam,
        "ordnum": ordnum,
        "insnum": insnum,
        "smpnum": smpnum,
        "patnum": patnum,
        "cmpFlag": cmpFlag,
        "is215": is215,
        "ist_exists": ist_exists,
        "hasInstruments": hasInstruments,
        "orders" : orders,
        "initial_speed": initial_speed,
        "initial_tempo": initial_tempo,
        "linear_slides": linear_slides,
        "old_effects": old_effects,
    }