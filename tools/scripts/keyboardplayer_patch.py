#!/usr/bin/env python3
"""The keyboard can play player 2, for two people with one controller (after multitap_patch.py).

PS2X_KEYBOARD_PLAYER=2 (launcher: More options > Keyboard plays): while player 1 has a controller, the keys belong to
player 2, who joins with the first key press. Without a controller the keyboard is player 1 as always. A second
controller is then player 3 (tools/input/ps2x_players.h keeps player 2's place free).

Usage: keyboardplayer_patch.py <PS2Recomp root>
"""
import sys

root = sys.argv[1]
MARK = 'keyboardplayer_patch.py'


def patch(path, edits):
    p = root + '/' + path
    s = open(p).read()
    if MARK in s:
        print('already patched:', path)
        return
    for old, new in edits:
        assert s.count(old) == 1, (path, s.count(old), old)
        s = s.replace(old, new)
    open(p, 'w').write(s)
    print('patched', path)


patch('ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp', [
    ('''static bool ps2xPadPresent(int player)
{
''', '''// The player the keyboard plays (keyboardplayer_patch.py): 0, or 1 with PS2X_KEYBOARD_PLAYER=2 and a controller for player 1.
static bool ps2xKeyboardIsSecond()
{
    static const bool second = []
    {
        const char *v = std::getenv("PS2X_KEYBOARD_PLAYER");
        return v && std::atoi(v) == 2;
    }();
    return second;
}
int ps2xKeyboardPlayer() { return ps2xKeyboardIsSecond() && ps2xPlayerPad(0) >= 0 ? 1 : 0; }
bool ps2xAnyMappedKeyDown(); // ps2_pad.cpp
static bool ps2xKeyboardJoined() // player 2 is on the keyboard and has pressed a key
{
    static std::atomic<bool> s_joined{false};
    if (ps2xKeyboardPlayer() != 1)
        s_joined.store(false, std::memory_order_relaxed);
    else if (!s_joined.load(std::memory_order_relaxed) && ps2xAnyMappedKeyDown())
    {
        s_joined.store(true, std::memory_order_relaxed);
        std::fprintf(stderr, "[joy] player 2: keyboard\\n");
    }
    return s_joined.load(std::memory_order_relaxed);
}
static bool ps2xPadPresent(int player)
{
'''),
    ('''    return ps2xPlayerPad(player) >= 0 ||''', '''    if (player == 1 && ps2xKeyboardJoined())
        return true;
    return ps2xPlayerPad(player) >= 0 ||'''),
    ('''    s_players.update(in, GetTime());
''', '''    s_players.reserve(ps2xKeyboardIsSecond() ? 1 : -1);
    s_players.update(in, GetTime());
'''),
])
patch('ps2xRuntime/src/lib/ps2_pad.cpp', [
    ('''// `player` is 0 to 3''', '''int ps2xKeyboardPlayer(); // Pad.cpp: the player the keyboard plays (keyboardplayer_patch.py)
bool ps2xAnyMappedKeyDown()
{
    return IsWindowReady() && !ps2xMenuBlocksInput() &&
           ps2x_controls::pressed(ps2x_controls::current(), [](int key) { return IsKeyDown(key); }, nullptr, -1.0f, -1.0f) != 0u;
}

// `player` is 0 to 3'''),
    ('''        const uint16_t held = ps2x_controls::pressed(
            map, [player](int key) { return player == 0 &&''', '''        const bool keys = player == ps2xKeyboardPlayer();
        const uint16_t held = ps2x_controls::pressed(
            map, [keys](int key) { return keys &&'''),
])
