#!/usr/bin/env python3
"""Players 3 and 4: a multitap on controller port 2 (after twopads_patch.py).

The game opens slots 0-3 of both ports and numbers its pads port * 4 + slot. It only reads pad 0 while port 1 has no
multitap (sub_001AFF70), so the multitap belongs in port 2: player 1 is port 1, players 2 to 4 are slots 0 to 2 of
port 2. Player 2 stays where they were when a third controller joins (tools/input/ps2x_players.h hands them out).
- PS2X_PAD_PORTS=1 only player 1, 2 to 4 that many controllers always connected; unset: as they join.
- claude_ctl/pad3.txt and pad4.txt are scripted presses for players 3 and 4.
- The press that joins a player used to be lost, because the game needs some frames to set a new controller up. It is
  now given to the game again as soon as the controller is ready, so pressing Start once is enough.
- A disconnected controller comes back digital, as a real one does.

Usage: multitap_patch.py <PS2Recomp root>
"""
import sys

root = sys.argv[1]
MARK = 'multitap_patch.py'


def patch(path, edits):
    p = root + '/' + path
    s = open(p).read()
    if MARK in s:
        print('already patched:', path)
        return
    for old, new, count in edits:
        assert s.count(old) == count, (path, s.count(old), old)
        s = s.replace(old, new)
    open(p, 'w').write(s)
    print('patched', path)


