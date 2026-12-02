#!/usr/bin/env python3
"""Gamepad diagnostics + extra mappings.

Logs every joystick GLFW sees (name, GUID, whether it has a gamepad mapping) at
the first pad read and whenever the set changes. If PS2X_GAMEPAD_DB points to an
SDL gamecontrollerdb.txt, it is loaded so unmapped controllers become usable.
Usage: joydiag_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

pad = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "ps2xJoystickDiag" in s:
    print("already patched", pad)
    sys.exit(0)

helper = r'''
#include <fstream>
#include <sstream>
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"
static void ps2xJoystickDiag()
{
    static bool loaded = false;
    if (!loaded)
    {
        loaded = true;
        if (const char *db = std::getenv("PS2X_GAMEPAD_DB"))
        {
            std::ifstream in(db);
            std::stringstream ss;
            ss << in.rdbuf();
            const std::string text = ss.str();
            const int ok = text.empty() ? 0 : glfwUpdateGamepadMappings(text.c_str());
            std::fprintf(stderr, "[joy] loaded mappings from %s: %s\n", db, ok ? "ok" : "FAILED");
        }
    }
    static std::string last;
    std::string now;
    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
    {
        if (!glfwJoystickPresent(j))
            continue;
        const char *name = glfwGetJoystickName(j);
        const char *guid = glfwGetJoystickGUID(j);
        now += "  joystick " + std::to_string(j) + ": \"" + (name ? name : "?") + "\" guid=" + (guid ? guid : "?") +
               (glfwJoystickIsGamepad(j) ? " gamepad=yes" : " gamepad=NO (no mapping)") + "\n";
    }
    if (now.empty())
        now = "  no joysticks detected\n";
    if (now != last)
    {
        last = now;
        std::fprintf(stderr, "[joy] controllers:\n%s", now.c_str());
    }
}
'''
anchor = "namespace ps2_stubs\n{\n"
i = s.find(anchor)
assert i >= 0
s = s[:i] + helper + "\n" + s[i:]

old = ("        int findFirstGamepad()\n"
       "        {\n")
assert s.count(old) == 1
s = s.replace(old, old +
       "            static uint32_t diagCalls = 0;\n"
       "            if ((diagCalls++ % 600u) == 0u && IsWindowReady())\n"
       "                ps2xJoystickDiag();\n", 1)
pad.write_text(s)
print("patched", pad)
