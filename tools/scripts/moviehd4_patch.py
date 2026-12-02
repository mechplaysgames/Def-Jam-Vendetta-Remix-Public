#!/usr/bin/env python3
"""Re-made movies, part 4: PS2X_MOVIE_60=0 plays the 30 fps file of a movie that also has a 60 fps (.x2.) file.

usage: moviehd4_patch.py <PS2Recomp root>   (idempotent; after moviehd3_patch.py)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = p.read_text()
if "PS2X_MOVIE_60" in s:
    print("[moviehd4] already patched"); sys.exit(0)
old = '                if (e.path.find(".x2.") != std::string::npos)\n                    e.rate = 2;\n'
if s.count(old) != 1:
    sys.exit("[moviehd4] anchor not found/unique")
s = s.replace(old, """                if (const size_t x2 = e.path.find(".x2."); x2 != std::string::npos)
                {
                    const char *smooth = std::getenv("PS2X_MOVIE_60");
                    if (smooth && smooth[0] == '0')
                    {
                        e.path.erase(x2, 3); // INTRO.x2.h264 -> INTRO.h264, the 30 fps file of the same movie
                        e.frames /= 2;
                    }
                    else
                        e.rate = 2;
                }
""")
p.write_text(s)
print("[moviehd4] MPEG.cpp patched")
