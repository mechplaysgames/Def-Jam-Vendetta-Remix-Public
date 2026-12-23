#!/usr/bin/env python3
"""Faster unattended testing without a graphics card (never on in normal play).

PS2X_TEST_DRAW_EVERY=<n>: the CPU renderer only draws the first 3 of every n vertical blanks, enough for a whole picture,
and leaves the last picture up for the rest. Picture data is still taken in, so nothing goes missing. The test player
(PS2X_TEST_BOT) also plays then: it waits for the fight on screen, which only the GPU renderer reports, so here the
health bars tell it instead.

Usage: fasttest_patch.py <PS2Recomp root>
"""
import sys

EDITS = {
    'ps2xRuntime/src/lib/Kernel/EeScheduler.cpp': [('''        {
            extern std::atomic<int> g_ps2xGsCaptureVblanks;
''', '''        {
            extern std::atomic<uint32_t> g_ps2xTestVblanks; // gs_cpu_backend.cpp (fasttest_patch.py)
            g_ps2xTestVblanks.fetch_add(1u, std::memory_order_relaxed);
        }
        {
            extern std::atomic<int> g_ps2xGsCaptureVblanks;
''')],
    'ps2xRuntime/src/lib/gs/gs_cpu_backend.cpp': [('''void GSCpuBackend::Submit(const GSPrimitiveBatch &batch)
{
''', '''std::atomic<uint32_t> g_ps2xTestVblanks{0};
extern std::atomic<bool> g_ps2xInFight; // only in fights: menus and movies draw some things only once

void GSCpuBackend::Submit(const GSPrimitiveBatch &batch)
{
    {
        // PS2X_TEST_DRAW_EVERY: draw 3 of every n vertical blanks (fasttest_patch.py)
        static const uint32_t s_every = [] { const char *v = std::getenv("PS2X_TEST_DRAW_EVERY"); return v ? static_cast<uint32_t>(std::atoi(v)) : 0u; }();
        if (s_every > 3u && g_ps2xInFight.load(std::memory_order_relaxed) && g_ps2xTestVblanks.load(std::memory_order_relaxed) % s_every >= 3u)
            return;
    }
''')],
    'ps2xRuntime/src/lib/ps2_runtime.cpp': [('''        const bool fightCheats = (cheats & (2 | 4 | 32)) != 0;

        if (!a.inFight)
''', '''        const bool fightCheats = (cheats & (2 | 4 | 32)) != 0;
        static const bool s_fastTest = std::getenv("PS2X_TEST_DRAW_EVERY") != nullptr; // fasttest_patch.py
        if (s_fastTest)
            g_ps2xInFight.store(a.inFight && valid && !paused, std::memory_order_relaxed);

        if (!a.inFight)
''')],
}
for rel, edits in EDITS.items():
    p = sys.argv[1] + '/' + rel
    s = open(p).read()
    if 'fasttest_patch.py' in s:
        print('already patched', rel)
        continue
    for old, new in edits:
        if s.count(old) != 1:
            sys.exit(f'{rel}: expected this once, found it {s.count(old)} times:\n{old}')
        s = s.replace(old, new)
    open(p, 'w').write(s)
    print('patched', rel)
