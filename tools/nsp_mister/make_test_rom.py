"""Writes the test module's ROM image: a DS header with empty file tables, which is all NitroSDK-PC's host reads
before the module runs (as in its reset test). Nothing from any game.
    python3 tools/nsp_mister/make_test_rom.py out.nds
"""
import struct
import sys

rom = bytearray(0x400)
rom[0x00:0x0C] = b"NSP MISTER  "
rom[0x0C:0x10] = b"NSPT"
struct.pack_into("<II", rom, 0x40, 0x200, 8)  # file name table: offset, size
struct.pack_into("<II", rom, 0x48, 0x300, 8)  # file allocation table: offset, size
struct.pack_into("<I", rom, 0x80, len(rom))   # used ROM size
# An empty file name table: the root directory, its entries right after, no subdirectories
struct.pack_into("<IHH", rom, 0x200, 8, 0, 1)
with open(sys.argv[1], "wb") as f:
    f.write(rom)
