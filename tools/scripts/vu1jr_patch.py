#!/usr/bin/env python3
"""PS2X_VU1_DUMP: also record VU1 JR targets (jump tables) so the AOT translator can
include the code they reach, and merge vu1_dump/index.txt across sessions instead
of overwriting it.  Run after vu1aot_patch.py.  Usage: vu1jr_patch.py <PS2Recomp root>"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
lower = root / "ps2xRuntime/src/lib/vu/ps2_vu1_lower.cpp"

c = core.read_text()
if "ps2xVu1DumpNoteJr" not in c:
    anchor = "void ps2xVu1DumpWriteIndex()\n{"
    assert c.count(anchor) == 1
    c = c.replace(anchor, r'''void ps2xVu1DumpNoteJr(uint32_t target)
{
    if (!vu1DumpEnabled())
        return;
    Vu1DumpState &d = vu1Dump();
    std::lock_guard<std::mutex> lock(d.mutex);
    if (d.generation == UINT64_MAX)
        return;
    ++d.entries[{d.hash, (target & 0x3FFFu) | 0x20000u}];
}

''' + anchor, 1)
    # merge with an existing index
    old = '''    mkdir("vu1_dump", 0755);
    if (FILE *f = std::fopen("vu1_dump/index.txt", "w"))'''
    assert c.count(old) == 1, "index writer"
    c = c.replace(old, '''    mkdir("vu1_dump", 0755);
    if (FILE *in = std::fopen("vu1_dump/index.txt", "r"))
    {
        unsigned long long h = 0, n = 0;
        unsigned int p = 0;
        while (std::fscanf(in, "%llx %x %llu", &h, &p, &n) == 3)
            d.entries[{static_cast<uint64_t>(h), p}] += n;
        std::fclose(in);
    }
    if (FILE *f = std::fopen("vu1_dump/index.txt", "w"))''', 1)
    core.write_text(c)
    print("patched", core)

l = lower.read_text()
if "ps2xVu1DumpNoteJr" not in l:
    old = ("    case 0x24: // JR\n"
           "    {\n"
           "        uint8_t is = VIS(instr);\n"
           "        uint32_t target = ((uint32_t)(uint16_t)readBranchVi(is) * 8u) & pcMask;\n")
    assert l.count(old) == 1, "JR case"
    l = l.replace(old, old + "        {\n            extern void ps2xVu1DumpNoteJr(uint32_t);\n            if (m_unit == Unit::VU1)\n                ps2xVu1DumpNoteJr(target);\n        }\n", 1)
    lower.write_text(l)
    print("patched", lower)
