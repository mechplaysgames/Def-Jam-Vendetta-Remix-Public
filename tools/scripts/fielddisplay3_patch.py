#!/usr/bin/env python3
"""Field-display auto mode: don't line-double full-height movie frames.

The EA BIG movie uses buffers 480 lines apart with a 512-line display area. The
old test (gap < display height) line-doubled it, so only the top half of the
movie was shown, magnified 2x. Half-height menu frames sit ~DH/2 apart, so the
threshold is now 3/4 of the display height.
Run after fielddisplay2_patch.py.  Usage: fielddisplay3_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp"
s = p.read_text()
old = "            if (linesApart >= frame.height)\n                return; // full-height buffers (e.g. movies): show as-is\n"
if old not in s:
    print("already patched", p)
    sys.exit(0)
s = s.replace(old,
    "            // half-height frames sit ~DH/2 apart (menus: 256 lines for DH 448); full frames (movies: 480 lines\n"
    "            // apart, DH 512) must not be line-doubled even though the display area is taller than the gap\n"
    "            if (linesApart * 4u >= static_cast<uint64_t>(frame.height) * 3u)\n"
    "                return; // full-height buffers (e.g. movies): show as-is\n", 1)
p.write_text(s)
print("patched", p)
