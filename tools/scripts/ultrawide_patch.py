#!/usr/bin/env python3
"""Show the picture in any shape PS2X_ASPECT names ("3440:1440", "32:9"), not only 4:3 and 16:9.
The shapes are in tools/launcher/ps2x_aspect.h; the wider 3D view is widescreen_patch.py's.
Usage: ultrawide_patch.py <PS2Recomp root>   (after aspect_patch.py and windowcheck_patch.py)
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "ps2x_aspect.h" in s:
    print("already patched", p)
    sys.exit(0)
for old, new in (
    ('#include "ps2x_window_check.h"\n', '#include "ps2x_window_check.h"\n#include "ps2x_aspect.h"\n'),
    ('''        static const float s_displayAspect = []
        {
            const char *v = std::getenv("PS2X_ASPECT");
            if (!v || !*v)
                return 4.0f / 3.0f;
            const std::string a(v);
            if (a == "native")
                return 0.0f;
            if (a == "16:9")
                return 16.0f / 9.0f;
            return 4.0f / 3.0f;
        }();
''', '''        static const float s_displayAspect = ps2x_aspect::parse(std::getenv("PS2X_ASPECT")); // ultrawide_patch.py
'''),
):
    assert s.count(old) == 1, old
    s = s.replace(old, new, 1)
p.write_text(s)
print("patched", p)
