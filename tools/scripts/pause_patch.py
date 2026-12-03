#!/usr/bin/env python3
"""Pause the game while the in-game settings panel is open.

g_ps2xPaused (set by the panel, tools/menu/ingame_menu.inc) is checked by the EE scheduler between guest slices.
While it is set the executor thread sleeps, so no EE code runs and, because the IOP and SPU2 are advanced from EE
cycles, nothing else in the guest runs either. On resume every scheduled host deadline (vblank, alarms) is moved
later by the time spent paused, so the game continues where it stopped instead of catching up. The host audio
callback outputs silence while paused and leaves the queued samples in place.
Usage: pause_patch.py <PS2Recomp root>   (after ingamemenu_patch.py)
"""
import sys
from pathlib import Path
root = Path(sys.argv[1])
def rep(text, old, new, what):
    if text.count(old) != 1:
        sys.exit(f"[pause] anchor not found/unique: {what}")
    return text.replace(old, new)

p = root / "ps2xRuntime/src/lib/Kernel/EeScheduler.cpp"
s = p.read_text()
if "g_ps2xPaused" not in s:
    a = '#include "runtime/ee_scheduler.h"\n'
    s = rep(s, a, a + "#include <chrono>\n#include <thread>\nstd::atomic<bool> g_ps2xPaused{false}; // set while the settings panel is open (pause_patch.py)\n", "include")
    a = ("    while (!m_stopRequested.load(std::memory_order_acquire))\n    {\n        processPendingEvents();\n")
    s = rep(s, a,
            "    while (!m_stopRequested.load(std::memory_order_acquire))\n    {\n"
            "        if (g_ps2xPaused.load(std::memory_order_relaxed))\n        {\n"
            "            const auto pauseStart = std::chrono::steady_clock::now();\n"
            "            while (g_ps2xPaused.load(std::memory_order_relaxed) && !m_stopRequested.load(std::memory_order_acquire))\n"
            "                std::this_thread::sleep_for(std::chrono::milliseconds(4));\n"
            "            const auto pausedFor = std::chrono::steady_clock::now() - pauseStart;\n"
            "            std::lock_guard<std::mutex> pauseLock(m_eventMutex);\n"
            "            for (ScheduledEvent &item : m_deadlines)\n"
            "                item.hostDeadline += pausedFor;\n"
            "        }\n"
            "        processPendingEvents();\n", "run loop")
    p.write_text(s)

q = root / "ps2xRuntime/src/lib/ps2_audio_stream.cpp"
t = q.read_text()
if "g_ps2xPaused" not in t:
    a = "        Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);\n        if (!ring)\n        {\n"
    t = rep(t, a, "        Spu2FrameRing *ring = g_activeRing.load(std::memory_order_acquire);\n        if (!ring || g_ps2xPaused.load(std::memory_order_relaxed))\n        {\n", "audio callback")
    a = "namespace\n{\n    constexpr unsigned int kSpu2SampleRate = 48000u;\n"
    t = rep(t, a, "extern std::atomic<bool> g_ps2xPaused; // EeScheduler.cpp (pause_patch.py)\n\n" + a, "audio decl")
    q.write_text(t)
print("[pause] EeScheduler.cpp, ps2_audio_stream.cpp patched")
