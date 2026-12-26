"""Disassembles a few words of a DOL; for whole functions use Ghidra (research/ghidra).

Run: ppc.py words <dol> <names> <start> <end>   the instructions there, with the names of what they call: every line of
                                                the names file is an address in hex and its name
     ppc.py callers <dol> <address>             the address of every bl to it
"""
import struct
import sys

from capstone import CS_ARCH_PPC, CS_MODE_32, CS_MODE_BIG_ENDIAN, Cs


def sections(data):
    offsets, addresses, sizes = (struct.unpack_from(">18I", data, at) for at in (0, 72, 144))
    return [section for section in zip(offsets, addresses, sizes) if section[2]]


def words(dol, names_file, start, end):
    start, end = int(start, 16), int(end, 16)
    names = {}
    with open(names_file) as file:
        for line in file:
            parts = line.split()
            if len(parts) >= 2:
                names[int(parts[0], 16)] = parts[1]
    data = open(dol, "rb").read()
    offset, address, _ = next(section for section in sections(data) if section[1] <= start < section[1] + section[2])
    code = data[offset + start - address:offset + end - address]
    disassembler = Cs(CS_ARCH_PPC, CS_MODE_32 | CS_MODE_BIG_ENDIAN)
    disassembler.skipdata = True
    for instruction in disassembler.disasm(code, start):
        called = ""
        if instruction.mnemonic in ("bl", "b") and instruction.op_str.startswith("0x"):
            called = "  ; " + names.get(int(instruction.op_str, 16), "")
        print(f"{instruction.address:08X}  {instruction.mnemonic:8} {instruction.op_str}{called}")


def callers(dol, target):
    target = int(target, 16)
    data = open(dol, "rb").read()
    for offset, address, size in sections(data)[:7]:     # the seven text sections
        # Our code section can end mid-word
        for at in range(0, min(size, len(data) - offset) - 3, 4):
            word = struct.unpack_from(">I", data, offset + at)[0]
            if word >> 26 == 18 and word & 3 == 1:
                distance = word & 0x03FFFFFC
                if distance & 0x02000000:
                    distance -= 0x04000000
                if (address + at + distance) & 0xFFFFFFFF == target:
                    print(hex(address + at))


if __name__ == "__main__":
    {"words": words, "callers": callers}[sys.argv[1]](*sys.argv[2:])
