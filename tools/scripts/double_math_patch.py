#!/usr/bin/env python3
"""Give the runtime's stand-ins for the C library's double functions the real calling convention.

On the PS2 a double is handled in software: sqrt, atan2, fabs and the like take their 64 bits in $a0 (and $a1) and return
them in $v0. The runtime's versions read a float from $f12 and wrote one to $f0, so the game went on with whatever was in
$v0, which is the last number it converted. In Def Jam Vendetta that hit two places:
  - 0x1A17D0 (atan2) stores the camera's two direction angles, which the stages use to turn light beams toward the camera; it
    got the direction's -z instead of either angle.
  - 0x130140 (sqrt) scales a vector to length 1; it divided by the squared length.
The float versions (sqrtf, atan2f and so on) were right and are left alone. __ieee754_rem_pio2f now subtracts pi/2 in
double and rounds to the nearest quarter turn by itself, whatever rounding the game thread uses (eeround_patch.py).

PS2X_FLOAT_LIBM=1 brings the old behavior back, for comparisons.

Usage: double_math_patch.py <PS2Recomp root>
"""
import re
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/LibC.cpp"
s = p.read_text()
if "double_math_patch.py" in s:
    print("already patched", p)
    sys.exit(0)

HELPERS = '''    // double_math_patch.py: a PS2 double travels in the general registers ($a0, $a1, back in $v0), never in $f12
    static double guestDouble(const R5900Context *ctx, int reg)
    {
        const uint64_t bits = GPR_U64(ctx, reg);
        double value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    }

    static void returnGuestDouble(R5900Context *ctx, double value)
    {
        uint64_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        setReturnU64(ctx, bits);
    }

    static bool oldFloatLibm()
    {
        static const bool on = std::getenv("PS2X_FLOAT_LIBM") != nullptr;
        return on;
    }

'''
SIG = "(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)\n    {\n"


def add(name, call):
    global s
    head = f"    void {name}{SIG}"
    assert s.count(head) == 1, name
    s = s.replace(head, head + f"        if (!oldFloatLibm())\n        {{\n            returnGuestDouble(ctx, {call});\n            return;\n        }}\n")


first = f"    void sqrt{SIG}"
assert s.count(first) == 1
s = s.replace(first, HELPERS + first)
names = [n for n in ("sqrt", "sin", "cos", "tan", "atan", "asin", "acos", "exp", "log", "log10", "ceil", "floor", "fabs")
         if f"    void {n}{SIG}" in s]
for n in names:
    add(n, f"::{n}(guestDouble(ctx, 4))")
for n in ("atan2", "pow"):
    add(n, f"::{n}(guestDouble(ctx, 4), guestDouble(ctx, 5))")

s, n = re.subn(r'''        constexpr float kPi = 3\.14159265358979323846f;
        constexpr float kHalfPi = kPi \* 0\.5f;
        constexpr float kInvHalfPi = 2\.0f / kPi;
        const int32_t n = static_cast<int32_t>\(std::nearbyintf\(x \* kInvHalfPi\)\);
        const float y0 = x - \(static_cast<float>\(n\) \* kHalfPi\);
''', '''        constexpr double kHalfPi = 1.57079632679489661923;
        const int32_t n = static_cast<int32_t>(std::floor(x / kHalfPi + 0.5));
        const float y0 = static_cast<float>(x - n * kHalfPi);
''', s)
assert n == 1
p.write_text(s)
print("patched", p, names)
