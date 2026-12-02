#!/usr/bin/env python3
"""F2 = capture the GS: dumps GS local memory to gs_vram.bin and logs every GS
register write of the next ~3 VBlanks to gs_capture.txt (both in the working dir).
Used to debug screens that draw wrong (e.g. the garbled small font).
Usage: gscapture_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
gs = root / "ps2xRuntime/src/lib/gs/gs_frontend.cpp"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
sched = root / "ps2xRuntime/src/lib/Kernel/EeScheduler.cpp"

t = gs.read_text()
if "g_ps2xGsCaptureVblanks" not in t:
    anchor = "void GS::writeRegisterUnlocked(uint8_t regAddr, uint64_t value)\n{\n"
    assert t.count(anchor) == 1
    helper = r'''
std::atomic<int> g_ps2xGsCaptureVblanks{0};
std::atomic<bool> g_ps2xGsCaptureDumpPending{false};
static void ps2xGsCaptureWrite(uint8_t regAddr, uint64_t value)
{
    static FILE *out = nullptr;
    static uint64_t n = 0;
    if (g_ps2xGsCaptureVblanks.load(std::memory_order_relaxed) <= 0)
    {
        if (out)
        {
            std::fclose(out);
            out = nullptr;
            std::fprintf(stderr, "[gs-capture] wrote %llu register writes to gs_capture.txt\n",
                         static_cast<unsigned long long>(n));
        }
        return;
    }
    if (!out)
    {
        out = std::fopen("gs_capture.txt", "w");
        n = 0;
        if (!out)
            return;
    }
    ++n;
    std::fprintf(out, "%02x %016llx\n", regAddr, static_cast<unsigned long long>(value));
}

'''
    t = t.replace(anchor, helper + anchor +
        "    ps2xGsCaptureWrite(regAddr, value);\n"
        "    if (g_ps2xGsCaptureDumpPending.exchange(false) && m_localMemoryStorage)\n"
        "    {\n"
        "        if (FILE *f = std::fopen(\"gs_vram.bin\", \"wb\"))\n"
        "        {\n"
        "            std::fwrite(m_localMemoryStorage, 1, m_localMemorySize, f);\n"
        "            std::fclose(f);\n"
        "            std::fprintf(stderr, \"[gs-capture] wrote gs_vram.bin (%u bytes)\\n\", m_localMemorySize);\n"
        "        }\n"
        "    }\n", 1)
    gs.write_text(t)
    print("patched", gs)

t = gs.read_text()
if "ps2xGsCaptureWrite(0xFE" not in t:
    a = "void GS::writeRegisterPacked(uint8_t regDesc, uint64_t lo, uint64_t hi)\n{\n"
    assert t.count(a) == 1
    t = t.replace(a, "static void ps2xGsCaptureWrite(uint8_t regAddr, uint64_t value);\n" + a +
        "    ps2xGsCaptureWrite(0xFE, (static_cast<uint64_t>(regDesc) << 56) | (lo & 0x00FFFFFFFFFFFFFFull));\n", 1)
    a = "void GS::processImageData(const uint8_t *data, uint32_t sizeBytes)\n{\n"
    assert t.count(a) == 1
    t = t.replace(a, a + "    if (data && sizeBytes)\n    {\n        uint64_t first = 0;\n"
        "        std::memcpy(&first, data, std::min<uint32_t>(8u, sizeBytes));\n"
        "        ps2xGsCaptureWrite(0xFF, (static_cast<uint64_t>(sizeBytes) << 32) | (first & 0xFFFFFFFFull));\n    }\n"
        "    for (uint32_t i = 0; data && i + 8u <= sizeBytes && sizeBytes <= 1024u; i += 8u)\n    {\n"
        "        uint64_t w = 0;\n        std::memcpy(&w, data + i, 8);\n        ps2xGsCaptureWrite(0xFD, w);\n    }\n", 1)
    gs.write_text(t)
    print("patched (packed/image capture)", gs)

t = gs.read_text()
if "gs_vram_end.bin" not in t:
    t = t.replace("std::atomic<bool> g_ps2xGsCaptureDumpPending{false};\n",
                  "std::atomic<bool> g_ps2xGsCaptureDumpPending{false};\nstatic std::atomic<bool> g_ps2xGsCaptureEndDumpPending{false};\n", 1)
    old = ('            std::fprintf(stderr, "[gs-capture] wrote %llu register writes to gs_capture.txt\\n",\n'
           '                         static_cast<unsigned long long>(n));\n')
    assert t.count(old) == 1
    t = t.replace(old, old + "            g_ps2xGsCaptureEndDumpPending.store(true);\n", 1)
    old = "    if (g_ps2xGsCaptureDumpPending.exchange(false) && m_localMemoryStorage)\n    {\n"
    assert t.count(old) == 1
    t = t.replace(old,
        "    if (g_ps2xGsCaptureEndDumpPending.exchange(false) && m_localMemoryStorage && m_backend)\n"
        "    {\n"
        "        m_backend->Sync(GSSyncReason::DebugReadback);\n"
        "        if (FILE *f = std::fopen(\"gs_vram_end.bin\", \"wb\"))\n"
        "        {\n"
        "            std::fwrite(m_localMemoryStorage, 1, m_localMemorySize, f);\n"
        "            std::fclose(f);\n"
        "            std::fprintf(stderr, \"[gs-capture] wrote gs_vram_end.bin\\n\");\n"
        "        }\n"
        "    }\n" + old + "        if (m_backend)\n            m_backend->Sync(GSSyncReason::DebugReadback);\n", 1)
    gs.write_text(t)
    print("patched (end-of-capture VRAM dump)", gs)

r = rt.read_text()
if "g_ps2xGsCaptureVblanks" not in r:
    old = "        BeginDrawing();\n        ClearBackground(BLACK);\n"
    assert r.count(old) == 1, "BeginDrawing site"
    r = r.replace(old,
        "        if (IsKeyPressed(KEY_F2))\n"
        "        {\n"
        "            extern std::atomic<int> g_ps2xGsCaptureVblanks;\n"
        "            extern std::atomic<bool> g_ps2xGsCaptureDumpPending;\n"
        "            g_ps2xGsCaptureDumpPending.store(true);\n"
        "            g_ps2xGsCaptureVblanks.store(3);\n"
        "            std::fprintf(stderr, \"[gs-capture] F2: capturing GS\\n\");\n"
        "        }\n" + old, 1)
    rt.write_text(r)
    print("patched", rt)

e = sched.read_text()
if "g_ps2xGsCaptureVblanks" not in e:
    old = "        ps2xMpegVBlank(&m_runtime);\n"
    assert e.count(old) == 1
    e = e.replace(old, old +
        "        {\n"
        "            extern std::atomic<int> g_ps2xGsCaptureVblanks;\n"
        "            if (g_ps2xGsCaptureVblanks.load() > 0)\n"
        "                g_ps2xGsCaptureVblanks.fetch_sub(1);\n"
        "        }\n", 1)
    sched.write_text(e)
    print("patched", sched)
