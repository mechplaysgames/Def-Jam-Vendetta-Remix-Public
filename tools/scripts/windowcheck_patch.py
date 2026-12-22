#!/usr/bin/env python3
"""Say why when the game's window cannot be opened, instead of crashing (tools/launcher/ps2x_window_check.h, which
rebuild_game.sh copies into the runtime's include folder).

Usage: windowcheck_patch.py <PS2Recomp root>
"""
import sys

p = sys.argv[1] + '/ps2xRuntime/src/lib/ps2_runtime.cpp'
s = open(p).read()
if 'windowcheck_patch.py' in s:
    print('already patched')
    sys.exit(0)
for old, new in [
    ('#include "ps2x/iop/iop_subsystem.h"\n', '#include "ps2x/iop/iop_subsystem.h"\n#include "ps2x_window_check.h"\n'),
    ('''        SetConfigFlags(FLAG_WINDOW_RESIZABLE);
        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);
''', '''        SetConfigFlags(FLAG_WINDOW_RESIZABLE);
        {
            ps2x_window::Check check; // windowcheck_patch.py
            InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);
        }
'''),
]:
    assert s.count(old) == 1, old
    s = s.replace(old, new)
open(p, 'w').write(s)
print('patched')
