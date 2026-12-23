#!/usr/bin/env python3
"""A second controller plays player 2 (tools/input/ps2x_players.h decides whose controller is whose).

Before this, port 1 was never connected (padport_patch.py) and PS2X_PAD_PORTS=2 gave it player 1's input.
* Pad.cpp: ps2xPlayerPad(player) gives each player's GLFW joystick slot; the two gamepad readers take a player;
  port 1 is connected while player 2 has a controller; scePadSetActDirect drives each player's own motors;
  claude_ctl/pad2.txt is pad.txt for player 2 (its first press connects port 1,
  removing the file unplugs it).
* ps2_pad.cpp: port 1 reads player 2's controller with the same button mapping, and never the keyboard.
Fights with more than two fighters no longer count in the stats (player 2 may be a team mate).
PS2X_PAD_PORTS=1 keeps port 1 empty, 2 keeps it connected without a controller.
Usage: twopads_patch.py <PS2Recomp root>   (after padport, glfwpad, controls, rumble and padscript)
"""
import sys
from pathlib import Path

lib = Path(sys.argv[1]) / "ps2xRuntime/src/lib"


def swap(s, old, new, what):
    assert s.count(old) == 1, f"{what}: found {s.count(old)} times"
    return s.replace(old, new, 1)


p = lib / "Kernel/Stubs/Pad.cpp"
s = p.read_text()
if "ps2xPlayerPad" in s:
    print("already patched", p)
    sys.exit(0)

a = s.index("static bool ps2xPadPortPresent(int port)\n")
b = s.index("\n}\n", a) + 3
s = s[:a] + '''int ps2xPlayerPad(int player); // below: the player's GLFW joystick slot, or -1 (twopads_patch.py)
static std::atomic<bool> g_ps2xTestPad2{false}; // claude_ctl/pad2.txt has pressed something
static bool ps2xPadPortPresent(int port)
{
    static const int ports = []
    {
        const char *v = std::getenv("PS2X_PAD_PORTS");
        return v ? std::atoi(v) : 0;
    }();
    if (port != 1)
        return port == 0;
    if (ports > 0)
        return ports >= 2;
    return ps2xPlayerPad(1) >= 0 || g_ps2xTestPad2.load(std::memory_order_relaxed);
}
''' + s[b:]

# whose controller is whose, and the two readers
s = swap(s, "// First GLFW joystick (any slot) with a gamepad mapping: its 15 buttons (GLFW order) and 6 axes (controls_patch.py).\n"
            "bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6])\n{\n", '''#include "ps2x_players.h"
int ps2xPlayerPad(int player)
{
    static std::mutex s_lock; // the game and the settings panel both ask
    static ps2x_players::Assignment s_players;
    if (!IsWindowReady())
        return -1;
    std::lock_guard<std::mutex> lock(s_lock);
    ps2x_players::PadInput in[ps2x_players::kPads];
    for (int j = 0; j < ps2x_players::kPads; ++j)
    {
        GLFWgamepadstate st;
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &st))
            continue;
        in[j].present = true;
        for (unsigned char b : st.buttons)
            in[j].button |= b == GLFW_PRESS;
        in[j].button |= st.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] > 0.0f || st.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] > 0.0f;
        in[j].active = in[j].button;
        for (int a = GLFW_GAMEPAD_AXIS_LEFT_X; a <= GLFW_GAMEPAD_AXIS_RIGHT_Y; ++a)
            in[j].active |= std::fabs(st.axes[a]) > 0.4f;
    }
    const int was[2] = {s_players.pad(0), s_players.pad(1)};
    s_players.update(in, GetTime());
    for (int i = 0; i < 2; ++i)
        if (const int j = s_players.pad(i); j != was[i])
        {
            const char *name = j >= 0 ? glfwGetJoystickName(j) : nullptr;
            std::fprintf(stderr, "[joy] player %d: %s\\n", i + 1, j < 0 ? "no controller" : (name ? name : "?"));
        }
    return s_players.pad(player);
}

// A player's controller: its 15 buttons (GLFW order) and 6 axes (controls_patch.py).
bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6], int player)
{
''', "raw reader")
s = swap(s, "// First GLFW joystick (any slot) with a gamepad mapping: fills PS2 button bits to clear and sticks.\n",
         "// Player 1's controller: fills PS2 button bits to clear and sticks.\n", "reader comment")
