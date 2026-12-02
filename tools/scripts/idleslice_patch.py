#!/usr/bin/env python3
"""Run the IOP in small slices while the EE is idle.
When every EE thread was waiting, the scheduler slept until the next EE deadline (vblank, timer) and only then
ran the IOP for the whole gap. IOP interrupts that wake EE threads (the sound driver's 94 Hz tick) arrived up
to a frame late, so the EE sound thread missed AutoDMA buffer refills and music chunks repeated (crackle).
The idle wait is now cut into 0.25 ms slices. PS2X_IDLE_SLICE_US=<n> changes it (0 = old behaviour).
Usage: idleslice_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/EeScheduler.cpp"
s = p.read_text()
if "PS2X_IDLE_SLICE_US" not in s:
    old = """    const bool signaled = m_eventCv.wait_until(lock, hostDeadline, [this]()"""
    assert s.count(old) == 1
    s = s.replace(old, """    {
        static const uint64_t s_sliceCycles = []()
        {
            const char *v = std::getenv("PS2X_IDLE_SLICE_US");
            const long us = v ? std::strtol(v, nullptr, 10) : 250;
            return us <= 0 ? 0ull : static_cast<uint64_t>(us) * kEeClockHz / 1000000ull;
        }();
        const uint64_t remainingCycles = deadlineCycle > m_eeCycle ? deadlineCycle - m_eeCycle : 0u;
        if (s_sliceCycles != 0u && remainingCycles > s_sliceCycles)
        {
            hostDeadline -= eeCyclesToHostDuration(remainingCycles - s_sliceCycles);
            deadlineCycle = m_eeCycle + s_sliceCycles;
        }
    }
""" + old, 1)
    if "#include <cstdlib>" not in s:
        s = "#include <cstdlib>\n" + s
    p.write_text(s)
    print("patched", p)
else:
    print("already patched", p)
