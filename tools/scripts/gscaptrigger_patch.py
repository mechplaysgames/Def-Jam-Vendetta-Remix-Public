#!/usr/bin/env python3
"""Development aid: start the F2 GS capture from claude_ctl/gscap.txt as well as the F2 key.

Writing a new number into claude_ctl/gscap.txt (in the game folder) captures the GS like F2 does: gs_vram.bin,
gs_capture.txt (every GS register write of the next 3 vblanks) and gs_vram_end.bin. The file is checked four
times a second and only exists in development setups, so players are not affected.
Usage: gscaptrigger_patch.py <PS2Recomp root>   (after gscapture_patch.py)
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "gscap.txt" in s:
    print("[gscaptrigger] already applied"); sys.exit(0)
a = "        if (IsKeyPressed(KEY_F2))\n        {\n"
if s.count(a) != 1:
    sys.exit("[gscaptrigger] anchor not found/unique: F2 block")
s = s.replace(a, """        bool ps2xGsCapFile = false;
        {
            static double s_next = 0.0;
            static int s_last = -1;
            if (GetTime() >= s_next)
            {
                s_next = GetTime() + 0.25;
                if (FILE *f = std::fopen("claude_ctl/gscap.txt", "r"))
                {
                    int n = 0;
                    if (std::fscanf(f, "%d", &n) == 1)
                    {
                        if (s_last >= 0 && n != s_last)
                            ps2xGsCapFile = true;
                        s_last = n;
                    }
                    std::fclose(f);
                }
            }
        }
        if (IsKeyPressed(KEY_F2) || ps2xGsCapFile)
        {
""")
p.write_text(s)
print("[gscaptrigger] ps2_runtime.cpp patched")
