import struct

def read_instruments(data, ordnum, insnum):
    instruments = []
    for j in range(insnum):
        ptr_offset = 0xc0 + ordnum + (j * 4)
        inst_offset= struct.unpack_from("<I", data, ptr_offset)[0]

        #ToDo, valide offset, read magic impi, nna/dct/DCA, keymap

    return instruments
