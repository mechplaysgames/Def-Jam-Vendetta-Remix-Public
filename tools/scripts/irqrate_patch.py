#!/usr/bin/env python3
"""Perf line "[perf] irq/s": how often each EE interrupt source (INTC and DMAC causes) and kernel alarms
fire, to find a timer that runs too fast (the fight crowd animates too fast while frames are 60/s).
Usage: irqrate_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1]) / "ps2xRuntime"
sched = root / "src/lib/Kernel/EeScheduler.cpp"
rt = root / "src/lib/ps2_runtime.cpp"

s = sched.read_text()
if "g_ps2xIrqCounts" not in s:
    anchor = "void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)\n{\n    assertExecutor();\n"
    assert s.count(anchor) == 1, "dispatchIrq"
    s = s.replace(anchor, "std::atomic<uint64_t> g_ps2xIrqCounts[2][32];\nstd::atomic<uint64_t> g_ps2xAlarmCount{0};\n\n" + anchor +
                  "    if (cause < 32u)\n        g_ps2xIrqCounts[dmac ? 1 : 0][cause].fetch_add(1u, std::memory_order_relaxed);\n", 1)
    old = """        const EeAlarm alarm = it->second;
        m_alarms.erase(it);"""
    assert s.count(old) == 1, "alarm"
    s = s.replace(old, old + "\n        g_ps2xAlarmCount.fetch_add(1u, std::memory_order_relaxed);", 1)
    if "#include <atomic>" not in s:
        s = "#include <atomic>\n" + s
    sched.write_text(s)
    print("patched", sched)
else:
    print("already patched", sched)

r = rt.read_text()
if "g_ps2xIrqCounts" not in r:
    old = """                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n","""
    assert r.count(old) == 1, "perf anchor"
    r = r.replace(old, """                    {
                        extern std::atomic<uint64_t> g_ps2xIrqCounts[2][32];
                        extern std::atomic<uint64_t> g_ps2xAlarmCount;
                        static uint64_t s_lastIrq[2][32] = {};
                        static uint64_t s_lastAlarm = 0u;
                        std::string line;
                        for (int k = 0; k < 2; ++k)
                            for (int c = 0; c < 32; ++c)
                            {
                                const uint64_t n = g_ps2xIrqCounts[k][c].load();
                                if (n != s_lastIrq[k][c])
                                {
                                    char item[48];
                                    std::snprintf(item, sizeof(item), " %s%d=%.1f", k ? "dmac" : "intc", c,
                                                  static_cast<double>(n - s_lastIrq[k][c]) / elapsed);
                                    line += item;
                                }
                                s_lastIrq[k][c] = n;
                            }
                        const uint64_t alarms = g_ps2xAlarmCount.load();
                        static uint64_t s_lastEeCycle = 0u;
                        const uint64_t eeCycle = rt->eeScheduler().eeCycleNow();
                        std::fprintf(stderr, "[perf] irq/s%s alarms=%.1f ee_Mcycles/s=%.1f (PS2: 294.9)\\n", line.c_str(),
                                     static_cast<double>(alarms - s_lastAlarm) / elapsed,
                                     static_cast<double>(eeCycle - s_lastEeCycle) / elapsed / 1e6);
                        s_lastEeCycle = eeCycle;
                        s_lastAlarm = alarms;
                    }
""" + old, 1)
    rt.write_text(r)
    print("patched", rt)
else:
    print("already patched", rt)