loop = '''    for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST; ++j)
    {
        GLFWgamepadstate st;
        if (!glfwJoystickIsGamepad(j) || !glfwGetGamepadState(j, &st))
            continue;
'''
assert s.count(loop) == 2, "reader loops"
for who in ("player", "0"):
    s = s.replace(loop, f'''    if (const int j = ps2xPlayerPad({who}); j >= 0)
    {{
        GLFWgamepadstate st;
        if (!glfwGetGamepadState(j, &st))
            return false;
''', 1)

# scripted presses for player 2
s = swap(s, '''        void applyScriptState(PadInputState &state)
        {
            struct Step { uint16_t mask; double hold; double gap; };
            static std::vector<Step> s_queue;
            static size_t s_pos = 0;
            static long s_lastSeq = -1;
            static double s_nextPoll = 0.0;
            static double s_stepStart = -1.0;
''', '''        void applyScriptState(PadInputState &state, int port)
        {
            struct Step { uint16_t mask; double hold; double gap; };
            struct Script
            {
                std::vector<Step> queue;
                size_t pos = 0;
                long lastSeq = -1;
                double nextPoll = 0.0;
                double stepStart = -1.0;
                bool primed = false;
            };
            static Script s_scripts[2]; // claude_ctl/pad.txt and pad2.txt
            Script &script = s_scripts[port == 1 ? 1 : 0];
            std::vector<Step> &s_queue = script.queue;
            size_t &s_pos = script.pos;
            long &s_lastSeq = script.lastSeq;
            double &s_nextPoll = script.nextPoll;
            double &s_stepStart = script.stepStart;
''', "script state")
s = swap(s, "                static bool s_primed = false;\n                struct Primer",
         "                bool &s_primed = script.primed;\n                struct Primer", "script primed")
s = swap(s, '                std::ifstream in("claude_ctl/pad.txt");\n',
         '                std::ifstream in(port == 1 ? "claude_ctl/pad2.txt" : "claude_ctl/pad.txt");\n'
         "                if (port == 1 && !in)\n"
         "                    g_ps2xTestPad2.store(false, std::memory_order_relaxed); // file removed: unplugged\n", "script file")
s = swap(s, "                    s_queue.push_back(Step{mask, hold / 1000.0, gap / 1000.0});\n",
         "                    s_queue.push_back(Step{mask, hold / 1000.0, gap / 1000.0});\n"
         "                    if (port == 1)\n"
         "                        g_ps2xTestPad2.store(true, std::memory_order_relaxed);\n", "script joins")
s = swap(s, '''                    applyScriptState(state);
                }
''', '''                    applyScriptState(state, 0);
                    if (!ps2xPadPortPresent(1))
                    {
                        PadInputState unused; // port 1 isn't read before it is connected: look for its first press here
                        applyScriptState(unused, 1);
                    }
                }
                else
                    applyScriptState(state, 1);
''', "script call")

# rumble
a = s.index("        if (port == 0u && data)\n        {\n            uint8_t small = 0, large = 0;\n")
b = s.index("            ps2xRumbleSet(small, large, name, GetTime());\n        }\n", a)
b = s.index("        }\n", b) + len("        }\n")
s = s[:a] + '''        if (port < 2u && data)
        {
            uint8_t small = 0, large = 0;
            for (int i = 0; i < 6; ++i)
            {
                if (g_ps2xActAlign[port][i] == 0u)
                    small = data[i] != 0u ? 1u : 0u;
                else if (g_ps2xActAlign[port][i] == 1u)
                    large = data[i];
            }
            // the player's controller, and how many of the same name come before it (two pads of one model)
            const int pad = ps2xPlayerPad(static_cast<int>(port));
            const char *name = pad >= 0 ? glfwGetJoystickName(pad) : nullptr;
            int rank = 0;
            for (int j = GLFW_JOYSTICK_1; j < pad; ++j)
                if (const char *other = glfwJoystickPresent(j) ? glfwGetJoystickName(j) : nullptr; name && other)
                {
#if defined(_WIN32)
                    // XInput pads are counted together: GLFW lists them in XInput's order ("xinput" in their GUID)
                    (void)other;
                    const char *guid = glfwGetJoystickGUID(j);
                    rank += guid && std::strncmp(guid, "78696e707574", 12) == 0 ? 1 : 0;
#else
                    rank += std::strcmp(other, name) == 0 ? 1 : 0;
#endif
                }
            ps2xRumblePlayer(static_cast<int>(port), small, large, name, rank, GetTime());
        }
''' + s[b:]
decl = "void ps2xRumbleSet(uint8_t small, uint8_t large, const char *controllerName, double now); // ps2_rumble.cpp\n"
s = swap(s, decl, "void ps2xRumblePlayer(int player, uint8_t small, uint8_t large, const char *joystickName, int rank, double now); // ps2_rumble.cpp\n", "rumble decl")
# stats and achievements: how many fighters are in the match (only one-on-one fights count)
s = swap(s, "std::atomic<int> g_ps2xFight[6]; // achievements and stats: player 1 fighter, player 2 fighter, match type (2 Story), player 1 Blazin' state (2 on), how the fight ended, (free)",
         "std::atomic<int> g_ps2xFight[10]; // achievements and stats: player 1 fighter, player 2 fighter, match type (2 Story), player 1 Blazin' state (2 on), how the fight ended, (free), fighters in the match, player 3 and player 4 fighter (-1 none), player 2 is player 1's partner", "fighters")
