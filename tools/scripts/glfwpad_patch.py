#!/usr/bin/env python3
"""Read controllers through GLFW directly.

raylib only looks at joystick slots 0-3. On a desktop with a USB mic, RGB
controller and a wireless mouse those slots are taken by non-controllers, and the
8BitDo Ultimate 2 Wireless landed in slot 5 with no SDL mapping, so it was never
used. Now:
  * every GLFW joystick slot (0-15) is searched for a mapped gamepad;
  * an unmapped device that looks like an xpad/XInput pad (>=11 buttons, 6 axes,
    1 hat, name containing pad/controller/8bitdo) gets the standard Linux xpad
    mapping for its GUID;
  * PS2X_GAMEPAD_DB=<gamecontrollerdb.txt> still loads extra SDL mappings.
Run after padbackend_patch.py.  Usage: glfwpad_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
backend = root / "ps2xRuntime/src/lib/ps2_pad.cpp"

s = pad.read_text()
if "ps2xReadGlfwGamepad" not in s:
    helper = r'''
#include <algorithm>
#include <cctype>
static bool ps2xLooksLikePad(const char *name)
{
    if (!name)
        return false;
    std::string n(name);
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (n.find("led") != std::string::npos || n.find("rgb") != std::string::npos || n.find("mouse") != std::string::npos ||
        n.find("keyboard") != std::string::npos || n.find("aerox") != std::string::npos)
        return false;
    return n.find("controller") != std::string::npos || n.find("gamepad") != std::string::npos ||
           n.find("joypad") != std::string::npos || n.find("8bitdo") != std::string::npos ||
           n.find("xbox") != std::string::npos || n.find("x-box") != std::string::npos;
}

static void ps2xAutoMapXpadDevices()
{
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
    {
        if (!glfwJoystickPresent(j) || glfwJoystickIsGamepad(j))
            continue;
        int buttons = 0, axes = 0, hats = 0;
        glfwGetJoystickButtons(j, &buttons);
        glfwGetJoystickAxes(j, &axes);
        glfwGetJoystickHats(j, &hats);
        const char *name = glfwGetJoystickName(j);
        const char *guid = glfwGetJoystickGUID(j);
        if (!guid || !ps2xLooksLikePad(name) || buttons < 11 || axes < 6 || hats < 1)
            continue;
        static std::string tried;
        if (tried.find(guid) != std::string::npos)
            continue; // one attempt per device type
        tried += guid;
        tried += ";";
        // Linux xpad/XInput layout (BTN_A,B,X,Y,TL,TR,SELECT,START,MODE,THUMBL,THUMBR; ABS_X,Y,Z,RX,RY,RZ; HAT0)
        std::string mapping = std::string(guid) + ",PS2X auto xpad," +
            "a:b0,b:b1,x:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b6,start:b7,guide:b8,"
            "leftstick:b9,rightstick:b10,dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,"
            "leftx:a0,lefty:a1,lefttrigger:a2,rightx:a3,righty:a4,righttrigger:a5,platform:Linux,";
        const int ok = glfwUpdateGamepadMappings(mapping.c_str());
        std::fprintf(stderr, "[joy] auto-mapped joystick %d \"%s\" as XInput layout: %s\n", j, name ? name : "?",
                     ok && glfwJoystickIsGamepad(j) ? "ok" : "FAILED");
    }
}

// First GLFW joystick (any slot) with a gamepad mapping: fills PS2 button bits to clear and sticks.
bool ps2xReadGlfwGamepad(uint16_t &pressedMask, float &lx, float &ly, float &rx, float &ry)
{
    static uint32_t calls = 0;
    if ((calls++ % 600u) == 0u)
        ps2xAutoMapXpadDevices();
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
    {
        GLFWgamepadstate st;
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &st))
            continue;
        uint16_t m = 0;
        auto on = [&](int b, uint16_t bit) { if (st.buttons[b] == GLFW_PRESS) m |= bit; };
        on(GLFW_GAMEPAD_BUTTON_DPAD_UP, 0x0010u);
        on(GLFW_GAMEPAD_BUTTON_DPAD_RIGHT, 0x0020u);
        on(GLFW_GAMEPAD_BUTTON_DPAD_DOWN, 0x0040u);
        on(GLFW_GAMEPAD_BUTTON_DPAD_LEFT, 0x0080u);
        on(GLFW_GAMEPAD_BUTTON_START, 0x0008u);
        on(GLFW_GAMEPAD_BUTTON_BACK, 0x0001u);
        on(GLFW_GAMEPAD_BUTTON_LEFT_THUMB, 0x0002u);
        on(GLFW_GAMEPAD_BUTTON_RIGHT_THUMB, 0x0004u);
        on(GLFW_GAMEPAD_BUTTON_A, 0x4000u);           // cross
        on(GLFW_GAMEPAD_BUTTON_B, 0x2000u);           // circle
        on(GLFW_GAMEPAD_BUTTON_X, 0x8000u);           // square
        on(GLFW_GAMEPAD_BUTTON_Y, 0x1000u);           // triangle
        on(GLFW_GAMEPAD_BUTTON_LEFT_BUMPER, 0x0400u); // L1
        on(GLFW_GAMEPAD_BUTTON_RIGHT_BUMPER, 0x0800u);// R1
        if (st.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > 0.0f)
            m |= 0x0100u; // L2
        if (st.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.0f)
            m |= 0x0200u; // R2
        pressedMask = m;
        lx = st.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
        ly = st.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
        rx = st.axes[GLFW_GAMEPAD_AXIS_RIGHT_X];
        ry = st.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
        return true;
    }
    return false;
}
'''
    anchor = "namespace ps2_stubs\n{\n"
    i = s.find(anchor)
    assert i >= 0
    s = s[:i] + helper + "\n" + s[i:]
    pad.write_text(s)
    print("patched", pad)

b = backend.read_text()
if "ps2xReadGlfwGamepad" not in b:
    b = b.replace("void ps2xJoystickDiag(); // Kernel/Stubs/Pad.cpp\n",
                  "void ps2xJoystickDiag(); // Kernel/Stubs/Pad.cpp\n"
                  "bool ps2xReadGlfwGamepad(uint16_t &pressedMask, float &lx, float &ly, float &rx, float &ry);\n", 1)
    old = "    if (useGamepad)\n    {\n"
    assert b.count(old) == 1, "useGamepad block"
    new = ("    {\n"
           "        uint16_t pressed = 0;\n"
           "        float glx = 0.f, gly = 0.f, grx = 0.f, gry = 0.f;\n"
           "        if (IsWindowReady() && ps2xReadGlfwGamepad(pressed, glx, gly, grx, gry))\n"
           "        {\n"
           "            btns &= static_cast<uint16_t>(~pressed);\n"
           "            data[6] = static_cast<uint8_t>(128 + glx * 127);\n"
           "            data[7] = static_cast<uint8_t>(128 + gly * 127);\n"
           "            data[4] = static_cast<uint8_t>(128 + grx * 127);\n"
           "            data[5] = static_cast<uint8_t>(128 + gry * 127);\n"
           "        }\n"
           "    }\n"
           "    if (false && useGamepad)\n    {\n")
    b = b.replace(old, new, 1)
    backend.write_text(b)
    print("patched", backend)
