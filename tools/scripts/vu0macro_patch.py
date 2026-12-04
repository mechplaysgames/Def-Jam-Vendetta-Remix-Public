#!/usr/bin/env python3
"""VU0 macro-mode DIV, SQRT, RSQRT and FTOI with PS2 results (recompiler output + runtime helpers).

The recompiler translated them with host float rules, unlike the VU1 interpreter:
* VDIV gave 0 for a zero divisor; the VU gives +-max (sign of fs xor ft).
* VRSQRT computed 1 / sqrt(ft), ignoring fs; the VU computes fs / sqrt(|ft|), and +-max (sign of fs) for 0.
* VSQRT gave 0 for a negative ft; the VU takes sqrt(|ft|).
* VFTOIn used _mm_cvttps_epi32, which gives 0x80000000 for any value too large; the VU saturates to
  0x7fffffff / 0x80000000 by sign.
Operands are read the VU way (exponent 255 is +-max, denormals are 0) and results never become NaN or
infinity. Def Jam Vendetta uses VSQRT (7 sites) and VFTOI (8 sites) and not VDIV or VRSQRT; this keeps it
from going the way of the Warehouse lighting bug (fpucompare_patch.py) should a value ever overflow.
Usage: vu0macro_patch.py <PS2Recomp root>   (then rebuild: the game code is generated again)
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
gen = root / "ps2xRecomp/src/lib/vu_translation_helpers.cpp"
hdr = root / "ps2xRuntime/include/ps2_runtime_macros.h"

g = gen.read_text()
if "ps2_vu0_div" not in g:
    reps = [
        ('ctx->vu0_q = (ft != 0.0f) ? (fs / ft) : 0.0f; }}", fs_reg, fs_reg, fsf, ft_reg, ft_reg, ftf);',
         'ctx->vu0_q = ps2_vu0_div(fs, ft); }}", fs_reg, fs_reg, fsf, ft_reg, ft_reg, ftf);'),
        ('ctx->vu0_q = sqrtf(std::max(0.0f, ft)); }}", ft_reg, ft_reg, ftf);',
         'ctx->vu0_q = ps2_vu0_sqrt(ft); }}", ft_reg, ft_reg, ftf);'),
        ('''        uint8_t ftf = inst.vectorInfo.ftf;
        uint8_t ft_reg = inst.rt;
        return fmt::format("{{ float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(0,0,0,{}))); ctx->vu0_q = (ft > 0.0f) ? (1.0f / sqrtf(ft)) : 0.0f; }}", ft_reg, ft_reg, ftf);''',
         '''        uint8_t fsf = inst.vectorInfo.fsf;
        uint8_t ftf = inst.vectorInfo.ftf;
        uint8_t fs_reg = inst.rd;
        uint8_t ft_reg = inst.rt;
        return fmt::format("{{ float fs = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(0,0,0,{}))); float ft = _mm_cvtss_f32(_mm_shuffle_ps(ctx->vu0_vf[{}], ctx->vu0_vf[{}], _MM_SHUFFLE(0,0,0,{}))); ctx->vu0_q = ps2_vu0_rsqrt(fs, ft); }}", fs_reg, fs_reg, fsf, ft_reg, ft_reg, ftf);'''),
        ('"__m128i res_i = _mm_cvttps_epi32(src); "', '"__m128i res_i = ps2_vu0_ftoi(src); "'),
    ]
    for old, new in reps:
        assert g.count(old) == 1, old[:60]
        g = g.replace(old, new, 1)
    gen.write_text(g)

h = hdr.read_text()
if "ps2_vu0_div" not in h:
    helpers = r'''
// vu0macro_patch.py: VU0 macro DIV / SQRT / RSQRT / FTOI with VU results. Operands: exponent 255 is +-max,
// denormals are 0 (as the VU1 interpreter's normalizeOperand); results are never NaN or infinity.
inline float ps2_vu_operand(float v)
{
    const uint32_t b = std::bit_cast<uint32_t>(v);
    const uint32_t e = (b >> 23) & 0xFFu;
    if (e == 0u)
        return std::bit_cast<float>(b & 0x80000000u);
    if (e == 0xFFu)
        return std::bit_cast<float>((b & 0x80000000u) | 0x7F7FFFFFu);
    return v;
}
inline float ps2_vu0_div(float fs, float ft)
{
    fs = ps2_vu_operand(fs);
    ft = ps2_vu_operand(ft);
    if (ft == 0.0f)
        return std::signbit(fs) != std::signbit(ft) ? -3.402823466e38f : 3.402823466e38f;
    return ps2_vu_operand(fs / ft);
}
inline float ps2_vu0_sqrt(float ft)
{
    return std::sqrt(std::fabs(ps2_vu_operand(ft)));
}
inline float ps2_vu0_rsqrt(float fs, float ft)
{
    fs = ps2_vu_operand(fs);
    const float den = std::sqrt(std::fabs(ps2_vu_operand(ft)));
    if (den == 0.0f)
        return std::signbit(fs) ? -3.402823466e38f : 3.402823466e38f;
    return ps2_vu_operand(fs / den);
}
inline __m128i ps2_vu0_ftoi(__m128 scaled)
{
    alignas(16) float in[4];
    alignas(16) int32_t out[4];
    _mm_store_ps(in, scaled);
    for (int i = 0; i < 4; ++i)
    {
        const float v = ps2_vu_operand(in[i]);
        out[i] = v >= 2147483648.0f ? INT32_MAX : (v <= -2147483648.0f ? INT32_MIN : static_cast<int32_t>(v));
    }
    return _mm_load_si128(reinterpret_cast<const __m128i *>(out));
}
'''
    anchor = "inline float ps2_fdiv(float a, float b)\n"
    assert h.count(anchor) == 1
    h = h.replace(anchor, helpers + "\n" + anchor, 1)
    hdr.write_text(h)
print("vu0macro_patch: ok")
