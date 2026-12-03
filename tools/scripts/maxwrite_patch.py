#!/usr/bin/env python3
"""Dev aid: PS2X_MAXWRITE_LOG=1 logs guest stores of the PS2 float max 0x7fffffff.

The PS2 FPU gives +-0x7fffffff for overflow and division by zero. This logs
the guest pc (ctx->pc) of every store that writes that word (any 32-bit lane
of a 32/64/128-bit store), up to 3 times per pc and 300 lines in total, so a
value like that ending up in, say, a light colour can be traced to the code
that produced it.
Usage: maxwrite_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/ps2_runtime.h"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

h = hdr.read_text()
old = """    (void)rdram;
    (void)guestAddr;
    (void)size;
    (void)valueLo;
    (void)valueHi;
    (void)op;
    (void)ctx;
    // TODO we dont need this anymore so on next release it will be deleted
}"""
if "ps2xMaxWriteNote" not in h:
    assert h.count(old) == 1
    new = """    (void)rdram;
    (void)op;
    // maxwrite_patch.py: report stores of the PS2 float max (PS2X_MAXWRITE_LOG=1).
    const uint32_t l0 = (uint32_t)valueLo, l1 = (uint32_t)(valueLo >> 32), l2 = (uint32_t)valueHi, l3 = (uint32_t)(valueHi >> 32);
    if (__builtin_expect((l0 & 0x7fffffffu) == 0x7fffffffu ||
                         (size >= 8u && (l1 & 0x7fffffffu) == 0x7fffffffu) ||
                         (size >= 16u && ((l2 & 0x7fffffffu) == 0x7fffffffu || (l3 & 0x7fffffffu) == 0x7fffffffu)), 0))
        ps2xMaxWriteNote(guestAddr, size, valueLo, valueHi, ctx);
}"""
    h = h.replace(old, new, 1)
    decl = "void ps2xMaxWriteNote(uint32_t guestAddr, uint32_t size, uint64_t lo, uint64_t hi, const R5900Context *ctx); // maxwrite_patch.py\n"
    anchor = "inline void ps2TraceGuestWrite(uint8_t *rdram,"
    h = h.replace(anchor, decl + anchor, 1)
    hdr.write_text(h)

r = rt.read_text()
if "void ps2xMaxWriteNote" not in r:
    r += r'''

// maxwrite_patch.py
#include <map>
#include <mutex>
void ps2xMaxWriteNote(uint32_t guestAddr, uint32_t size, uint64_t lo, uint64_t hi, const R5900Context *ctx)
{
    static const bool on = std::getenv("PS2X_MAXWRITE_LOG") != nullptr;
    if (!on)
        return;
    // 0xffffffff (-1) is everywhere; only a lane of exactly +-0x7fffffff counts, and not -1.
    const uint32_t lanes[4] = {(uint32_t)lo, (uint32_t)(lo >> 32), (uint32_t)hi, (uint32_t)(hi >> 32)};
    bool real = false;
    for (uint32_t k = 0; k < size / 4u && k < 4u; ++k)
        real |= lanes[k] == 0x7fffffffu || lanes[k] == 0xffffffffu ? lanes[k] == 0x7fffffffu : false;
    if (!real)
        return;
    static std::mutex m;
    static std::map<uint32_t, unsigned> seen;
    static unsigned total = 0;
    std::lock_guard<std::mutex> lock(m);
    const uint32_t pc = ctx ? ctx->pc : 0u;
    if (total >= 300u || seen[pc]++ >= 3u)
        return;
    ++total;
    std::fprintf(stderr, "[maxwrite] pc %06x ra %06x store%u @%08x = %08x %08x %08x %08x\n", pc,
                 ctx ? (uint32_t)GPR_U32(ctx, 31) : 0u, size * 8u, guestAddr, lanes[0], lanes[1], lanes[2], lanes[3]);
}
'''
    rt.write_text(r)
print("maxwrite_patch: ok")
