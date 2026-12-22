// Checks for tools/input/ps2x_players.h. Build and run: g++ -std=c++17 -o /tmp/tp tools/test/test_players.cpp && /tmp/tp
#include "../input/ps2x_players.h"
#include <cstdio>

using namespace ps2x_players;

static int g_failed = 0;
static void check(const char *what, const Assignment &a, int p1, int p2, int p3 = -1, int p4 = -1)
{
    const bool ok = a.pad(0) == p1 && a.pad(1) == p2 && a.pad(2) == p3 && a.pad(3) == p4;
    std::printf("%s  %s (players: %d %d %d %d)\n", ok ? "ok  " : "FAIL", what, a.pad(0), a.pad(1), a.pad(2), a.pad(3));
    g_failed += ok ? 0 : 1;
}

struct Rig
{
    Assignment a;
    PadInput in[kPads];
    double now = 0.0;
    void plug(int j, bool on) { in[j] = PadInput{on, false, false}; }
    void hold(int j, bool on) { in[j].button = in[j].active = on; }
    void run(double seconds) // the game reads the pads 60 times a second
    {
        for (const double end = now + seconds; now < end; now += 1.0 / 60.0)
            a.update(in, now);
    }
    void tap(int j, double seconds = 0.15) { hold(j, true); run(seconds); hold(j, false); run(0.1); }
};

int main()
{
    {
        Rig r;
        r.run(0.1);
        check("no controllers", r.a, -1, -1);
        r.plug(1, true);
        r.run(0.1);
        check("one controller, not touched", r.a, 1, -1);
        for (int i = 0; i < 20; ++i)
            r.tap(1);
        check("one controller, played", r.a, 1, -1);
        r.plug(1, false);
        r.run(0.1);
        check("unplugged", r.a, -1, -1);
        r.plug(3, true);
        r.tap(3);
        check("back in another slot", r.a, 3, -1);
    }
    {
        Rig r;
        r.plug(0, true);
        r.plug(1, true);
        r.tap(0);
        check("two controllers, only the first used", r.a, 0, -1);
        r.tap(1);
        check("the second joins", r.a, 0, 1);
        r.hold(0, true);
        r.tap(1);
        check("both pressing", r.a, 0, 1);
        r.plug(0, false);
        r.tap(1);
        check("player 1 unplugged: player 2 stays player 2", r.a, -1, 1);
        r.plug(0, true);
        r.run(0.2);
        r.tap(0);
        check("player 1 is back", r.a, 0, 1);
        r.plug(1, false);
        r.run(0.1);
        check("player 2 unplugged", r.a, 0, -1);
        r.plug(1, true);
        r.tap(1);
        check("player 2 is back", r.a, 0, 1);
    }
    {
        Rig r;
        r.plug(0, true);
        r.plug(1, true);
        r.tap(1);
        check("whoever presses first is player 1", r.a, 1, -1);
        r.tap(0);
        check("and the other one player 2", r.a, 1, 0);
    }
    {
        Rig r; // slot 2 is Steam Input's copy of slot 0, up to two frames late
        r.plug(0, true);
        r.plug(2, true);
        for (int i = 0; i < 50; ++i)
        {
            r.hold(0, true);
            r.run(0.03);
            r.hold(2, true);
            r.run(0.1);
            r.hold(0, false);
            r.run(0.03);
            r.hold(2, false);
            r.run(0.05);
        }
        check("a copy of player 1's controller never joins", r.a, 0, -1);
        r.in[0].active = true; // the stick, which the copy turns into d-pad presses
        r.hold(2, true);
        r.run(1.0);
        check("not from the stick either", r.a, 0, -1);
        r.in[0].active = false;
        r.hold(2, false);
        r.plug(1, true);
        r.tap(1);
        check("a real second controller still does", r.a, 0, 1);
        r.plug(0, false);
        r.plug(2, false);
        r.plug(3, true); // a copy of player 2's controller
        r.hold(1, true);
        r.hold(3, true);
        r.run(1.0);
        check("a copy of player 2's controller does not become player 1", r.a, -1, 1);
    }
    {
        Rig r;
        for (int j = 0; j < 5; ++j)
            r.plug(j, true);
        r.tap(3);
        r.tap(0);
        r.tap(2);
        check("three players", r.a, 3, 0, 2);
        r.tap(1);
        r.tap(4);
        check("four players, a fifth pad stays out", r.a, 3, 0, 2, 1);
        r.plug(0, false);
        r.run(0.1);
        check("player 2 unplugged: the others stay", r.a, 3, -1, 2, 1);
        r.tap(4);
        check("the spare pad takes the free place", r.a, 3, 4, 2, 1);
        r.plug(3, false);
        r.tap(2);
        check("player 1 unplugged, player 3 pressing", r.a, -1, 4, 2, 1);
        r.plug(3, true);
        r.tap(3);
        check("player 1 is back", r.a, 3, 4, 2, 1);
    }
    {
        Rig r;
        r.a.reserve(1);
        for (int j = 0; j < 3; ++j)
            r.plug(j, true);
        r.tap(1);
        r.tap(0);
        check("the keyboard is player 2: the second pad is player 3", r.a, 1, -1, 0);
        r.tap(2);
        check("and the third is player 4", r.a, 1, -1, 0, 2);
    }
    std::printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
