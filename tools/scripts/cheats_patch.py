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

  16 Training numbers: the fighters' health, recovery cap and momentum, published for the menu's overlay.
  32 Player 2 infinite health: the right fighter's health and cap kept at the maximum (for practice).

The fight values are only written while a block holds a fighter (a maximum health of 50..1000).
Usage: cheats_patch.py <PS2Recomp root>   (after skipintro_patch.py)
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
import re
FN = "        void applyCheats(uint8_t *rdram)\n"
MARK = "        // The in-game menu's cheats (cheats_patch.py"
CALL = "                    applyCheats(runtime ? runtime->memory().getRDRAM() : nullptr);\n"
if FN in s and "cheats v5" not in s:
    # an older version: take out its function (its comment up to the function that follows it)
    a = s.index(MARK)
    b = s.index("\n        }\n", s.index(FN)) + len("\n        }\n")
    while s[b] == "\n":
        b += 1
    s = s[:a] + s[b:]
# the declarations (both, once)
s = re.sub(r"std::atomic<int> g_ps2xCheats\{0\};[^\n]*\n", "", s)
s = re.sub(r"std::atomic<float> g_ps2xTraining\[8\];[^\n]*\n", "", s)
s = re.sub(r"std::atomic<int> g_ps2xFight\[\d+\];[^\n]*\n", "", s)
anchor = "namespace ps2_stubs\n{"
assert s.count(anchor) == 1
s = s.replace(anchor, '''std::atomic<int> g_ps2xCheats{0}; // the in-game menu's Cheats page (cheats_patch.py): 1 unlock all, 2 health, 4 momentum, 8 story select, 16 training numbers, 32 player 2 health
std::atomic<float> g_ps2xTraining[8]; // training overlay: player 1 health, maximum, cap, momentum, then the same for player 2
std::atomic<int> g_ps2xFight[6]; // achievements and stats: player 1 fighter, player 2 fighter, match type (2 Story), player 1 Blazin' state (2 on), player 1 and player 2 pinning (8)
''' + anchor, 1)
if FN not in s:
    old = '''        void applyScriptState(PadInputState &state)
        {
'''
    assert s.count(old) == 1
    s = s.replace(old, '''        // The in-game menu's cheats (cheats_patch.py, cheats v5), written into the game's memory once a frame, and the
        // fighters' numbers, published every frame for the training overlay and the achievements. HUD blocks: player 1 at 0x2301B0, player 2 at 0x230E88;
        // +0 health, +4 maximum, +8 the cap health recovers to, +0x10 momentum (0..100); floats.
        void applyCheats(uint8_t *rdram)
        {
            const int on = g_ps2xCheats.load(std::memory_order_relaxed);
            if (!rdram)
                return;
            float p1[5], p2[5];
            std::memcpy(p1, rdram + 0x2301B0u, sizeof(p1));
            std::memcpy(p2, rdram + 0x230E88u, sizeof(p2));
            const bool f1 = p1[1] >= 50.0f && p1[1] <= 1000.0f;
            const bool f2 = p2[1] >= 50.0f && p2[1] <= 1000.0f;
            if (f1 && (on & 2))
            {
                std::memcpy(rdram + 0x2301B0u, &p1[1], 4u); // health
                std::memcpy(rdram + 0x2301B8u, &p1[1], 4u); // the cap it recovers to
            }
            if (f1 && (on & 4))
            {
                const float full = 100.0f;
                std::memcpy(rdram + 0x2301C0u, &full, 4u);
            }
            if (f2 && (on & 32))
            {
                std::memcpy(rdram + 0x230E88u, &p2[1], 4u);
                std::memcpy(rdram + 0x230E90u, &p2[1], 4u);
            }
            {
                // what the game has after the cheats above (read again), for the overlay and the achievements
                std::memcpy(p1, rdram + 0x2301B0u, sizeof(p1));
                std::memcpy(p2, rdram + 0x230E88u, sizeof(p2));
                const float values[8] = {p1[0], p1[1], p1[2], p1[4], p2[0], p2[1], p2[2], p2[4]};
                for (int i = 0; i < 8; ++i)
                    g_ps2xTraining[i].store(values[i], std::memory_order_relaxed);
                // the fighters (0x236208 player 1, 0x23620C player 2: index into the name table at 0x27E100), the match
                // type (0x2361C8: 2 Story, 1 Battle), and player 1's Blazin' state (HUD block +0x21B: 1 full bar, 6
                // starting, 2 Blazin', 0 otherwise)
                int32_t ids[2] = {0, 0}, type = 0;
                std::memcpy(ids, rdram + 0x236208u, sizeof(ids));
                std::memcpy(&type, rdram + 0x2361C8u, sizeof(type));
                g_ps2xFight[0].store(ids[0], std::memory_order_relaxed);
                g_ps2xFight[1].store(ids[1], std::memory_order_relaxed);
                g_ps2xFight[2].store(type, std::memory_order_relaxed);
                g_ps2xFight[3].store(rdram[0x2303CBu], std::memory_order_relaxed);
                // each side's state byte (HUD block +0x209): 8 while that fighter is pinning the other
                g_ps2xFight[4].store(rdram[0x2303B9u], std::memory_order_relaxed);
                g_ps2xFight[5].store(rdram[0x231091u], std::memory_order_relaxed);
            }
        }

''' + old, 1)
if CALL not in s:
    old = "                    applySkipIntro(state);\n"
    assert s.count(old) == 1
    s = s.replace(old, CALL + old, 1)
if True:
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
