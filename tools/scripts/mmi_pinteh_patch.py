#!/usr/bin/env python3
"""Fix the MMI instructions PINTEH and PINTH.

PINTEH interleaves the EVEN halfwords of rt and rs (rd.h0 = rt.h0, rd.h1 = rs.h0, rd.h2 = rt.h2, ...), and PINTH
interleaves the low four halfwords of rt with the high four of rs. The runtime had them as plain unpackhi /
unpacklo of the two registers. Def Jam Vendetta's audio mixer uses `pinteh $x, $zero, $pos` to pull the four
16-bit fractions out of four 16.16 resampling positions (sub_001E8088, the 44.1 kHz -> 48 kHz linear
resampler); with the wrong lanes two of every four output samples were not interpolated at all and the other
two used a neighbour's fraction, which is the crackle/fizz in the intro and every other 44.1 kHz movie.

usage: mmi_pinteh_patch.py <PS2Recomp root>   (idempotent)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/include/ps2_runtime_macros.h"
s = p.read_text()
if "PINTEH: even halfwords" in s:
    print("[pinteh] already patched"); sys.exit(0)
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[pinteh] anchor not found/unique: {old[:60]!r}")
    s = s.replace(old, new)
rep("#define PS2_PINTH(a, b) _mm_unpacklo_epi16(_mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(3, 2, 1, 0)), _mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(3, 2, 1, 0)))",
    "// PINTH: low four halfwords of rt (b) interleaved with the high four of rs (a)\n"
    "#define PS2_PINTH(a, b) _mm_unpacklo_epi16((__m128i)(b), _mm_srli_si128((__m128i)(a), 8))")
rep("#define PS2_PINTEH(a, b) _mm_unpackhi_epi16(_mm_shuffle_epi32((__m128i)(b), _MM_SHUFFLE(3, 2, 1, 0)), _mm_shuffle_epi32((__m128i)(a), _MM_SHUFFLE(3, 2, 1, 0)))",
    "// PINTEH: even halfwords of rt (b) in the low half of each word, even halfwords of rs (a) in the high half\n"
    "#define PS2_PINTEH(a, b) _mm_or_si128(_mm_and_si128((__m128i)(b), _mm_set1_epi32(0x0000FFFF)), _mm_slli_epi32((__m128i)(a), 16))")
p.write_text(s)
print("[pinteh] ps2_runtime_macros.h patched")
