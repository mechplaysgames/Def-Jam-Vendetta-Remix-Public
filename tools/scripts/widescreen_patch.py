#!/usr/bin/env python3
"""True widescreen for SLUS-20639: PS2X_WIDESCREEN=1 widens the 3D view to PS2X_ASPECT instead of stretching it.
Two places in the game's code, found by the community 16:9 patch (PCSX2 patches, SLUS-20639_4042248C):
  0x1a17b4  the projection's height over width, 0.75: now the shown picture's (0.5625 at 16:9, 0.28125 at 32:9)
  0x197be4  the angle beyond which crowd rows are left out: widened to match (ps2x_aspect.h, cullAngle)
Run after the generated code has been copied into the runtime (rebuild_game.sh does this).
Usage: widescreen_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
rt = Path(sys.argv[1]) / "ps2xRuntime"
h = rt / "include/ps2_runtime_macros.h"
s = h.read_text()
OLD = """static inline bool ps2xWidescreen()
{
    static const bool on = []() { const char *v = std::getenv("PS2X_WIDESCREEN"); return v && v[0] != '\\0' && v[0] != '0'; }();
    return on;
}
"""
NEW = """// The game's projection takes the picture's height over its width: 0.75, or that of the shape shown (ps2x_aspect.h)
static inline uint32_t ps2xProjectionBits()
{
    const float f = 1.0f / ps2x_aspect::view();
    uint32_t bits;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
}
"""
if "ps2xProjectionBits" not in s:
    s = s.replace(OLD, "")
    anchor = "#define FPU_CVT_W_S(a)"
    assert s.count(anchor) == 1
    s = s.replace(anchor, NEW + anchor, 1)
    assert s.count("#include <cstdint>\n") == 1
    s = s.replace("#include <cstdint>\n", '#include <cstdint>\n#include "ps2x_aspect.h"\n', 1)
    h.write_text(s)
    print("patched", h)
for name, old, new in (
    ("sub_001A1768_0x1a1768.cpp",
     "    ctx->pc = 0x1a17b4u;\n    SET_GPR_S32(ctx, 1, (int32_t)((uint32_t)16192 << 16));\n",
     "    ctx->pc = 0x1a17b4u;\n    SET_GPR_S32(ctx, 1, (int32_t)ps2xProjectionBits());\n"),
    ("sub_00197B88_0x197b88.cpp",
     "ctx->f[20] = FPU_DIV_S(ctx->f[20], ctx->f[0]); }\n",
     "ctx->f[20] = FPU_DIV_S(ctx->f[20], ctx->f[0]); }\n    ctx->f[20] = ps2x_aspect::cullAngle(ctx->f[20]);\n"),
):
    f = rt / "src/runner" / name
    c = f.read_text()
    if "ps2x_aspect" in c or "ps2xProjectionBits" in c:
        print("already patched", f); continue
    assert c.count(old) == 1, name
    f.write_text(c.replace(old, new, 1))
    print("patched", f)
