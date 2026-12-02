#!/usr/bin/env python3
"""VU1 speed-up, part 7: skip MAC/status flag work when no microcode reads it.

Every FMAC instruction computed MAC/status flags (sticky product checks, flag
pipeline entries) although most VU1 programs never read them. Whenever the VU
code memory changes, the interpreter now scans it for the instructions that read
MAC/status flags (FSEQ/FSSET/FSAND/FSOR/FMEQ/FMAND/FMOR). If there are none, FMAC
results are only clamped and stored; flag computation is skipped. Clip flags
(CLIP/FC*) are untouched. PS2X_VU1_ACCURATE=1 always computes flags.
Usage: vu1flags_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"

h = hdr.read_text()
if "m_codeReadsFlags" not in h:
    old = "    bool m_decodedCodeCacheValid = false;\n"
    assert h.count(old) == 1
    h = h.replace(old, old + "    bool m_codeReadsFlags = true; // false when the tracked VU code never reads MAC/status flags\n", 1)
    hdr.write_text(h)

c = core.read_text()
if "m_codeReadsFlags" in c:
    print("already patched", core)
    sys.exit(0)

old = ("    // pairs are decoded lazily in getDecodedInstructionPairForPc\n"
       "    (void)vuCode;\n")
assert c.count(old) == 1, "run vu1cache_patch.py first"
c = c.replace(old,
    "    // pairs are decoded lazily in getDecodedInstructionPairForPc\n"
    "    {\n"
    "        // does any lower instruction read the MAC/status flags?\n"
    "        bool reads = std::getenv(\"PS2X_VU1_ACCURATE\") != nullptr;\n"
    "        const uint32_t pairs = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);\n"
    "        for (uint32_t i = 0; i < pairs && !reads; ++i)\n"
    "        {\n"
    "            uint32_t lower = 0, upper = 0;\n"
    "            std::memcpy(&lower, vuCode + i * 8u, 4);\n"
    "            std::memcpy(&upper, vuCode + i * 8u + 4u, 4);\n"
    "            if ((upper & 0x80000000u) != 0u)\n"
    "                continue; // I bit: the lower word is a float immediate\n"
    "            const uint32_t op = lower >> 25;\n"
    "            if ((op >= 0x14u && op <= 0x18u) || op == 0x1Au || op == 0x1Bu)\n"
    "                reads = true;\n"
    "        }\n"
    "        m_codeReadsFlags = reads;\n"
    "        static int s_lastReads = -1;\n"
    "        if (s_lastReads != (reads ? 1 : 0))\n"
    "        {\n"
    "            s_lastReads = reads ? 1 : 0;\n"
    "            std::fprintf(stderr, \"[vu] code reads MAC/status flags: %s\\n\", reads ? \"yes\" : \"no\");\n"
    "        }\n"
    "    }\n", 1)

for fn, apply in (("applyFmacDest(float *dst, float *result, uint8_t dest)", "applyDest(dst, result, dest);"),
                  ("applyFmacDestAcc(float *result, uint8_t dest)", "applyDestAcc(result, dest);")):
    head = f"void VU1Interpreter::{fn}\n{{\n"
    assert c.count(head) == 1, fn
    fast = ("    if (!m_codeReadsFlags && m_decodedCodeCacheValid)\n"
            "    {\n"
            "        for (uint32_t component = 0; component < 4u; ++component)\n"
            "            if ((dest & laneForComponent(component)) != 0u)\n"
            "                result[component] = normalizeOperand(result[component]);\n"
            f"        {apply}\n"
            "        return;\n"
            "    }\n")
    c = c.replace(head, head + fast, 1)
if "#include <cstdlib>" not in c:
    c = "#include <cstdlib>\n" + c
core.write_text(c)
print("patched", core)
