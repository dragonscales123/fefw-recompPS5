#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Writes the function symbols of an ELF file as the linker map src/diag/symbols.cpp reads, so that crash reports and thread dumps of a
Linux or PlayStation 5 build name host functions as on Windows. Usage: elf_map.py <elf> <out.map> [llvm-nm]"""
import struct
import subprocess
import sys


def image_base(path):
    """The lowest address a PT_LOAD segment of a 64-bit little-endian ELF asks for."""
    with open(path, "rb") as f:
        head = f.read(64)
        if head[:6] != b"\x7fELF\x02\x01":
            sys.exit(f"{path}: not a 64-bit little-endian ELF file")
        phoff, = struct.unpack_from("<Q", head, 32)
        size, count = struct.unpack_from("<HH", head, 54)
        f.seek(phoff)
        table = f.read(size * count)
    loads = [struct.unpack_from("<Q", table, i * size + 16)[0] for i in range(count) if struct.unpack_from("<I", table, i * size)[0] == 1]
    return min(loads) & ~0xFFF


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    elf, out = sys.argv[1:3]
    nm = sys.argv[3] if len(sys.argv) > 3 else "llvm-nm"
    base = image_base(elf)
    text = subprocess.run([nm, "--defined-only", "--numeric-sort", elf], check=True, capture_output=True, text=True).stdout
    with open(out, "w", newline="\n") as f:
        f.write(f" Preferred load address is {base:016x}\n\n  Address         Publics by Value              Rva+Base\n\n")
        for line in text.splitlines():
            address, kind, name = line.split(" ", 2)
            if kind in "TtWw":
                f.write(f" 0001:{(int(address, 16) - base) & 0xFFFFFFFF:08x}       {name}       {int(address, 16):016x}     elf\n")


if __name__ == "__main__":
    main()
