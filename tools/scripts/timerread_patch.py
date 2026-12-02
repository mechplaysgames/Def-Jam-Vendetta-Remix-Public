#!/usr/bin/env python3
"""Perf line "[perf] timer reads/s": how often the game reads each EE timer register (T0-T3 COUNT/MODE),
to find which clock the fight crowd animation is timed with.
Usage: timerread_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
root = Path(sys.argv[1]) / "ps2xRuntime"
mem = root / "src/lib/ps2_memory.cpp"
rt = root / "src/lib/ps2_runtime.cpp"
s = mem.read_text()
if "g_ps2xTimerReads" not in s:
    old = """uint32_t PS2Memory::readIORegister(uint32_t address)
{
    size_t timerIndex = 0u;
    uint32_t timerOffset = 0u;
    if (decodeEeTimerRegister(address, timerIndex, timerOffset))
    {
"""
    assert s.count(old) == 1
    s = s.replace(old, "std::atomic<uint64_t> g_ps2xTimerReads[4][4];\n" + old +
                  "        g_ps2xTimerReads[timerIndex][(timerOffset >> 4) & 3u].fetch_add(1u, std::memory_order_relaxed);\n", 1)
    if "#include <atomic>" not in s:
        s = "#include <atomic>\n" + s
    mem.write_text(s); print("patched", mem)
r = rt.read_text()
if "g_ps2xTimerReads" not in r:
    old = """                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n","""
    assert r.count(old) == 1
    r = r.replace(old, """                    {
                        extern std::atomic<uint64_t> g_ps2xTimerReads[4][4];
                        static uint64_t s_last[4][4] = {};
                        static const char *kReg[4] = {"count", "mode", "comp", "hold"};
                        std::string line;
                        for (int t = 0; t < 4; ++t)
                            for (int k = 0; k < 4; ++k)
                            {
                                const uint64_t n = g_ps2xTimerReads[t][k].load();
                                if (n != s_last[t][k])
                                {
                                    char item[48];
                                    std::snprintf(item, sizeof(item), " T%d.%s=%.1f", t, kReg[k], static_cast<double>(n - s_last[t][k]) / elapsed);
                                    line += item;
                                }
                                s_last[t][k] = n;
                            }
                        std::fprintf(stderr, "[perf] timer reads/s%s\\n", line.c_str());
                    }
""" + old, 1)
    rt.write_text(r); print("patched", rt)
