#!/usr/bin/env python3
"""R5900 cvt.w.s truncates toward zero (the PS2 FPU has no other rounding mode) and saturates.
The runtime rounded to nearest, so game code that does trunc(x + 0.5) got x rounded up twice:
the fight-intro crowd animation advanced 2 steps per frame instead of 1.
Usage: cvtws_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/include/ps2_runtime_macros.h"
s = p.read_text()
old = "#define FPU_CVT_W_S(a) ((int32_t)nearbyintf((float)(a)))"
if old in s:
    s = s.replace(old, """static inline int32_t ps2xCvtWS(float value)
{
    if (!(value < 2147483648.0f))
        return value != value && std::signbit(value) ? INT32_MIN : INT32_MAX; // +overflow and NaN saturate
    if (value <= -2147483648.0f)
        return INT32_MIN;
    return (int32_t)value;
}
#define FPU_CVT_W_S(a) (ps2xCvtWS((float)(a)))""", 1)
    if "#include <cmath>" not in s:
        s = "#include <cmath>\n#include <cstdint>\n" + s
    p.write_text(s)
    print("patched", p)
else:
    print("already patched or not found", p)