SLOT_CALL = 'ps2xPadPortPresent(static_cast<int>(getRegU32(ctx, 4)))'
patch('ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp', [
    ('''static std::atomic<bool> g_ps2xTestPad2{false}; // claude_ctl/pad2.txt has pressed something
static bool ps2xPadPortPresent(int port)
{
''', '''static std::atomic<bool> g_ps2xTestPad[4]{}; // claude_ctl/pad2.txt to pad4.txt have pressed something
// Player 1 is port 0, players 2 to 4 are slots 0 to 2 of a multitap on port 1 (multitap_patch.py).
static int ps2xPadPlayer(int port, int slot)
{
    if (port == 0)
        return slot == 0 ? 0 : -1;
    return port == 1 && slot >= 0 && slot < 3 ? slot + 1 : -1;
}
static bool ps2xPadPresent(int player)
{
''', 1),
    ('''    if (port != 1)
        return port == 0;
    if (ports > 0)
        return ports >= 2;
    return ps2xPlayerPad(1) >= 0 || g_ps2xTestPad2.load(std::memory_order_relaxed);
''', '''    if (player <= 0)
        return player == 0;
    if (ports > 0)
        return player < ports;
    return ps2xPlayerPad(player) >= 0 || g_ps2xTestPad[player & 3].load(std::memory_order_relaxed);
''', 1),
    ('''    const int was[2] = {s_players.pad(0), s_players.pad(1)};
    s_players.update(in, GetTime());
    for (int i = 0; i < 2; ++i)
''', '''    int was[ps2x_players::kPlayers];
    for (int i = 0; i < ps2x_players::kPlayers; ++i)
        was[i] = s_players.pad(i);
    s_players.update(in, GetTime());
    for (int i = 0; i < ps2x_players::kPlayers; ++i)
''', 1),
    ('constexpr size_t kPadSlotCount = 1;', 'constexpr size_t kPadSlotCount = 4;', 1),
    ('PadPortState g_padPorts[kPadPortCount]{};', '''PadPortState g_padPorts[kPadPortCount][kPadSlotCount]{};
        // The press that joined a player, given to the game again once it has set the controller up.
        struct JoinPress
        {
            uint16_t held = 0; // pressed while the controller was being set up
            int reads = 0;     // reads since it was ready
        };
        JoinPress g_joinPress[4];
        constexpr int kJoinReleased = 2, kJoinPressed = 8; // reads: the game acts on a press that follows a release''', 1),
    ('void applyScriptState(PadInputState &state, int port)', 'void applyScriptState(PadInputState &state, int player)', 1),
    ('static Script s_scripts[2]; // claude_ctl/pad.txt and pad2.txt', 'static Script s_scripts[4]; // claude_ctl/pad.txt, pad2.txt, pad3.txt and pad4.txt', 1),
    ('s_scripts[port == 1 ? 1 : 0];', 's_scripts[player & 3];', 1),
    ('''std::ifstream in(port == 1 ? "claude_ctl/pad2.txt" : "claude_ctl/pad.txt");
                if (port == 1 && !in)
                    g_ps2xTestPad2.store(false, std::memory_order_relaxed);''', '''static const char *const kFiles[4] = {"claude_ctl/pad.txt", "claude_ctl/pad2.txt", "claude_ctl/pad3.txt",
                                                      "claude_ctl/pad4.txt"};
                std::ifstream in(kFiles[player & 3]);
                if (!in)
                    g_ps2xTestPad[player & 3].store(false, std::memory_order_relaxed);''', 1),
    ('''                    if (port == 1)
                        g_ps2xTestPad2.store(true, std::memory_order_relaxed);''', '''                    g_ps2xTestPad[player & 3].store(true, std::memory_order_relaxed);''', 1),
    ('''            for (PadPortState &portState : g_padPorts)
            {
                portState = PadPortState{};
            }''', '''            for (auto &port : g_padPorts)
                for (PadPortState &portState : port)
                    portState = PadPortState{};''', 1),
    ('return &g_padPorts[port];', 'return &g_padPorts[port][slot];', 1),
    ('''            if (!ps2xPadPortPresent(port))
                return false;
''', '''            const int player = ps2xPadPlayer(port, slot);
            if (!ps2xPadPresent(player))
                return false;
''', 1),
    ('if (runtime && runtime->padBackend().readState(port, slot, backendData', 'if (runtime && runtime->padBackend().readState(player, 0, backendData', 1),
    ('else if (port == 0)\n                {\n                    applyGamepadState(state);', 'else if (player == 0)\n                {\n                    applyGamepadState(state);', 1),
    ('''                if (port == 0)
                {
                    applyCheats(''', '''                if (player == 0)
                {
                    applyCheats(''', 1),
    ('''                    if (!ps2xPadPortPresent(1))
                    {
                        PadInputState unused; // port 1 isn't read before it is connected: look for its first press here
                        applyScriptState(unused, 1);
                    }
                }
                else
                    applyScriptState(state, 1);
''', '''                    for (int other = 1; other < 4; ++other)
                        if (!ps2xPadPresent(other))
                        {
                            PadInputState unused; // not read before it is connected: look for its first press here
                            applyScriptState(unused, other);
                        }
                }
                else
                    applyScriptState(state, player);
            }
            if (player > 0)
            {
                std::lock_guard<std::mutex> lock(g_padStateMutex);
                JoinPress &join = g_joinPress[player];
                const uint16_t pressed = static_cast<uint16_t>(~state.buttons);
                if (!portState.pressureEnabled)
                {
                    join.held |= pressed; // still being set up: the game ignores these
                    join.reads = 0;
                }
                else if (join.held != 0u)
                {
                    if (join.reads < kJoinReleased)
                        state.buttons = static_cast<uint16_t>(state.buttons | join.held);
                    else
                        state.buttons = static_cast<uint16_t>(state.buttons & ~join.held);
                    if (++join.reads >= kJoinPressed)
                        join = JoinPress{};
                }
''', 1),
    ('''        // Most games use one slot unless multitap is active.
        setReturnS32(ctx, 1);''', '''        // Port 1 has a multitap once a third player has joined.
        const bool multitap = getRegU32(ctx, 4) == 1u && (ps2xPadPresent(2) || ps2xPadPresent(3));
        setReturnS32(ctx, multitap ? 4 : 1);''', 1),
    ('if (portState && portState->open && ' + SLOT_CALL + ')', '''const int player = ps2xPadPlayer(static_cast<int>(getRegU32(ctx, 4)), static_cast<int>(getRegU32(ctx, 5)));
        if (portState && portState->open && !ps2xPadPresent(player))
        {
            portState->analogMode = false; // plugged in again, it starts over
            portState->pressureEnabled = false;
            if (player > 0)
                g_joinPress[player] = JoinPress{};
        }
        else if (portState && portState->open)''', 1),
    ('uint8_t g_ps2xActAlign[2][6] = {{0, 1, 0xff, 0xff, 0xff, 0xff}, {0, 1, 0xff, 0xff, 0xff, 0xff}};',
     '''uint8_t g_ps2xActAlign[4][6] = {{0, 1, 0xff, 0xff, 0xff, 0xff}, {0, 1, 0xff, 0xff, 0xff, 0xff},
                                    {0, 1, 0xff, 0xff, 0xff, 0xff}, {0, 1, 0xff, 0xff, 0xff, 0xff}};''', 1),
    ('which motor, per port\n', 'which motor, per player\n', 1),
    ('''        const uint32_t port = getRegU32(ctx, 4);
        if (const uint8_t *align = getMemPtr(rdram, getRegU32(ctx, 6)); align && port < 2u)
            std::memcpy(g_ps2xActAlign[port], align, 6);''', '''        const int player = ps2xPadPlayer(static_cast<int>(getRegU32(ctx, 4)), static_cast<int>(getRegU32(ctx, 5)));
        if (const uint8_t *align = getMemPtr(rdram, getRegU32(ctx, 6)); align && player >= 0)
            std::memcpy(g_ps2xActAlign[player], align, 6);''', 1),
    ('''        const uint32_t port = getRegU32(ctx, 4);
        const uint8_t *data = getMemPtr(rdram, getRegU32(ctx, 6));
        if (port < 2u && data)''', '''        const int player = ps2xPadPlayer(static_cast<int>(getRegU32(ctx, 4)), static_cast<int>(getRegU32(ctx, 5)));
        const uint8_t *data = getMemPtr(rdram, getRegU32(ctx, 6));
        if (player >= 0 && data)''', 1),
    ('g_ps2xActAlign[port][i]', 'g_ps2xActAlign[player][i]', 2),
    ('const int pad = ps2xPlayerPad(static_cast<int>(port));', 'const int pad = ps2xPlayerPad(player);', 1),
    ('ps2xRumblePlayer(static_cast<int>(port), small', 'ps2xRumblePlayer(player, small', 1),
    ('const PadPortState &src = g_padPorts[port];', 'const PadPortState &src = g_padPorts[port][slot];', 1),
])
patch('ps2xRuntime/src/lib/Kernel/Stubs/Pad.h', [
    ('kPadDebugSlotCount = 1u;', 'kPadDebugSlotCount = 4u; // multitap_patch.py', 1),
])
patch('ps2xRuntime/src/lib/ps2_pad.cpp', [
    ('bool PSPadBackend::readState(int port, int /*slot*/, uint8_t *data, size_t size)',
     '// `player` is 0 to 3, not a PS2 port (multitap_patch.py).\nbool PSPadBackend::readState(int player, int /*slot*/, uint8_t *data, size_t size)', 1),
    ('ps2xReadGlfwGamepadRaw(padButtons, padAxes, port)', 'ps2xReadGlfwGamepadRaw(padButtons, padAxes, player)', 1),
    ('[port](int key) { return port == 0 &&', '[player](int key) { return player == 0 &&', 1),
])
