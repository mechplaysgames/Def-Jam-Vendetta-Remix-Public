#!/usr/bin/env python3
"""PS2X_GS_TRACE=1: log GS register writes while MPEG pictures 20..22 are on screen.

Used to see how the movie frame gets from the decode buffer to the display
(upload rectangles, texture/frame buffers, sprite coordinates).
Run after mpegretry_patch.py.  Usage: gstrace_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
mpeg = root / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
gs = root / "ps2xRuntime/src/lib/gs/gs_frontend.cpp"

s = mpeg.read_text()
if "g_ps2xMpegPicturesShown" not in s:
    s = s.replace("namespace ps2_stubs\n{\n", "std::atomic<uint64_t> g_ps2xMpegPicturesShown{0};\n\nnamespace ps2_stubs\n{\n", 1)
    old = "                g_mpegPictures.fetch_add(1);\n"
    assert s.count(old) == 1
    s = s.replace(old, old + "                g_ps2xMpegPicturesShown.fetch_add(1);\n", 1)
    mpeg.write_text(s)
    print("patched", mpeg)

t = gs.read_text()
if "PS2X_GS_TRACE" not in t:
    hook = r'''
#include <atomic>
#include <cstdio>
#include <cstdlib>
extern std::atomic<uint64_t> g_ps2xMpegPicturesShown;
static void ps2xGsTraceWrite(uint8_t regAddr, uint64_t value)
{
    static const bool enabled = std::getenv("PS2X_GS_TRACE") != nullptr;
    static uint32_t lines = 0;
    if (!enabled || lines >= 20000u)
        return;
    const uint64_t pic = g_ps2xMpegPicturesShown.load(std::memory_order_relaxed);
    if (pic < 20u || pic > 22u)
        return;
    ++lines;
    std::fprintf(stderr, "[GS] pic=%llu reg=0x%02x val=0x%016llx\n",
                 static_cast<unsigned long long>(pic), regAddr, static_cast<unsigned long long>(value));
}

'''
    anchor = "void GS::writeRegisterUnlocked(uint8_t regAddr, uint64_t value)\n{\n"
    assert t.count(anchor) == 1, "writeRegisterUnlocked anchor"
    t = t.replace(anchor, hook + anchor + "    ps2xGsTraceWrite(regAddr, value);\n", 1)
    gs.write_text(t)
    print("patched", gs)
