#!/usr/bin/env python3
"""Start with the Runtime Debugger hidden (F1 toggles it; PS2X_DEBUGGER=1 shows it at start).
Usage: debugpanel_patch.py <PS2Recomp root>"""
import sys
from pathlib import Path

h = Path(sys.argv[1]) / "ps2xRuntime/include/ps2_debug_panel.h"
s = h.read_text()
old = "    bool m_visible = true;\n"
if old in s:
    s = s.replace(old, '    bool m_visible = std::getenv("PS2X_DEBUGGER") != nullptr;\n', 1)
    if "#include <cstdlib>" not in s:
        s = s.replace("#pragma once\n", "#pragma once\n#include <cstdlib>\n", 1)
        if "#include <cstdlib>" not in s:
            s = "#include <cstdlib>\n" + s
    h.write_text(s)
    print("patched", h)
else:
    print("already patched", h)
