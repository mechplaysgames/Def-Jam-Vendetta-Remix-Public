#!/usr/bin/env python3
"""sceMpegCreate: clear the decoder's end-of-stream flag (inner+0, read by sceMpegIsEnd) and the two
words beside it, as sceMpegReset already does.

Def Jam Vendetta creates every movie's decoder at the same address. When EABIG.MPC finished, the
runtime set the end flag (mpegend patch); sceMpegCreate did not clear it, so INTRO.MPC, the credits and
the story cinematics all started "already ended" and the movie loop quit on its first frame.
Usage: mpegcreate_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = p.read_text()
marker = "// sceMpegCreate starts a stream that has not ended"
if marker in s:
    print("already patched", p)
    sys.exit(0)
old = """        static const unsigned s_zeroOffsets[] = {
            0xB4, 0xB8, 0xBC, 0xC0, 0xC4, 0xC8, 0xCC, 0xD0, 0xD4, 0xD8, 0xDC, 0xE0, 0xE4, 0xE8, 0xF8,"""
assert s.count(old) == 1, "sceMpegCreate zero list"
new = """        """ + marker + """ (sceMpegIsEnd reads inner+0; a previous movie at
        // the same address left it set).
        mpegGuestWrite32(rdram, uVar3 + 0x00, 0u);
        mpegGuestWrite32(rdram, uVar3 + 0x04, 0u);
        mpegGuestWrite32(rdram, uVar3 + 0x08, 0u);
""" + old
s = s.replace(old, new, 1)
p.write_text(s)
print("patched", p)
