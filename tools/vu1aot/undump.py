#!/usr/bin/env python3
"""Rebuilds a dump folder for gen_vu1_aot.py from a vu1_aot_generated.cpp, whose check tables hold the instructions
of every translated program. For machines that have the generated file but not the vu1_dump folder it came from.

Usage: undump.py <vu1_aot_generated.cpp> <new dump dir>
Like the dump itself the result comes from the disc: never commit or publish it."""
import os
import re
import struct
import sys

SRC, OUT = sys.argv[1:3]
ACCURATE = "ae063ec5122699e0"  # the image gen_vu1_aot.py knows by hash (Da Bridge sky)

text = open(SRC).read()
os.makedirs(OUT, exist_ok=True)
index = []
for m in re.finditer(r"static const uint32_t (vu1prog_(\d+)_(\w+))_check\[\] = \{(.*?)\};", text, re.S):
    name, number, entry = m[1], int(m[2]), int(m[3], 16)
    words = [int(x, 16) for x in re.findall(r"0x[0-9a-f]+", m[4])]
    pairs = [words[i:i + 3] for i in range(0, len(words), 3)]
    accurate = re.search(rf"{name}_check, {name}, (\w+)", text)[1] == "true"
    h = ACCURATE if accurate else f"{number:016x}"
    img = bytearray(16384)
    for pc, lo, up in pairs:
        struct.pack_into("<II", img, pc, lo, up)
    with open(os.path.join(OUT, f"img_{h}.bin"), "wb") as f:
        f.write(img)
    index.append((h, entry, 1000 - number))  # keeps the order of the programs
    # targets of JR: the addresses put into its register by IADDIU
    ops = [(pc, lo) for pc, lo, up in pairs if not up >> 31]
    regs = {(lo >> 11) & 15 for pc, lo in ops if lo >> 25 == 0x24}
    for pc, lo in ops:
        if lo >> 25 == 0x08 and (lo >> 16) & 15 in regs:
            index.append((h, ((((lo & 0x7FF) | ((lo >> 10) & 0x7800)) * 8) & 0x3FFF) | 0x20000, 1))
with open(os.path.join(OUT, "index.txt"), "w") as f:
    for h, pc, count in index:
        f.write(f"{h} {pc:x} {count}\n")
print(f"{sum(1 for _, pc, _ in index if pc < 0x4000)} programs -> {OUT}")
