#!/usr/bin/env python3
"""Fix four more MMI macros found by testing every macro against the instruction definitions
(none of them is used by Def Jam Vendetta, so this changes nothing in this game):

  PEXEH   exchanges halfwords 0 and 2 of each 64-bit half (was: swapped neighbours)
  PEXEW   exchanges words 0 and 2                          (was: swapped neighbours)
  PROT3W  rotates the low three words, word 3 stays        (was: rotated all four)
  PABSW / PABSH saturate: |most negative| is the most positive value (was: stayed negative)

usage: mmi_misc_patch.py <PS2Recomp root>   (idempotent)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/include/ps2_runtime_macros.h"
s = p.read_text()
if "PEXEH: halfwords 0 and 2" in s:
    print("[mmi-misc] already patched"); sys.exit(0)
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[mmi-misc] anchor not found/unique: {old[:60]!r}")
    s = s.replace(old, new)
rep("#define PS2_PEXEH(rs) _mm_shufflelo_epi16(_mm_shufflehi_epi16(rs, _MM_SHUFFLE(2, 3, 0, 1)), _MM_SHUFFLE(2, 3, 0, 1))",
    "// PEXEH: halfwords 0 and 2 of each 64-bit half change places\n"
    "#define PS2_PEXEH(rs) _mm_shufflelo_epi16(_mm_shufflehi_epi16(rs, _MM_SHUFFLE(3, 0, 1, 2)), _MM_SHUFFLE(3, 0, 1, 2))")
rep("#define PS2_PEXEW(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(2, 3, 0, 1))",
    "#define PS2_PEXEW(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(3, 0, 1, 2)) // words 0 and 2 change places")
rep("#define PS2_PROT3W(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(0, 3, 2, 1))",
    "#define PS2_PROT3W(rs) _mm_shuffle_epi32(rs, _MM_SHUFFLE(3, 0, 2, 1)) // rd = {rs3, rs0, rs2, rs1}")
rep("#define PS2_PABSW(a) _mm_abs_epi32((__m128i)(a))",
    "#define PS2_PABSW(a) _mm_add_epi32(_mm_abs_epi32((__m128i)(a)), _mm_cmpeq_epi32((__m128i)(a), _mm_set1_epi32(INT32_MIN))) // saturating")
rep("#define PS2_PABSH(a) _mm_abs_epi16((__m128i)(a))",
    "#define PS2_PABSH(a) _mm_sub_epi16(_mm_abs_epi16((__m128i)(a)), _mm_srli_epi16(_mm_abs_epi16((__m128i)(a)), 15)) // saturating")
p.write_text(s)
print("[mmi-misc] ps2_runtime_macros.h patched")
