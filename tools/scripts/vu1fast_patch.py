#!/usr/bin/env python3
"""VU1 speed-up, part 2: skip the extended-precision FMAC recomputation.

For every FMAC lane the interpreter recomputed the result in long double (x87)
to emulate the PS2's exact rounding/overflow flags. The float operation already
runs with round-toward-zero, so the fast path only clamps Inf/NaN/denormals and
derives the flags from the float result. PS2X_VU1_ACCURATE=1 restores the exact path.
Also adds VU1 cycles/s to the PS2X_PERF_LOG line.
Run after vu1cache_patch.py.  Usage: vu1fast_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

c = core.read_text()
if "PS2X_VU1_ACCURATE" not in c:
    old = ("        long double exactResult = 0.0L;\n"
           "        if (calculateFmacExactResult(component, exactResult))\n")
    assert c.count(old) == 1, "exact path"
    c = c.replace(old,
        "        static const bool s_accurate = std::getenv(\"PS2X_VU1_ACCURATE\") != nullptr;\n"
        "        long double exactResult = 0.0L;\n"
        "        if (s_accurate && calculateFmacExactResult(component, exactResult))\n", 1)
    if "#include <cstdlib>" not in c:
        c = "#include <cstdlib>\n" + c
    core.write_text(c)
    print("patched", core)

r = rt.read_text()
if "g_ps2xVu1Cycles" not in r:
    r = r.replace("std::atomic<uint64_t> g_ps2xVu1Calls{0};\n",
                  "std::atomic<uint64_t> g_ps2xVu1Calls{0};\nstd::atomic<uint64_t> g_ps2xVu1Cycles{0};\n", 1)
    for call in ("m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,", "m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,"):
        i = r.find(call)
        assert i >= 0
        ls = r.rfind("\n", 0, i) + 1
        indent = r[ls:i]
        r = r[:ls] + f"{indent}const uint64_t vu1CyclesBefore = m_vu1.state().cycles;\n" + r[ls:]
        j = r.find("g_ps2xVu1Calls.fetch_add(1u, std::memory_order_relaxed);", i)
        assert j >= 0
        r = r[:j] + "g_ps2xVu1Cycles.fetch_add(m_vu1.state().cycles - vu1CyclesBefore, std::memory_order_relaxed);\n" + indent + r[j:]
    old = '                    std::fprintf(stderr, "[perf] vu1 time=%.1f%% calls/s=%.0f\\n",\n'
    assert r.count(old) == 1
    r = r.replace(old,
        '                    static uint64_t s_lastVuCycles = 0u;\n'
        '                    const uint64_t vuCycles = g_ps2xVu1Cycles.load();\n'
        '                    std::fprintf(stderr, "[perf] vu1 Mcycles/s=%.2f\\n", static_cast<double>(vuCycles - s_lastVuCycles) / elapsed / 1e6);\n'
        '                    s_lastVuCycles = vuCycles;\n' + old, 1)
    rt.write_text(r)
    print("patched", rt)

# time spent handing XGKICK packets to the GS (counted inside VU1 time)
c = core.read_text()
if "g_ps2xXgkickNanos" not in c:
    old = ("    if (m_activeMemory)\n"
           "        m_activeMemory->submitGifPacket(GifPathId::Path1, m_xgkick.packet.data(), m_xgkick.totalBytes);\n"
           "    else if (m_activeGs)\n"
           "        m_activeGs->processGIFPacket(m_xgkick.packet.data(), m_xgkick.totalBytes);\n"
           "    m_xgkick.active = false;")
    assert c.count(old) == 1, "finishXgkick"
    c = c.replace(old, "    const auto xgkickStart = std::chrono::steady_clock::now();\n" + old +
        "\n    {\n        extern std::atomic<uint64_t> g_ps2xXgkickNanos;\n"
        "        g_ps2xXgkickNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>("
        "std::chrono::steady_clock::now() - xgkickStart).count()), std::memory_order_relaxed);\n    }", 1)
    c = c.replace("std::atomic<uint64_t> g_ps2xVu1CacheRebuilds{0};\n",
                  "std::atomic<uint64_t> g_ps2xVu1CacheRebuilds{0};\nstd::atomic<uint64_t> g_ps2xXgkickNanos{0};\n", 1)
    if "#include <chrono>" not in c:
        c = "#include <chrono>\n" + c
    core.write_text(c)
    print("patched (xgkick timing)", core)

r = rt.read_text()
if "g_ps2xXgkickNanos" not in r:
    old = '                    std::fprintf(stderr, "[perf] vu1 Mcycles/s=%.2f\\n", static_cast<double>(vuCycles - s_lastVuCycles) / elapsed / 1e6);\n'
    assert r.count(old) == 1
    r = r.replace(old,
        '                    extern std::atomic<uint64_t> g_ps2xXgkickNanos;\n'
        '                    static uint64_t s_lastXg = 0u;\n'
        '                    const uint64_t xg = g_ps2xXgkickNanos.load();\n'
        '                    std::fprintf(stderr, "[perf] vu1 Mcycles/s=%.2f xgkick(GS packet) time=%.1f%%\\n", '
        'static_cast<double>(vuCycles - s_lastVuCycles) / elapsed / 1e6, 100.0 * static_cast<double>(xg - s_lastXg) / (elapsed * 1e9));\n'
        '                    s_lastXg = xg;\n', 1)
    rt.write_text(r)
    print("patched (xgkick perf)", rt)
