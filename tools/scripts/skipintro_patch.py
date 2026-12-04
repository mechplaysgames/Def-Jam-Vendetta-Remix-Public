#!/usr/bin/env python3
"""Skip the startup movies (EA logo and intro) when PS2X_SKIP_INTRO=1.

The game already skips them when Start is pressed, so this presses Start for the player while a startup movie
plays: MPEG.cpp notes when the last movie picture was decoded, and Pad.cpp taps Start on the first pad while
pictures keep coming. It stops for good once no movie has played for 4 seconds after the first one (the title
screen), or 90 seconds after the game started, so later movies (story cutscenes) are never skipped.
Usage: skipintro_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
stubs = root / "ps2xRuntime/src/lib/Kernel/Stubs"

mpeg = stubs / "MPEG.cpp"
s = mpeg.read_text()
if "g_ps2xMovieLastPicture" not in s:
    anchor = "std::atomic<uint64_t> g_ps2xMovieFp{0};"
    assert s.count(anchor) == 1
    s = s.replace(anchor, "std::atomic<double> g_ps2xMovieLastPicture{-1.0}; // steady-clock seconds of the last movie picture (skipintro_patch.py)\n" + anchor, 1)
    old = '''    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
'''
    assert s.count(old) == 1
    s = s.replace(old, old + "        g_ps2xMovieLastPicture.store(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(), std::memory_order_relaxed);\n", 1)
    if "#include <chrono>" not in s:
        s = s.replace("#include <atomic>\n", "#include <atomic>\n#include <chrono>\n", 1)
    mpeg.write_text(s)

pad = stubs / "Pad.cpp"
s = pad.read_text()
if "applySkipIntro" not in s:
    old = '''        void applyScriptState(PadInputState &state)
        {
'''
    assert s.count(old) == 1
    s = s.replace(old, '''        // PS2X_SKIP_INTRO=1: tap Start while the startup movies play (the game skips them on Start).
        void applySkipIntro(PadInputState &state)
        {
            static const bool s_on = [] { const char *v = std::getenv("PS2X_SKIP_INTRO"); return v && v[0] == '1'; }();
            static bool s_done = false;
            static double s_firstMovie = -1.0;
            if (!s_on || s_done || !IsWindowReady())
                return;
            const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
            const double last = g_ps2xMovieLastPicture.load(std::memory_order_relaxed);
            const bool playing = last >= 0.0 && now - last < 0.3;
            if (playing && s_firstMovie < 0.0)
            {
                s_firstMovie = now;
                std::fprintf(stderr, "[skipintro] %.1f s: movie playing, pressing Start\n", GetTime());
            }
            if (GetTime() > 90.0 || (s_firstMovie >= 0.0 && !playing && now - last > 4.0))
            {
                s_done = true;
                std::fprintf(stderr, "[skipintro] %.1f s: done\n", GetTime());
                return;
            }
            if (playing && std::fmod(now, 0.3) < 0.1) // held for 0.1 s of every 0.3 s
                state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnStart);
        }

''' + old, 1)
    old = '''                if (port == 0)
                    applyScriptState(state);
'''
    assert s.count(old) == 1
    s = s.replace(old, '''                if (port == 0)
                {
                    applySkipIntro(state);
                    applyScriptState(state);
                }
''', 1)
    anchor = "namespace ps2_stubs\n{"
    assert s.count(anchor) == 1
    s = s.replace(anchor, "extern std::atomic<double> g_ps2xMovieLastPicture; // MPEG.cpp (skipintro_patch.py)\n" + anchor, 1)
    for inc in ("#include <cmath>", "#include <chrono>"):
        if inc not in s:
            s = s.replace("#include <atomic>\n", "#include <atomic>\n" + inc + "\n", 1)
    pad.write_text(s)
print("skipintro_patch: ok")
