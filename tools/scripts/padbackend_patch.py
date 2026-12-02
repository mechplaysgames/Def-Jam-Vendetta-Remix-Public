#!/usr/bin/env python3
"""The pad backend (ps2_pad.cpp) only ever looked at raylib gamepad 0. With Steam
running, or with controllers like 8BitDo that expose a raw device next to a mapped
one, the usable gamepad is often 1-3. Use the first mapped gamepad and log what is
connected (via ps2xJoystickDiag from joydiag_patch.py).
Run after joydiag_patch.py.  Usage: padbackend_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
backend = root / "ps2xRuntime/src/lib/ps2_pad.cpp"

s = pad.read_text()
if "static void ps2xJoystickDiag()" in s:
    s = s.replace("static void ps2xJoystickDiag()", "void ps2xJoystickDiag()", 1)
    pad.write_text(s)
    print("patched", pad)

b = backend.read_text()
if "ps2xJoystickDiag" not in b:
    old = ("    constexpr int kGamepad = 0;\n"
           "    const bool useGamepad = IsGamepadAvailable(kGamepad);\n")
    assert b.count(old) == 1, "backend gamepad select"
    b = b.replace(old,
           "    static uint32_t diagCalls = 0;\n"
           "    if ((diagCalls++ % 600u) == 0u && IsWindowReady())\n"
           "        ps2xJoystickDiag();\n"
           "    int kGamepad = 0;\n"
           "    for (int i = 0; i < 4; ++i)\n"
           "    {\n"
           "        if (IsGamepadAvailable(i))\n"
           "        {\n"
           "            kGamepad = i;\n"
           "            break;\n"
           "        }\n"
           "    }\n"
           "    const bool useGamepad = IsGamepadAvailable(kGamepad);\n", 1)
    b = b.replace("namespace\n{\n", "void ps2xJoystickDiag(); // Kernel/Stubs/Pad.cpp\n\nnamespace\n{\n", 1)
    backend.write_text(b)
    print("patched", backend)
