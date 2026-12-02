#!/usr/bin/env python3
"""PS2X_SHOTS=<period_s>:<burst_frames> saves small PNG screenshots of the window to claude_ctl/shots/
(a burst of consecutive frames every period), so the game can be checked without someone watching.
Usage: shots_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
rt = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
r = rt.read_text()
if "PS2X_SHOTS" not in r:
    old = """            m_debugUiDrawCallback(*this, m_debugUiUserData);
        }
        EndDrawing();
"""
    assert r.count(old) == 1
    r = r.replace(old, """            m_debugUiDrawCallback(*this, m_debugUiUserData);
        }
        {
            static const char *s_shots = std::getenv("PS2X_SHOTS");
            if (s_shots && s_shots[0])
            {
                static double s_period = 10.0;
                static int s_burst = 1;
                static bool s_init = false;
                static double s_next = 0.0;
                static int s_left = 0;
                static int s_index = 0;
                if (!s_init)
                {
                    s_init = true;
                    std::sscanf(s_shots, "%lf:%d", &s_period, &s_burst);
                    if (s_period < 0.5) s_period = 0.5;
                    if (s_burst < 1) s_burst = 1;
                    if (s_burst > 120) s_burst = 120;
                    mkdir("claude_ctl", 0755);
                    mkdir("claude_ctl/shots", 0755);
                    s_next = GetTime() + s_period;
                }
                if (s_left == 0 && GetTime() >= s_next)
                {
                    s_left = s_burst;
                    s_next += s_period;
                }
                if (s_left > 0)
                {
                    Image img = LoadImageFromScreen();
                    ImageResize(&img, 480, img.height * 480 / std::max(img.width, 1));
                    char name[96];
                    std::snprintf(name, sizeof(name), "claude_ctl/shots/s%05d.png", s_index++);
                    ExportImage(img, name);
                    UnloadImage(img);
                    --s_left;
                }
            }
        }
        EndDrawing();
""", 1)
    if "#include <sys/stat.h>" not in r:
        r = r.replace("#include <unistd.h>\n", "#include <unistd.h>\n#include <sys/stat.h>\n", 1)
    rt.write_text(r); print("patched", rt)
