#!/usr/bin/env python3
"""TEST.ZTE=0 disables the depth test.

The CPU rasterizer always used TEST.ZTST, so a primitive drawn with TEST=0
(ZTE=0, ZTST=NEVER) was never drawn. Def Jam Vendetta draws its whole fight HUD
(health bars, names) that way. Real hardware (and PCSX2) treat ZTE=0 as "no depth
test": every pixel passes.
Usage: zte_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp"
s = p.read_text()
old = "    pipe.ztestMethod = static_cast<uint32_t>((ctx.test >> 17) & 3u);\n"
if old not in s:
    print("already patched", p)
    sys.exit(0)
s = s.replace(old,
    "    // ZTE=0: no depth test (ZTST is ignored), as on hardware\n"
    "    pipe.ztestMethod = ((ctx.test >> 16) & 1u) != 0u ? static_cast<uint32_t>((ctx.test >> 17) & 3u) : 1u;\n", 1)
p.write_text(s)
print("patched", p)
