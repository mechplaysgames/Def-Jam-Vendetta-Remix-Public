#!/usr/bin/env python3
"""Dev aid: PS2X_FPU_ZEROLOG=1 logs EE FPU divisions (DIV.S / RSQRT.S) by zero.

Each distinct calling site is logged up to 3 times (200 lines in total) with the
host return address, its offset from ps2xFpuZeroNote (to look the site up with
nm), the symbol dladdr finds, and the operand bits. On the PS2 these give
+-0x7fffffff; a value like that ending up somewhere it should not usually
means the divisor was zero here but not on the console.
Usage: fpuzero_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/ps2_runtime_macros.h"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

h = hdr.read_text()
if "ps2xFpuZeroNote" not in h:
    decl = "void ps2xFpuZeroNote(const void *caller, float a, float b, int kind); // fpuzero_patch.py\n"
    anchor = "// A zero divisor gives +-max with the sign of fs xor ft.\n"
    assert h.count(anchor) == 1
    h = h.replace(anchor, decl + anchor, 1)
    old = ("    if ((ub & PS2_FLOAT_EXP_MASK) == 0u)\n"
           "        return std::bit_cast<float>(((ua ^ ub) & PS2_FLOAT_SIGN_MASK) | PS2_FLOAT_MAX_BITS);\n")
    assert h.count(old) == 1
    h = h.replace(old, ("    if ((ub & PS2_FLOAT_EXP_MASK) == 0u)\n    {\n"
                        "        ps2xFpuZeroNote(__builtin_return_address(0), a, b, 0);\n"
                        "        return std::bit_cast<float>(((ua ^ ub) & PS2_FLOAT_SIGN_MASK) | PS2_FLOAT_MAX_BITS);\n    }\n"), 1)
    old = ("    if ((std::bit_cast<uint32_t>(b) & PS2_FLOAT_EXP_MASK) == 0u)\n"
           "        return std::bit_cast<float>((std::bit_cast<uint32_t>(a) & PS2_FLOAT_SIGN_MASK) | PS2_FLOAT_MAX_BITS);\n")
    assert h.count(old) == 1
    h = h.replace(old, ("    if ((std::bit_cast<uint32_t>(b) & PS2_FLOAT_EXP_MASK) == 0u)\n    {\n"
                        "        ps2xFpuZeroNote(__builtin_return_address(0), a, b, 1);\n"
                        "        return std::bit_cast<float>((std::bit_cast<uint32_t>(a) & PS2_FLOAT_SIGN_MASK) | PS2_FLOAT_MAX_BITS);\n    }\n"), 1)
    hdr.write_text(h)

r = rt.read_text()
if "void ps2xFpuZeroNote" not in r:
    r += r'''

// fpuzero_patch.py: PS2X_FPU_ZEROLOG=1 logs EE FPU divisions by zero, per calling site.
#ifndef _WIN32
#include <dlfcn.h>
#endif
#include <map>
#include <mutex>
void ps2xFpuZeroNote(const void *caller, float a, float b, int kind)
{
    static const bool on = std::getenv("PS2X_FPU_ZEROLOG") != nullptr;
    if (!on)
        return;
    static std::mutex m;
    static std::map<const void *, unsigned> seen;
    static unsigned total = 0;
    std::lock_guard<std::mutex> lock(m);
    if (total >= 200u || seen[caller]++ >= 3u)
        return;
    ++total;
    uint32_t ua = 0, ub = 0;
    std::memcpy(&ua, &a, 4);
    std::memcpy(&ub, &b, 4);
    const char *sym = "?";
#ifndef _WIN32
    Dl_info info{};
    if (dladdr(caller, &info) && info.dli_sname)
        sym = info.dli_sname;
#endif
    const long long off = (long long)((const char *)caller - (const char *)(const void *)&ps2xFpuZeroNote);
    std::fprintf(stderr, "[fpuzero] %s %p (note%+lld) %s a=%08x b=%08x hit %u\n", kind ? "rsqrt" : "div", caller, off, sym, ua, ub, seen[caller]);
}
'''
    rt.write_text(r)
print("fpuzero_patch: ok")
