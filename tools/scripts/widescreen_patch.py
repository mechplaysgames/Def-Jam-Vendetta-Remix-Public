#!/usr/bin/env python3
"""True 16:9 for SLUS-20639: PS2X_WIDESCREEN=1 widens the 3D view instead of stretching it.
Uses the two constants of the community widescreen patch (PCSX2 patches, SLUS-20639_4042248C):
  0x1a17b4  lui at,0x3f40 -> 0x3f10   projection aspect 0.75 -> 0.5625
  0x197bbc  lui at,0x3f00 -> 0x3f22   crowd culling width
Run after the generated code has been copied into the runtime (rebuild_game.sh does this).
Usage: widescreen_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
rt = Path(sys.argv[1]) / "ps2xRuntime"
h = rt / "include/ps2_runtime_macros.h"
s = h.read_text()
if "ps2xWidescreen" not in s:
    anchor = "#define FPU_CVT_W_S(a)"
    assert s.count(anchor) == 1
    s = s.replace(anchor, """static inline bool ps2xWidescreen()
{
    static const bool on = []() { const char *v = std::getenv("PS2X_WIDESCREEN"); return v && v[0] != '\\0' && v[0] != '0'; }();
    return on;
}
""" + anchor, 1)
    if "#include <cstdlib>" not in s:
        s = s.replace("#include <cstdint>\n", "#include <cstdint>\n#include <cstdlib>\n", 1)
    h.write_text(s)
    print("patched", h)
for name, pc, old, new in (("sub_001A1768_0x1a1768.cpp", "0x1a17b4u", 16192, 0x3F10), ("sub_00197B88_0x197b88.cpp", "0x197bbcu", 16128, 0x3F22)):
    f = rt / "src/runner" / name
    c = f.read_text()
    if "ps2xWidescreen" in c:
        print("already patched", f); continue
    line = f"    ctx->pc = {pc};\n    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t){old} << 16));\n"
    assert c.count(line) == 1, name
    c = c.replace(line, f"    ctx->pc = {pc};\n    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)(ps2xWidescreen() ? {new} : {old}) << 16));\n", 1)
    f.write_text(c)
    print("patched", f)
