#!/usr/bin/env python3
"""Inline VU1Interpreter::normalizeOperand (7% of CPU in the fight profile).
Usage: vu1inline_patch.py <PS2Recomp root>"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"

# normalizeOperand (7% of CPU in the profile) is tiny but was an out-of-line call: inline it
h = hdr.read_text()
old = "    float normalizeOperand(float value) const;\n"
if old in h:
    h = h.replace(old,
        "    float normalizeOperand(float value) const\n"
        "    {\n"
        "        uint32_t bits = 0;\n"
        "        __builtin_memcpy(&bits, &value, sizeof(bits));\n"
        "        const uint32_t exponent = (bits >> 23) & 0xFFu;\n"
        "        if (__builtin_expect(exponent == 0u, 0))\n"
        "            bits &= 0x80000000u;\n"
        "        else if (__builtin_expect(exponent == 0xFFu, 0))\n"
        "            bits = (bits & 0x80000000u) | 0x7F7FFFFFu;\n"
        "        else\n"
        "            return value;\n"
        "        __builtin_memcpy(&value, &bits, sizeof(value));\n"
        "        return value;\n"
        "    }\n", 1)
    hdr.write_text(h)
    c = core.read_text()
    start = c.index("float VU1Interpreter::normalizeOperand(float value) const\n{")
    end = c.index("\n}\n", start) + 3
    c = c[:start] + c[end:]
    core.write_text(c)
    print("inlined normalizeOperand")
