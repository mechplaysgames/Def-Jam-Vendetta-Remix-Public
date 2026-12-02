#!/usr/bin/env python3
"""VU1 speed-up, part 5: walk only the set bits of VI read/write masks
(calculatePairReadyCycle / markPairWrites looped over all 15 VI registers for
every instruction pair).
Usage: vu1loops_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"
c = core.read_text()
if "__builtin_ctz(viBits)" in c:
    print("already patched", core)
    sys.exit(0)

old = ("        for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)\n"
       "        {\n"
       "            if ((usage->viRead & (1u << reg)) != 0u)\n"
       "                ready = std::max(ready, m_viReady[reg]);\n"
       "        }\n")
assert c.count(old) == 1, "viRead loop"
c = c.replace(old,
       "        for (uint32_t viBits = usage->viRead & 0xFFFEu; viBits != 0u; viBits &= viBits - 1u)\n"
       "        {\n"
       "            const uint32_t reg = static_cast<uint32_t>(__builtin_ctz(viBits));\n"
       "            if (reg < m_viReady.size())\n"
       "                ready = std::max(ready, m_viReady[reg]);\n"
       "        }\n", 1)

old = ("    for (uint32_t reg = 1; reg < m_viReady.size(); ++reg)\n"
       "    {\n"
       "        if ((decoded.lowerUsage.viWrite & (1u << reg)) != 0u)\n")
assert c.count(old) == 1, "viWrite loop"
c = c.replace(old,
       "    for (uint32_t viBits = decoded.lowerUsage.viWrite & 0xFFFEu; viBits != 0u; viBits &= viBits - 1u)\n"
       "    {\n"
       "        const uint32_t reg = static_cast<uint32_t>(__builtin_ctz(viBits));\n"
       "        if (reg < m_viReady.size())\n", 1)

core.write_text(c)
print("patched", core)
