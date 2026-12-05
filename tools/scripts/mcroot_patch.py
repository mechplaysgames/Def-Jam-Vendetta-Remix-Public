#!/usr/bin/env python3
"""PS2X_MC_ROOT=<folder>: use that folder as memory card 1 (its sibling "mc1" as card 2) instead of disc/mc0.

For automated tests that save (story mode): they run on a copy of the cards, so the player's own saves are
never written. Not used in normal play.
Usage: mcroot_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
p = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "PS2X_MC_ROOT" not in s:
    old = '''        paths.hostRoot = paths.elfDirectory;
        paths.cdRoot = paths.elfDirectory;
        paths.mcRoot = paths.elfDirectory / "mc0";
    }
'''
    assert s.count(old) == 1
    s = s.replace(old, old + '''    if (const char *mc = std::getenv("PS2X_MC_ROOT"); mc && mc[0] != '\\0')
    {
        paths.mcRoot = normalizeAbsolutePath(std::filesystem::path(mc));
        std::cerr << "[runtime] memory card: " << paths.mcRoot.string() << " (PS2X_MC_ROOT)" << std::endl;
    }
''', 1)
    p.write_text(s)
print("mcroot_patch: ok")
