#!/usr/bin/env python3
"""Re-made movies, part 3: 60 fps files.

A re-made movie whose file name contains ".x2." (INTRO.x2.h264) holds two pictures for every picture of the
original: the original ones and one interpolated picture between each pair (tools/movies/smooth_movie.sh).
The game still steps its movie 30 times a second and the screen is redrawn 60 times a second, so each game
picture is on screen for two redraws: the first shows file picture 2N, the second 2N+1.

usage: moviehd3_patch.py <PS2Recomp root>   (idempotent; after moviehd2_patch.py)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = p.read_text()
if "m_gameWant" in s:
    print("[moviehd3] already patched"); sys.exit(0)
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[moviehd3] anchor not found/unique: {old[:70]!r}")
    s = s.replace(old, new)
rep("        int width = 0, height = 0, frames = 0;\n        std::string path;\n",
    "        int width = 0, height = 0, frames = 0;\n        int rate = 1; // pictures per picture of the original (2: a 60 fps file)\n        std::string path;\n")
rep('                e.path = "movies_hd/" + e.path;\n',
    '                if (e.path.find(".x2.") != std::string::npos)\n                    e.rate = 2;\n                e.path = "movies_hd/" + e.path;\n')
rep("""            if (fp == 0ull || it == m_index.end() || want < 0)
                return false;
""", """            if (fp == 0ull || it == m_index.end() || want < 0)
                return false;
            if (it->second.rate == 2)
            {
                // the second redraw of the same game picture shows the in-between picture
                if (want != m_gameWant)
                {
                    m_gameWant = want;
                    m_sub = 0;
                }
                else if (m_sub < 1)
                    ++m_sub;
                want = want * 2 + m_sub;
            }
""")
rep("        uint64_t m_group = 0;\n", "        uint64_t m_group = 0;\n        int64_t m_gameWant = -1;\n        int m_sub = 0;\n")
p.write_text(s)
print("[moviehd3] MPEG.cpp patched")
