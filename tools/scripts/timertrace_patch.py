#!/usr/bin/env python3
"""PS2X_TIMER_TRACE=1: log the game's EE timer setup (mode/compare/count writes, first 16 per timer
register) to check gating and rates. Usage: timertrace_patch.py <PS2Recomp root>"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_memory.cpp"
s = p.read_text()
if "PS2X_TIMER_TRACE" in s:
    print("already patched", p); sys.exit(0)
old = """        EeTimer &timer = m_eeTimers[timerIndex];
        switch (timerOffset)
        {
        case kEeTimerCountOffset:"""
assert s.count(old) == 1
s = s.replace(old, """        EeTimer &timer = m_eeTimers[timerIndex];
        {
            static const bool s_trace = std::getenv("PS2X_TIMER_TRACE") != nullptr;
            static int s_logged[4][4] = {};
            const int reg = static_cast<int>((timerOffset >> 4) & 3u);
            if (s_trace && s_logged[timerIndex][reg] < 16)
            {
                ++s_logged[timerIndex][reg];
                static const char *const names[4] = {"COUNT", "MODE", "COMP", "HOLD"};
                std::fprintf(stderr, "[timer] T%zu %s <- 0x%x\\n", timerIndex, names[reg], value);
            }
        }
        switch (timerOffset)
        {
        case kEeTimerCountOffset:""", 1)
if "#include <cstdio>" not in s:
    s = "#include <cstdio>\n#include <cstdlib>\n" + s
p.write_text(s)
print("patched", p)
