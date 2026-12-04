#!/usr/bin/env python3
"""Separate music and sound-effect volume (settings panel MUSIC VOLUME / EFFECTS VOLUME).

The game's effects are SPU2 voices (the "dry" voice mix); its music and movie sound reach the SPU2 as streamed
AutoDMA input. Each is scaled by its own percentage before the cores mix them:
  g_ps2xVolMusic / g_ps2xVolSfx (0-100), first read from PS2X_VOL_MUSIC / PS2X_VOL_SFX, then set by the panel.
Usage: volume_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
p = root / "ps2xIOP/src/emulator/core/iop_spu2.cpp"
s = p.read_text()
if "g_ps2xVolMusic" not in s:
    anchor = "std::atomic<int> g_ps2xSpu2Gauss{-1};\n"
    assert s.count(anchor) == 1
    s = s.replace(anchor, anchor + '''// Music (streamed AutoDMA input) and effect (voice) volume in percent; -1: not read from the environment yet.
std::atomic<int> g_ps2xVolMusic{-1};
std::atomic<int> g_ps2xVolSfx{-1};
static int ps2xVolume(std::atomic<int> &v, const char *env)
{
    int pct = v.load(std::memory_order_relaxed);
    if (pct < 0)
    {
        const char *e = std::getenv(env);
        pct = e ? std::atoi(e) : 100;
        pct = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
        v.store(pct, std::memory_order_relaxed);
    }
    return pct;
}
''', 1)
    old = ("                const int32_t inputL = (core.inputLeft[m_admaFrame] * plainVolume(volumes + kRegBvolL)) >> 15;\n"
           "                const int32_t inputR = (core.inputRight[m_admaFrame] * plainVolume(volumes + kRegBvolR)) >> 15;\n")
    assert s.count(old) == 1
    s = s.replace(old, old + '''                // player volumes: core 0 carries the game's sound, core 1 adds its own and core 0's output
                const int32_t musicPct = ps2xVolume(g_ps2xVolMusic, "PS2X_VOL_MUSIC");
                const int32_t sfxPct = ps2xVolume(g_ps2xVolSfx, "PS2X_VOL_SFX");
                const int32_t inputLv = inputL * musicPct / 100, inputRv = inputR * musicPct / 100;
                dryL = dryL * sfxPct / 100;
                dryR = dryR * sfxPct / 100;
''', 1)
    old = ("                if (mmix & 0x0080u)\n"
           "                    left += inputL;\n"
           "                if (mmix & 0x0040u)\n"
           "                    right += inputR;\n")
    assert s.count(old) == 1
    s = s.replace(old, old.replace("left += inputL;", "left += inputLv;").replace("right += inputR;", "right += inputRv;"), 1)
    p.write_text(s)
print("volume_patch: ok")
