#!/usr/bin/env python3
"""PS2X_PERF_LOG: also report the share of wall time spent in the VU1 interpreter
(MSCAL/MSCNT callbacks) and the number of VU1 cycles run.
Usage: vu1time_patch.py <PS2Recomp root>"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "g_ps2xVu1Nanos" in s:
    print("already patched", p)
    sys.exit(0)

decl = "std::atomic<uint64_t> g_ps2xVu1Nanos{0};\nstd::atomic<uint64_t> g_ps2xVu1Calls{0};\n"
last_inc = s.rfind("\n#include")
eol = s.find("\n", last_inc + 1)
s = s[:eol + 1] + "\n" + decl + s[eol + 1:]

for call in ("m_vu1.execute(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,", "m_vu1.resume(m_memory.getVU1Code(), PS2_VU1_CODE_SIZE,"):
    i = s.find(call)
    assert i >= 0, call
    line_start = s.rfind("\n", 0, i) + 1
    indent = s[line_start:i]
    end = s.find(";", i) + 1
    stmt = s[line_start:end]
    timed = (f"{indent}const auto vu1Start = std::chrono::steady_clock::now();\n"
             f"{stmt}\n"
             f"{indent}g_ps2xVu1Nanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - vu1Start).count()), std::memory_order_relaxed);\n"
             f"{indent}g_ps2xVu1Calls.fetch_add(1u, std::memory_order_relaxed);")
    s = s[:line_start] + timed + s[end:]

old = ("                s_lastReport = now;\n"
       "                s_lastTick = currentTick;\n")
assert s.count(old) == 1
s = s.replace(old,
       "                {\n"
       "                    static uint64_t s_lastVuNs = 0u, s_lastVuCalls = 0u;\n"
       "                    const uint64_t vuNs = g_ps2xVu1Nanos.load(), vuCalls = g_ps2xVu1Calls.load();\n"
       "                    std::fprintf(stderr, \"[perf] vu1 time=%.1f%% calls/s=%.0f\\n\",\n"
       "                                 100.0 * static_cast<double>(vuNs - s_lastVuNs) / (elapsed * 1e9),\n"
       "                                 static_cast<double>(vuCalls - s_lastVuCalls) / elapsed);\n"
       "                    s_lastVuNs = vuNs;\n"
       "                    s_lastVuCalls = vuCalls;\n"
       "                }\n" + old, 1)
p.write_text(s)
print("patched", p)
