// Which controller belongs to which player (tools/input/ps2x_players.h, copied into the runtime by rebuild_game.sh).
//
// The first controller to press a button is player 1; until one does, the first in the list stands in. Every other
// controller joins as the next free player (up to 4) when it presses a button by itself. "By itself" matters: Steam
// Input can show one real controller twice (the pad and a virtual copy), and the copy must never play player 2 with
// player 1's presses. A copy's presses always come together with the original's, so a pad only joins once it has held
// a button for kJoinSeconds while the pads already playing were untouched.
// Players keep their controller until it disconnects. Only standard C++ here, so it can be tested without the game
// (tools/test/test_players.cpp).
#pragma once

namespace ps2x_players
{
    constexpr int kPlayers = 4;
    constexpr int kPads = 16; // GLFW's joystick slots
    constexpr double kJoinSeconds = 0.08;

    struct PadInput
    {
        bool present = false;
        bool button = false; // a button or trigger is held
        bool active = false; // that, or a stick is pushed
    };

    class Assignment
    {
    public:
        // The controller of a player (0-3): a slot number, or -1.
        int pad(int player) const { return player >= 0 && player < kPlayers ? m_pad[player] : -1; }

        // Keep one player's place free of controllers (the keyboard plays them); -1: none.
        void reserve(int player)
        {
            m_reserved = player;
            if (player >= 0 && player < kPlayers)
                m_pad[player] = -1;
        }

        void update(const PadInput (&in)[kPads], double now)
        {
            bool others = false; // somebody besides player 1 is playing
            for (int p = 0; p < kPlayers; ++p)
            {
                if (m_pad[p] >= 0 && !in[m_pad[p]].present)
                {
                    m_pad[p] = -1;
                    if (p == 0)
                        m_used = false;
                }
                others = others || (p > 0 && m_pad[p] >= 0);
            }
            if (!m_used && !others)
            {
                // nobody has joined yet: the first pad to press a button, else the first one there is
                for (int j = 0; j < kPads && !m_used; ++j)
                    if (in[j].present && in[j].button)
                    {
                        m_pad[0] = j;
                        m_used = true;
                    }
                for (int j = 0; j < kPads && m_pad[0] < 0; ++j)
                    if (in[j].present)
                        m_pad[0] = j;
                return;
            }
            for (int p = 0; p < kPlayers; ++p)
                if (m_pad[p] < 0 && p != m_reserved)
                {
                    if (join(p, in, now) && p == 0)
                        m_used = true;
                    return; // one at a time, the lowest free player first
                }
        }

    private:
        bool join(int player, const PadInput (&in)[kPads], double now)
        {
            bool playing[kPads] = {};
            bool busy = false;
            for (int p : m_pad)
                if (p >= 0)
                {
                    playing[p] = true;
                    busy = busy || in[p].active;
                }
            for (int j = 0; j < kPads; ++j)
            {
                if (playing[j] || busy || !in[j].present || !in[j].button)
                {
                    m_since[j] = -1.0;
                    continue;
                }
                if (m_since[j] < 0.0)
                    m_since[j] = now;
                if (now - m_since[j] >= kJoinSeconds)
                {
                    m_pad[player] = j;
                    for (double &s : m_since)
                        s = -1.0;
                    return true;
                }
            }
            return false;
        }

        int m_pad[kPlayers] = {-1, -1, -1, -1};
        int m_reserved = -1;
        bool m_used = false; // player 1 has pressed something
        double m_since[kPads] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
    };
}
