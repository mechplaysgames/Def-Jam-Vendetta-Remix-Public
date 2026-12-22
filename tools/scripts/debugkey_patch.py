#!/usr/bin/env python3
"""F1 opens our settings panel, but it also opened PS2Recomp's Runtime Debugger behind it, and that window stayed over the
game once the panel was closed. The debugger now only listens to F1 when the game was started with PS2X_DEBUGGER=1.
The window is called "Def Jam Vendetta" instead of "PS2-Recomp | SLUS_206.39".

Usage: debugkey_patch.py <PS2Recomp root>
"""
import sys

EDITS = {
    'ps2xRuntime/src/lib/ps2_debug_panel.cpp': [('''    if (IsKeyPressed(KEY_F1))
    {
        toggleVisible();
    }
''', '''    // F1 is the settings panel's key: only a game started with the debugger shares it (debugkey_patch.py)
    static const bool s_debugger = std::getenv("PS2X_DEBUGGER") != nullptr;
    if (s_debugger && IsKeyPressed(KEY_F1))
    {
        toggleVisible();
    }
''')],
    'ps2xRuntime/src/main.cpp': [('''        PS2Runtime runtime;
#if defined(PS2X_ENABLE_DEBUG_UI)''', '''        if (normalizedId == normalizeGameId("SLUS_206.39"))
            windowTitle = "Def Jam Vendetta"; // debugkey_patch.py

        PS2Runtime runtime;
#if defined(PS2X_ENABLE_DEBUG_UI)''')],
}
for rel, edits in EDITS.items():
    p = sys.argv[1] + '/' + rel
    s = open(p).read()
    if 'debugkey_patch.py' in s:
        print('already patched', rel)
        continue
    for old, new in edits:
        if s.count(old) != 1:
            sys.exit(f'{rel}: expected this once, found it {s.count(old)} times:\n{old}')
        s = s.replace(old, new)
    open(p, 'w').write(s)
    print('patched', rel)
