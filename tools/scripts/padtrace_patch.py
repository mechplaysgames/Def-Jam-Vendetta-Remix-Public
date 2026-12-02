#!/usr/bin/env python3
"""PS2X_PAD_TRACE=1: log libpad calls (first 40 per function, plus scePadRead
whenever a button is held and every 300th read).  Usage: padtrace_patch.py <PS2Recomp root>"""
import re
import sys
from pathlib import Path

pad = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "PS2X_PAD_TRACE" in s:
    print("already patched", pad)
    sys.exit(0)

helper = r'''
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unordered_map>
static bool ps2xPadTraceOn()
{
    static const bool on = std::getenv("PS2X_PAD_TRACE") != nullptr;
    return on;
}
static void ps2xPadTraceCall(const char *name, R5900Context *ctx)
{
    if (!ps2xPadTraceOn())
        return;
    static std::unordered_map<std::string, int> counts;
    if (++counts[name] > 40)
        return;
    std::fprintf(stderr, "[pad] %s(0x%x, 0x%x, 0x%x, 0x%x) ra=0x%x\n", name, getRegU32(ctx, 4), getRegU32(ctx, 5),
                 getRegU32(ctx, 6), getRegU32(ctx, 7), getRegU32(ctx, 31));
}
'''
anchor = "namespace ps2_stubs\n{\n"
idx = s.find(anchor)
assert idx >= 0
s = s[:idx] + helper + "\n" + s[idx:]

count = 0
def add(m):
    global count
    name = m.group(1)
    if name == "scePadRead":
        return m.group(0)
    count += 1
    return m.group(0) + f'        ps2xPadTraceCall("{name}", ctx);\n'
s = re.sub(r"    void (scePad[A-Za-z0-9]*|scePad2[A-Za-z0-9]*|sceMtap[A-Za-z0-9]*)\(uint8_t \*rdram, R5900Context \*ctx, PS2Runtime \*runtime\)\n    \{\n", add, s)

old = "        setReturnS32(ctx, 1);\n    }\n\n    void scePadReqIntToStr("
assert s.count(old) == 1, "scePadRead tail"
s = s.replace(old,
    "        if (ps2xPadTraceOn())\n"
    "        {\n"
    "            static uint32_t reads = 0, held = 0;\n"
    "            ++reads;\n"
    "            const bool pressed = data[2] != 0xFFu || data[3] != 0xFFu;\n"
    "            if ((pressed && held++ < 200) || reads % 300 == 1)\n"
    "                std::fprintf(stderr, \"[pad] read#%u port=%d slot=%d ra=0x%x data=%02x %02x %02x %02x %02x %02x %02x %02x\\n\",\n"
    "                             reads, port, slot, getRegU32(ctx, 31), data[0], data[1], data[2], data[3], data[4], data[5], data[6], data[7]);\n"
    "        }\n" + old, 1)
pad.write_text(s)
print("patched", pad, "functions:", count)
