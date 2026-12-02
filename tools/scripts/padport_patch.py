#!/usr/bin/env python3
"""Pad fixes for the title screen.

1. Only port 0 has a controller (keyboard + first gamepad). Port 1 used to mirror
   the same input, so every press arrived from two pads at once. Set
   PS2X_PAD_PORTS=2 to expose port 1 (second gamepad, no keyboard).
2. In pressure mode (scePadEnterPressMode) a DualShock 2 reports ID 0x79, not 0x73.
Usage: padport_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

pad = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "ps2xPadPortPresent" in s:
    print("already patched", pad)
    sys.exit(0)

helper = r'''
static bool ps2xPadPortPresent(int port)
{
    static const int ports = []
    {
        const char *v = std::getenv("PS2X_PAD_PORTS");
        return (v && std::atoi(v) >= 2) ? 2 : 1;
    }();
    return port >= 0 && port < ports;
}
'''
anchor = "namespace ps2_stubs\n{\n"
i = s.find(anchor)
assert i >= 0
s = s[:i] + helper + "\n" + s[i:]

old = "            data[1] = portState.analogMode ? kPadModeDualShock : kPadModeDigital;\n"
assert s.count(old) == 1
s = s.replace(old, "            data[1] = portState.analogMode ? (portState.pressureEnabled ? 0x79u : kPadModeDualShock) : kPadModeDigital;\n", 1)

old = ("            PadPortState portState;\n"
       "            {\n"
       "                std::lock_guard<std::mutex> lock(g_padStateMutex);\n"
       "                const PadPortState *sharedPortState = lookupPadPortStateLocked(port, slot);\n")
assert s.count(old) == 1, "readPadPortData head"
s = s.replace(old, "            if (!ps2xPadPortPresent(port))\n                return false;\n" + old, 1)

old = ("        int32_t state = kPadStateDisconnected;\n"
       "        if (portState && portState->open)\n")
assert s.count(old) == 1, "GetState"
s = s.replace(old, "        int32_t state = kPadStateDisconnected;\n"
                   "        if (portState && portState->open && ps2xPadPortPresent(static_cast<int>(getRegU32(ctx, 4))))\n", 1)

# second port reads the second gamepad only, never the keyboard
old = ("                else\n"
       "                {\n"
       "                    applyGamepadState(state);\n"
       "                    applyKeyboardState(state, portState.analogMode);\n"
       "                }\n")
assert s.count(old) == 1, "apply input"
s = s.replace(old,
       "                else if (port == 0)\n"
       "                {\n"
       "                    applyGamepadState(state);\n"
       "                    applyKeyboardState(state, portState.analogMode);\n"
       "                }\n", 1)
pad.write_text(s)
print("patched", pad)
