#!/usr/bin/env python3
"""PS2X_FULLSCREEN=1 starts the game in borderless fullscreen; F11 toggles it.
raylib marks a borderless window always-on-top, which kept it over every other window (Alt+Tab seemed
dead); the flag is cleared again.
Usage: fullscreen_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "PS2X_FULLSCREEN" in s:
    print("already patched", p); sys.exit(0)
old = "#endif\n        SetTargetFPS(60);\n"
assert s.count(old) == 1
s = s.replace(old, old + """        if (const char *fs = std::getenv("PS2X_FULLSCREEN"); fs && fs[0] != '\\0' && fs[0] != '0')
        {
            ToggleBorderlessWindowed();
            ClearWindowState(FLAG_WINDOW_TOPMOST); // raylib makes borderless windows always-on-top
        }
""", 1)
old = "        if (IsKeyPressed(KEY_F3))\n            ps2xGpuToggleView();\n"
assert s.count(old) == 1
s = s.replace(old, old + "        if (IsKeyPressed(KEY_F11))\n        {\n            ToggleBorderlessWindowed();\n            ClearWindowState(FLAG_WINDOW_TOPMOST);\n        }\n", 1)
p.write_text(s)
print("patched", p)
