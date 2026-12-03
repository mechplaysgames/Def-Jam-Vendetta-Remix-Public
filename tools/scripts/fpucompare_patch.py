#!/usr/bin/env python3
"""EE FPU compares (C.cond.S) with PS2 semantics instead of IEEE ones.

The PS2 FPU has no NaN or infinity: an exponent of 255 is just a big number
(0x7fffffff, the value it gives for overflow and division by zero, is the
largest positive one), and denormals count as zero. The runtime compared
floats with host IEEE rules, so any compare against such a value was false.
That broke clamps like "if (t > 1.0f) t = 1.0f" after a division by zero:
in Def Jam Vendetta the fighter-intro light colour on The Warehouse stage
stayed at 0x7fffffff and the fighters came out white.

PS2 floats order like sign-magnitude integers, so each operand is mapped to a
signed key (zero and denormals to 0) and the keys are compared. The unordered
conditions never hold on the PS2, so UN/UEQ/ULT/ULE and their signalling
twins reduce to the ordered ones.
Usage: fpucompare_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/ps2_runtime_macros.h"
h = hdr.read_text()
if "ps2_fcmpkey" in h:
    print("fpucompare_patch: already applied")
    raise SystemExit

old = {
    "FPU_C_UN_S": "#define FPU_C_UN_S(a, b) (isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_EQ_S": "#define FPU_C_EQ_S(a, b) ((float)(a) == (float)(b))",
    "FPU_C_UEQ_S": "#define FPU_C_UEQ_S(a, b) ((float)(a) == (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_OLT_S": "#define FPU_C_OLT_S(a, b) ((float)(a) < (float)(b))",
    "FPU_C_ULT_S": "#define FPU_C_ULT_S(a, b) ((float)(a) < (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_OLE_S": "#define FPU_C_OLE_S(a, b) ((float)(a) <= (float)(b))",
    "FPU_C_ULE_S": "#define FPU_C_ULE_S(a, b) ((float)(a) <= (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_NGLE_S": "#define FPU_C_NGLE_S(a, b) (isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_SEQ_S": "#define FPU_C_SEQ_S(a, b) ((float)(a) == (float)(b))",
    "FPU_C_NGL_S": "#define FPU_C_NGL_S(a, b) ((float)(a) == (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_LT_S": "#define FPU_C_LT_S(a, b) ((float)(a) < (float)(b))",
    "FPU_C_NGE_S": "#define FPU_C_NGE_S(a, b) ((float)(a) < (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
    "FPU_C_LE_S": "#define FPU_C_LE_S(a, b) ((float)(a) <= (float)(b))",
    "FPU_C_NGT_S": "#define FPU_C_NGT_S(a, b) ((float)(a) <= (float)(b) || isnan((float)(a)) || isnan((float)(b)))",
}
new = {
    "FPU_C_UN_S": "#define FPU_C_UN_S(a, b) ((void)(a), (void)(b), false)",
    "FPU_C_EQ_S": "#define FPU_C_EQ_S(a, b) (ps2_fcmpkey(a) == ps2_fcmpkey(b))",
    "FPU_C_UEQ_S": "#define FPU_C_UEQ_S(a, b) (ps2_fcmpkey(a) == ps2_fcmpkey(b))",
    "FPU_C_OLT_S": "#define FPU_C_OLT_S(a, b) (ps2_fcmpkey(a) < ps2_fcmpkey(b))",
    "FPU_C_ULT_S": "#define FPU_C_ULT_S(a, b) (ps2_fcmpkey(a) < ps2_fcmpkey(b))",
    "FPU_C_OLE_S": "#define FPU_C_OLE_S(a, b) (ps2_fcmpkey(a) <= ps2_fcmpkey(b))",
    "FPU_C_ULE_S": "#define FPU_C_ULE_S(a, b) (ps2_fcmpkey(a) <= ps2_fcmpkey(b))",
    "FPU_C_NGLE_S": "#define FPU_C_NGLE_S(a, b) ((void)(a), (void)(b), false)",
    "FPU_C_SEQ_S": "#define FPU_C_SEQ_S(a, b) (ps2_fcmpkey(a) == ps2_fcmpkey(b))",
    "FPU_C_NGL_S": "#define FPU_C_NGL_S(a, b) (ps2_fcmpkey(a) == ps2_fcmpkey(b))",
    "FPU_C_LT_S": "#define FPU_C_LT_S(a, b) (ps2_fcmpkey(a) < ps2_fcmpkey(b))",
    "FPU_C_NGE_S": "#define FPU_C_NGE_S(a, b) (ps2_fcmpkey(a) < ps2_fcmpkey(b))",
    "FPU_C_LE_S": "#define FPU_C_LE_S(a, b) (ps2_fcmpkey(a) <= ps2_fcmpkey(b))",
    "FPU_C_NGT_S": "#define FPU_C_NGT_S(a, b) (ps2_fcmpkey(a) <= ps2_fcmpkey(b))",
}
for k, line in old.items():
    assert h.count(line) == 1, k
    h = h.replace(line, new[k], 1)

helper = """// fpucompare_patch.py: PS2 FPU compare order. Exponent 255 is an ordinary (huge) value,
// zero and denormals are 0, and the rest orders like a sign-magnitude integer.
static inline int32_t ps2_fcmpkey(float value)
{
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    if ((bits & 0x7F800000u) == 0u)
        return 0;
    const int32_t magnitude = static_cast<int32_t>(bits & 0x7FFFFFFFu);
    return (bits & 0x80000000u) ? -magnitude : magnitude;
}
"""
anchor = "#define FPU_C_F_S(a, b) (0)"
assert h.count(anchor) == 1
h = h.replace(anchor, helper + anchor, 1)
hdr.write_text(h)
print("fpucompare_patch: ok")
