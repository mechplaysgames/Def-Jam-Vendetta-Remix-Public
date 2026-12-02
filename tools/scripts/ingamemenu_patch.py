#!/usr/bin/env python3
"""In-game settings menu (F1 or L3+R3): appends tools/menu/ingame_menu.inc to ps2_runtime.cpp and hooks it in.

Hooks: ps2xMenuUpdate() once per displayed frame, ps2xMenuDraw() over the game picture, quit from the panel,
and no pad / keyboard input for the game while the panel is open (PSPadBackend::readState).
Run again after editing ingame_menu.inc: the appended block is replaced.
Usage: ingamemenu_patch.py <PS2Recomp root>   (after fullscreen_patch.py, callprof_patch.py, spu2gauss_patch.py)
"""
import sys, re
from pathlib import Path
root = Path(sys.argv[1])
repo = Path(__file__).resolve().parents[2]
inc = (repo / "tools/menu/ingame_menu.inc").read_text()
p = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
def rep(text, old, new, what):
    if text.count(old) != 1:
        sys.exit(f"[ingamemenu] anchor not found/unique: {what}")
    return text.replace(old, new)
BLOCK = re.compile(r"\n// >>> in-game settings menu.*?// <<< in-game settings menu\n", re.S)
if "ps2xMenuUpdate();" not in s:
    a = '#include "runtime/gs/gs_gpu_renderer.h"\n'
    s = rep(s, a, a + "void ps2xMenuUpdate();\nvoid ps2xMenuDraw();\nbool ps2xMenuQuitRequested();\n", "renderer include")
    a = "        if (IsKeyPressed(KEY_F11))\n        {\n            ToggleBorderlessWindowed();\n            ClearWindowState(FLAG_WINDOW_TOPMOST);\n        }\n"
    s = rep(s, a, a + "        ps2xMenuUpdate();\n", "F11 block")
    a = "        ps2xCallProfPoll();\n"
    s = rep(s, a, "        ps2xMenuDraw();\n" + a, "prof poll")
    s = rep(s, "        if (WindowShouldClose())\n", "        if (WindowShouldClose() || ps2xMenuQuitRequested())\n", "window close")
s = BLOCK.sub("\n", s).rstrip("\n") + "\n\n" + inc
p.write_text(s)

q = root / "ps2xRuntime/src/lib/ps2_pad.cpp"
t = q.read_text()
if "ps2xMenuBlocksInput" not in t:
    a = "bool ps2xReadGlfwGamepad(uint16_t &pressedMask, float &lx, float &ly, float &rx, float &ry);\n"
    t = rep(t, a, a + "bool ps2xMenuBlocksInput(); // ps2_runtime.cpp: the settings panel is open\n", "pad decl")
    a = "    data[2] = static_cast<uint8_t>(btns & 0xFF);\n    data[3] = static_cast<uint8_t>(btns >> 8);\n    return true;\n"
    t = rep(t, a, "    if (ps2xMenuBlocksInput())\n    {\n        btns = 0xFFFFu;\n        data[4] = data[5] = data[6] = data[7] = kPadStickCenter;\n    }\n" + a, "pad result")
    q.write_text(t)
print("[ingamemenu] ps2_runtime.cpp, ps2_pad.cpp patched")