s = swap(s, "player 2 is player 1's partner\n", "player 2 is player 1's partner\nstd::atomic<float> g_ps2xOthers[6]; // player 3 health, maximum and cap, then player 4's\n", "others")
s = swap(s, '                g_ps2xFight[4].store(rdram[0x237386u], std::memory_order_relaxed);\n',
         '                g_ps2xFight[4].store(rdram[0x237386u], std::memory_order_relaxed);\n                int32_t others[2] = {-1, -1}; // the fighters of players 3 and 4 (0x236210, 0x236214): -1 without one\n                std::memcpy(others, rdram + 0x236210u, sizeof(others));\n                g_ps2xFight[6].store(2 + (others[0] >= 0) + (others[1] >= 0), std::memory_order_relaxed);\n                g_ps2xFight[7].store(others[0], std::memory_order_relaxed);\n                g_ps2xFight[8].store(others[1], std::memory_order_relaxed);\n                // the teams (0x2361E8 player 1, 0x2361EC player 2): the same number for partners\n                g_ps2xFight[9].store(std::memcmp(rdram + 0x2361E8u, rdram + 0x2361ECu, 4u) == 0 ? 1 : 0, std::memory_order_relaxed);\n                for (int i = 0; i < 2; ++i) // players 3 and 4: HUD blocks at 0x231B60 and 0x232838\n                {\n                    float hp[3];\n                    std::memcpy(hp, rdram + 0x231B60u + 0xCD8u * i, sizeof(hp));\n                    for (int k = 0; k < 3; ++k)\n                        g_ps2xOthers[i * 3 + k].store(hp[k], std::memory_order_relaxed);\n                }\n', "fighters")
p.write_text(s)
print("patched", p)

p = lib / "ps2_pad.cpp"
s = p.read_text()
s = swap(s, "bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6]); // Pad.cpp (controls_patch.py)\n",
         "bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6], int player); // Pad.cpp (controls_patch.py)\n", "decl")
s = swap(s, "bool PSPadBackend::readState(int /*port*/, int /*slot*/, uint8_t *data, size_t size)\n",
         "bool PSPadBackend::readState(int port, int /*slot*/, uint8_t *data, size_t size)\n", "readState")
a = s.index("    int kGamepad = 0;\n")
b = s.index("    // Buttons from the mapping in controls.cfg")
s = s[:a] + s[b:]
s = swap(s, "    // Buttons from the mapping in controls.cfg (controls_patch.py): keys and the first controller.\n",
         "    // Buttons from the mapping in controls.cfg (controls_patch.py): the player's controller, and for player 1 the keys.\n", "comment")
s = swap(s, "ps2xReadGlfwGamepadRaw(padButtons, padAxes);", "ps2xReadGlfwGamepadRaw(padButtons, padAxes, port);", "raw call")
s = swap(s, "            map, [](int key) { return IsWindowReady() && IsKeyDown(key); }, havePad",
         "            map, [port](int key) { return port == 0 && IsWindowReady() && IsKeyDown(key); }, havePad", "keys")
p.write_text(s)
print("patched", p)

# the settings panel reads player 1's controller
p = lib / "ps2_runtime.cpp"
s = p.read_text()
n = s.count("ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6]);")
assert n == 1, "runtime decl"
s = s.replace("ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6]); ", "ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6], int player);")
s = swap(s, "ps2xReadGlfwGamepadRaw(b, a);", "ps2xReadGlfwGamepadRaw(b, a, 0);", "menu call")
s = swap(s, "g_ps2xFight[6]; ", "g_ps2xFight[10]; ", "fighters")
p.write_text(s)
print("patched", p)
# (the check itself is in tools/menu/ingame_menu.inc, ps2xAchUpdate)
