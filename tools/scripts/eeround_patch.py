#!/usr/bin/env python3
"""Round the game's own math the way a PS2 does.

The PS2's main processor (its FPU, and VU0 in macro mode) always rounds toward zero and reads and writes denormals as
zero. The runtime left the PC's rounding to nearest on the game thread, so every result could be one step too large.
Games that test tight limits then behave differently: in The Punisher, whose port uses the same tools, the player got
stuck for good in a corner. VU1 already ran with rounding toward zero.

PS2X_EE_ROUND=nearest brings the old rounding back, for comparisons.

Usage: eeround_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "eeround_patch.py" in s:
    print("already patched", p)
    sys.exit(0)
old = '''        ThreadNaming::SetCurrentThreadName("GameThread");
'''
new = old + '''        {
            // eeround_patch.py: the EE rounds toward zero and has no denormals (all exceptions stay masked)
            const char *round = std::getenv("PS2X_EE_ROUND");
            if (!round || std::string(round) != "nearest")
                _mm_setcsr(0x1F80u | 0x6000u | 0x8000u | 0x0040u); // toward zero, flush to zero, denormals are zero
        }
'''
assert s.count(old) == 1, p
p.write_text(s.replace(old, new, 1))
print("patched", p)
