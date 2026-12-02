#!/usr/bin/env python3
"""Experiment knob: PS2X_T<n>_SCALE=<factor> runs EE timer n at factor x its real clock, to see which timer
the fight crowd animation follows. Also logs the first 20 COUNT reads of each timer separately.
Usage: timerscale_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
mem = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_memory.cpp"
s = mem.read_text()
if "PS2X_T%zu_SCALE" not in s:
    old = "    inline bool decodeEeTimerRegister(uint32_t address, size_t &timerIndex, uint32_t &offset)\n"
    assert s.count(old) == 1
    s = s.replace(old, """    inline uint64_t eeTimerClockHz(size_t index, uint32_t mode)
    {
        static const std::array<double, 4> s_scale = []()
        {
            std::array<double, 4> scale{1.0, 1.0, 1.0, 1.0};
            for (size_t i = 0; i < 4; ++i)
            {
                char name[32];
                std::snprintf(name, sizeof(name), "PS2X_T%zu_SCALE", i);
                if (const char *v = std::getenv(name))
                    scale[i] = std::max(0.01, std::atof(v));
            }
            return scale;
        }();
        return std::max<uint64_t>(1u, static_cast<uint64_t>(static_cast<double>(kEeTimerClockHz[mode & kEeTimerModeClksMask]) * s_scale[index]));
    }

""" + old, 1)
    n = s.count("kEeTimerClockHz[timer.mode & kEeTimerModeClksMask]")
    assert n == 2, n
    s = s.replace("const uint64_t clockHz = kEeTimerClockHz[timer.mode & kEeTimerModeClksMask];\n        const uint64_t wholeSeconds",
                  "const uint64_t clockHz = eeTimerClockHz(index, timer.mode);\n        const uint64_t wholeSeconds", 1)
    assert s.count("kEeTimerClockHz[timer.mode & kEeTimerModeClksMask]") == 1
    # second use is in cyclesUntilNextEeTimerInterrupt, which loops "for (const EeTimer &timer : m_eeTimers)"
    old = "    for (const EeTimer &timer : m_eeTimers)\n"
    assert s.count(old) == 1
    s = s.replace(old, "    for (size_t timerIdx = 0; timerIdx < m_eeTimers.size(); ++timerIdx)\n", 1)
    s = s.replace("        const uint64_t clockHz = kEeTimerClockHz[timer.mode & kEeTimerModeClksMask];",
                  "        const uint64_t clockHz = eeTimerClockHz(timerIdx, timer.mode);", 1)
    # the loop body needs `timer`
    i = s.index("    for (size_t timerIdx = 0; timerIdx < m_eeTimers.size(); ++timerIdx)\n")
    j = s.index("{", i)
    s = s[:j + 1] + "\n        const EeTimer &timer = m_eeTimers[timerIdx];" + s[j + 1:]
    s = s.replace("""            static int s_logged = 0;
            if (timerIndex < 2u && s_logged < 40)
            {
                ++s_logged;""", """            static int s_logged[4] = {};
            if (s_logged[timerIndex] < 20)
            {
                ++s_logged[timerIndex];""", 1)
    for inc in ("#include <array>\n", "#include <cstdlib>\n", "#include <cstdio>\n", "#include <algorithm>\n"):
        if inc not in s:
            s = inc + s
    mem.write_text(s); print("patched", mem)
