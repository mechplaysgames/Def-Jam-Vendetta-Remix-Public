#!/usr/bin/env python3
"""Button mapping (controls.cfg), shared with the launcher.

* Copies tools/input/ps2x_controls.h into ps2xRuntime/include/ (run this again after editing it).
* Pad.cpp: ps2xReadGlfwGamepadRaw() gives the first mapped controller's raw GLFW gamepad state.
* ps2_pad.cpp: the PS2 buttons come from the mapping instead of fixed keys and controller buttons. The sticks
  are not mapped. The in-game panel still navigates with the physical buttons (ps2xReadGlfwGamepad).
The mapping is edited on the Controls page of the launcher and of the in-game panel (ingame_menu.inc).
Run after glfwpad_patch.py and padboth_patch.py.  Usage: controls_patch.py <PS2Recomp root>
"""
import re
import shutil
import sys
from pathlib import Path

root = Path(sys.argv[1])
repo = Path(__file__).resolve().parents[2]
shutil.copyfile(repo / "tools/input/ps2x_controls.h", root / "ps2xRuntime/include/ps2x_controls.h")

pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "ps2xReadGlfwGamepadRaw" not in s:
    anchor = "// First GLFW joystick (any slot) with a gamepad mapping: fills PS2 button bits to clear and sticks.\n"
    assert s.count(anchor) == 1
    raw = r'''// First GLFW joystick (any slot) with a gamepad mapping: its 15 buttons (GLFW order) and 6 axes (controls_patch.py).
bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6])
{
    static uint32_t calls = 0;
    if ((calls++ % 600u) == 0u)
        ps2xAutoMapXpadDevices();
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
    {
        GLFWgamepadstate st;
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &st))
            continue;
        for (int b = 0; b < 15; ++b)
            buttons[b] = st.buttons[b] == GLFW_PRESS ? 1u : 0u;
        for (int a = 0; a < 6; ++a)
            axes[a] = st.axes[a];
        return true;
    }
    return false;
}

'''
    s = s.replace(anchor, raw + anchor, 1)
    pad.write_text(s)

be = root / "ps2xRuntime/src/lib/ps2_pad.cpp"
b = be.read_text()
if "ps2x_controls" not in b:
    start = b.index("    {\n        uint16_t pressed = 0;\n        float glx")
    end_marker = "            clearBit(PAD_SELECT);\n    }\n"
    end = b.index(end_marker, start) + len(end_marker)
    block = b[start:end]
    assert "if (false && useGamepad)" in block and "IsKeyDown(KEY_TAB)" in block
    new = r'''    // Buttons from the mapping in controls.cfg (controls_patch.py): keys and the first controller.
    {
        unsigned char padButtons[15] = {};
        float padAxes[6] = {0.f, 0.f, 0.f, 0.f, -1.f, -1.f};
        const bool havePad = IsWindowReady() && ps2xReadGlfwGamepadRaw(padButtons, padAxes);
        if (havePad)
        {
            data[6] = static_cast<uint8_t>(128 + padAxes[0] * 127);
            data[7] = static_cast<uint8_t>(128 + padAxes[1] * 127);
            data[4] = static_cast<uint8_t>(128 + padAxes[2] * 127);
            data[5] = static_cast<uint8_t>(128 + padAxes[3] * 127);
        }
        const ps2x_controls::Map map = ps2x_controls::current();
        const uint16_t held = ps2x_controls::pressed(
            map, [](int key) { return IsWindowReady() && IsKeyDown(key); }, havePad ? padButtons : nullptr, padAxes[4], padAxes[5]);
        btns &= static_cast<uint16_t>(~held);
    }
'''
    b = b[:start] + new + b[end:]
    inc = '#include "ps2x_controls.h"\nbool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6]); // Pad.cpp (controls_patch.py)\n'
    first_func = b.index("bool PSPadBackend::readState(")
    b = b[:first_func] + inc + "\n" + b[first_func:]
    be.write_text(b)
print("controls_patch: ok")
