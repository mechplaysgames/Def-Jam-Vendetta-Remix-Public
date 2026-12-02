#!/usr/bin/env python3
"""Find code addresses referenced from data (vtables, ctor lists, callback tables)
that look like function starts. usage: find_pointer_entries.py ELF [config.toml]"""
import struct, sys, re
elf = open(sys.argv[1], 'rb').read()
shoff, = struct.unpack_from('<I', elf, 0x20); shnum, shstrndx = struct.unpack_from('<HH', elf, 0x30)
secs = []
for i in range(shnum):
    secs.append(struct.unpack_from('<IIIIIIIIII', elf, shoff + i*40))
strtab = secs[shstrndx][4]
def name(s): o = strtab + s[0]; return elf[o:elf.index(b'\0', o)].decode()
S = {name(s): s for s in secs}
text = S['.text']; tlo, thi, toff = text[3], text[3] + text[5], text[4]
def word(addr): return struct.unpack_from('<I', elf, toff + addr - tlo)[0]
def looks_like_start(a):
    if not (tlo <= a < thi) or a & 3: return False
    w = word(a)
    if (w >> 16) == 0x27bd and (w & 0x8000): return True          # addiu sp,sp,-N
    # previous function ended with jr ra + delay slot, possibly followed by nop padding
    b = a - 4
    for _ in range(4):
        if b - 4 < tlo: return False
        if word(b - 4) == 0x03e00008: return True                  # b is the delay slot
        if word(b) != 0: return False
        b -= 4
    return False
found = set()
for sn in ('.data', '.rodata', '.sdata', '.lit4', '.gcc_except_table'):
    if sn not in S: continue
    s = S[sn]; off, size = s[4], s[5]
    for i in range(0, size - 3, 4):
        v, = struct.unpack_from('<I', elf, off + i)
        if looks_like_start(v): found.add(v)
known = set()
if len(sys.argv) > 2:
    known = {int(m, 16) for m in re.findall(r'@0x([0-9A-Fa-f]+)', open(sys.argv[2]).read())}
new = sorted(found - known)
print(f'# {len(found)} pointer targets, {len(new)} not already in config', file=sys.stderr)
for a in new: print(f'  "sub_{a:08X}@0x{a:08X}",')
