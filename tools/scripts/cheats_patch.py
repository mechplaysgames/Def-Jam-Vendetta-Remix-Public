#!/usr/bin/env python3
"""Cheats from the in-game menu's Cheats page: written into the game's memory on the game thread, at every read of
the first pad (about once a frame), from switches the menu sets (g_ps2xCheats, a bit mask).

  1  Unlock everything: unlockall_patch.py's code in ps2_runtime.cpp (fighters, stages and gallery pictures of the
     profile in use) runs while this bit is set; PS2X_UNLOCK_ALL (the launcher's "Unlock everything") sets it at
     start. A profile the game saves while it is on keeps the unlocks.
  2  Infinite health (player 1): the left fighter's health and the cap it recovers to (HUD block at 0x2301B0:
     +0 health, +4 maximum, +8 cap; floats) kept at the maximum.
  4  Full momentum (player 1): the left fighter's momentum (0x2301C0, 0..100) kept at 100, so Blazin' is ready.
  8  Story scene select: the game's debug Story mode, read by the generated code itself (storyselect_patch.py,
     run by rebuild_game.sh after each recompile), not written into memory here.

The fight values are only written while that block holds a fighter (a maximum health of 50..1000).
Usage: cheats_patch.py <PS2Recomp root>   (after skipintro_patch.py)
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "applyCheats" not in s:
    anchor = "namespace ps2_stubs\n{"
    assert s.count(anchor) == 1
    s = s.replace(anchor, '''std::atomic<int> g_ps2xCheats{0}; // the in-game menu's Cheats page (cheats_patch.py): 1 unlock all, 2 health, 4 momentum, 8 story select
''' + anchor, 1)
    old = '''        void applyScriptState(PadInputState &state)
        {
'''
    assert s.count(old) == 1
    s = s.replace(old, '''        // The in-game menu's cheats (cheats_patch.py), written into the game's memory once a frame.
        void applyCheats(uint8_t *rdram)
        {
            static int s_last = 0;
            const int on = g_ps2xCheats.load(std::memory_order_relaxed);
            if (!rdram || (on == 0 && s_last == 0))
                return;
            float max = 0.0f;
            std::memcpy(&max, rdram + 0x2301B4u, 4u);
            if (max >= 50.0f && max <= 1000.0f)
            {
                if (on & 2)
                {
                    std::memcpy(rdram + 0x2301B0u, &max, 4u); // health
                    std::memcpy(rdram + 0x2301B8u, &max, 4u); // the cap it recovers to
                }
                if (on & 4)
                {
                    const float full = 100.0f;
                    std::memcpy(rdram + 0x2301C0u, &full, 4u);
                }
            }
            s_last = on;
        }

''' + old, 1)
    old = '''                    applySkipIntro(state);
'''
    assert s.count(old) == 1
    s = s.replace(old, '''                    applyCheats(runtime ? runtime->memory().getRDRAM() : nullptr);
''' + old, 1)
    if "#include <cstring>" not in s:
        s = s.replace("#include <cstdio>\n", "#include <cstdio>\n#include <cstring>\n", 1)
    pad.write_text(s)
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = rt.read_text()
if "g_ps2xCheats" not in s.split("// >>> in-game settings menu")[0]:
    old = "            if (s_unlockAll && GetTime() >= s_unlockNext)\n"
    assert s.count(old) == 1, "unlockall_patch.py first"
    s = s.replace(old, """            static bool s_unlockInit = false;
            if (!s_unlockInit)
            {
                s_unlockInit = true;
                if (s_unlockAll)
                    g_ps2xCheats.fetch_or(1, std::memory_order_relaxed); // the in-game Cheats page shows it, and can switch it off
            }
            if ((g_ps2xCheats.load(std::memory_order_relaxed) & 1) && GetTime() >= s_unlockNext)
""", 1)
    anchor = "#include <atomic>\n"
    assert s.count(anchor) >= 1
    s = s.replace(anchor, anchor + "extern std::atomic<int> g_ps2xCheats; // Pad.cpp (cheats_patch.py)\n", 1)
    rt.write_text(s)
print("cheats_patch: ok")
