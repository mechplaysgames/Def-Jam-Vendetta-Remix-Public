#!/usr/bin/env python3
"""A test player for automated checks (never on in normal play).

PS2X_TEST_BOT=1 adds it; it then plays only while claude_ctl/bot.txt starts with 1, so menus are left to the
scripted presses (claude_ctl/pad.txt). While on, it works the first pad: it steps towards the middle in short
bursts and throws a steady mix of strikes, kicks and grapples, which also taps its way out of holds
("TAP ANY BUTTON!"). It reads one thing from the game: the opponent's health bar (USA disc; the HUD keeps
each side's bar as current / maximum / fraction). Once the opponent is in DANGER it switches to a finisher
rhythm: grapples with quick follow-ups and held heavy strikes, which end the fight instead of trading blows.
Usage: testbot_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
pad = root / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
# an earlier version of the test player is taken out first (this one carries the marker "testbot v13")
import re
if "applyTestBot(" in s and "testbot v13" not in s:
    start = s.index("        // PS2X_TEST_BOT=1 and claude_ctl/bot.txt")
    end = s.index("        void applyScriptState(PadInputState &state)")
    s = s[:start] + s[end:]
    s = re.sub(r"\n                    applyTestBot\(state[^\n]*\);", "", s)
if "testbot v13" not in s:
    old = '''        void applyScriptState(PadInputState &state)
        {
'''
    assert s.count(old) == 1
    s = s.replace(old, '''        // PS2X_TEST_BOT=1 and claude_ctl/bot.txt "1": a button-mashing test player on the first pad (testbot_patch.py,
        // testbot v13). Def Jam Vendetta's pad: Square strike, X grapple (held: hard grapple), Triangle + direction
        // throw while grappling, L1 pin or dodge, R1 block, right stick blaze.
        // PS2X_TEST_POKE=1: claude_ctl/poke.txt holds "<hex address> <b|w|f> <value>" lines, written into EE RAM at
        // every pad read while they are in the file (test tool, for finding what a memory value does)
        void applyTestPoke(uint8_t *rdram)
        {
            static const bool s_on = [] { const char *v = std::getenv("PS2X_TEST_POKE"); return v && v[0] == '1'; }();
            struct Poke { uint32_t addr; char type; double value; };
            static std::vector<Poke> s_pokes;
            static double s_nextPoll = 0.0;
            if (!s_on || !rdram || !IsWindowReady())
                return;
            if (GetTime() >= s_nextPoll)
            {
                s_nextPoll = GetTime() + 0.25;
                std::vector<Poke> pokes;
                if (FILE *f = std::fopen("claude_ctl/poke.txt", "r"))
                {
                    unsigned addr = 0; char type = 0; double value = 0.0;
                    while (std::fscanf(f, "%x %c %lf", &addr, &type, &value) == 3)
                        if (addr + 4u <= 0x2000000u)
                            pokes.push_back({addr, type, value});
                    std::fclose(f);
                }
                if (pokes.size() != s_pokes.size())
                    std::fprintf(stderr, "[testpoke] %zu writes\\n", pokes.size());
                s_pokes = pokes;
            }
            for (const Poke &p : s_pokes)
            {
                if (p.type == 'b')
                    rdram[p.addr] = static_cast<uint8_t>(p.value);
                else if (p.type == 'w')
                {
                    const uint32_t v = static_cast<uint32_t>(p.value);
                    std::memcpy(rdram + p.addr, &v, 4);
                }
                else if (p.type == 'f')
                {
                    const float v = static_cast<float>(p.value);
                    std::memcpy(rdram + p.addr, &v, 4);
                }
            }
        }

        void applyTestBot(PadInputState &state, uint8_t *rdram)
        {
            applyTestPoke(rdram);
            static const bool s_on = [] { const char *v = std::getenv("PS2X_TEST_BOT"); return v && v[0] == '1'; }();
            static bool s_active = false;
            static double s_nextPoll = 0.0;
            if (!s_on || !IsWindowReady())
                return;
            const double now = GetTime();
            if (now >= s_nextPoll)
            {
                s_nextPoll = now + 0.25;
                const bool was = s_active;
                s_active = false;
                if (FILE *f = std::fopen("claude_ctl/bot.txt", "r"))
                {
                    s_active = std::fgetc(f) == '1';
                    std::fclose(f);
                }
                if (s_active != was)
                    std::fprintf(stderr, "[testbot] %s\\n", s_active ? "playing" : "stopped");
            }
            if (!s_active || !g_ps2xInFight.load(std::memory_order_relaxed))
                return; // only while a fight is on screen: never in the menus or on the screens after a fight
            // the health bar fractions (1 = full) of the left (P1) and right (P2) side of the HUD
            const auto bar = [&](uint32_t addr)
            {
                float f = 1.0f;
                if (rdram)
                    std::memcpy(&f, rdram + addr, sizeof(f));
                return std::isfinite(f) ? f : 1.0f;
            };
            const float opponent = bar(0x230EA4u);
            static bool s_finisher = false;
            const bool finisher = opponent < 0.05f; // only once the bar is empty ("in danger"): health recovers, so finishing early wastes the damage
            if (finisher != s_finisher)
            {
                s_finisher = finisher;
                std::fprintf(stderr, "[testbot] %s (opponent's bar %.0f%%, own %.0f%%)\\n", finisher ? "finisher" : "trading blows",
                             opponent * 100.0f, bar(0x2301CCu) * 100.0f);
            }
            // defence, timed off being hit: a strike that lands is usually the start of a string and a grab
                // often follows, so right after a hit: block strikes (R1), then reverse a grapple (L1), then block
            {
                static float s_ownLast = -1.0f;
                static double s_hitAt = -10.0;
                const float ownNow = bar(0x2301B0u);
                if (s_ownLast >= 0.0f && s_ownLast - ownNow >= 2.0f)
                    s_hitAt = now;
                s_ownLast = ownNow;
                const double since = now - s_hitAt;
                if (since >= 0.12 && since < 1.0)
                {
                    if (since < 0.45 || since >= 0.62)
                        state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnR1);
                    else if (since >= 0.5 && since < 0.57)
                        state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnL1);
                    return;
                }
            }
            // momentum (P1 HUD block +0x10, 0..100; the purple bar). Full: the right stick starts Blazin', and in
            // Blazin' a grapple + right stick is the Blazin' move, which knocks out an opponent in danger
            const float momentum = bar(0x2301C0u);
            // the opponent knocked down: a big drop of their health (a throw or slam) in one 0.3 s sample. Taunts
            // only then (a taunt in front of a standing opponent gets hit, and a hit costs momentum)
            static float s_oppLast = -1.0f;
            static double s_oppSample = 0.0, s_downAt = -10.0;
            if (now >= s_oppSample)
            {
                s_oppSample = now + 0.3;
                const float cur = bar(0x230E88u);
                if (s_oppLast >= 0.0f && s_oppLast - cur >= 12.0f)
                    s_downAt = now;
                s_oppLast = cur;
            }
            if (!finisher && momentum < 99.0f && now - s_downAt >= 0.5 && now - s_downAt < 1.4)
            {
                if (now - s_downAt < 0.65 || (now - s_downAt >= 1.0 && now - s_downAt < 1.15))
                    state.ry = 0x00; // taunt (twice) while they're down
                return;
            }
            static double s_blazeUntil = 0.0;
            const bool blazing = now < s_blazeUntil;
            if (blazing && s_blazeUntil - now > 10.0)
            {
                state.ry = 0x00; // the first 0.2 s: the flick that starts Blazin'
                return;
            }
            if (finisher)
            {
                static const uint16_t kTowards[] = {kPadBtnRight, kPadBtnLeft, kPadBtnUp, kPadBtnDown};
                uint16_t press = 0;
                if (blazing)
                {
                    // 0.7 s: grab (X), then the Blazin' move (right stick); a lift (R1) first for a downed opponent
                    const double u = std::fmod(now, 0.7);
                    if (u < 0.08) press = kPadBtnR1;
                    else if (u >= 0.15 && u < 0.23) press = kPadBtnCross;
                    else if (u >= 0.35 && u < 0.55) state.ry = 0x00;
                }
                else if (momentum >= 99.0f)
                {
                    // start Blazin' (a short flick), then the grapples above
                    state.ry = 0x00;
                    s_blazeUntil = now + 0.2 + 10.0;
                    std::fprintf(stderr, "[testbot] Blazin' (opponent in danger, momentum %.0f)\\n", momentum);
                    return;
                }
                else
                {
                    // 2 s: knock down (grab, throw one way), taunt while they're down (momentum for Blazin'), walk
                    // over to stand next to them (the way they were thrown, or back the other way every other
                    // cycle), then pin (L1) while they're down and shaking
                    static const uint16_t kAway[] = {kPadBtnLeft, kPadBtnRight, kPadBtnDown, kPadBtnUp};
                    const int c = static_cast<int>(now / 2.0);
                    const double u = now - c * 2.0;
                    const uint32_t di = static_cast<uint32_t>(c / 2) % 4u;
                    const uint16_t dir = kTowards[di];
                    const uint16_t walk = (c % 2) ? kAway[di] : dir;
                    if (u < 0.08) press = kPadBtnCross;
                    else if (u >= 0.2 && u < 0.28) press = static_cast<uint16_t>(dir | kPadBtnTriangle);
                    else if (u >= 0.5 && u < 0.65) state.ry = 0x00;
                    else if (u >= 0.75 && u < 1.05) press = walk;
                    else if (u >= 1.1 && u < 1.95 && std::fmod(u - 1.1, 0.2) < 0.08) press = kPadBtnL1;
                }
                state.buttons = static_cast<uint16_t>(state.buttons & ~press);
                return;
            }
            if (blazing)
            {
                // Blazin' with the opponent not (yet) in danger: the Blazin' move still hurts
                const double u = std::fmod(now, 0.7);
                if (u < 0.08) state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnCross);
                else if (u >= 0.2 && u < 0.4) state.ry = 0x00;
                return;
            }
            // a 2.4 s cycle: 0.4 s walking one way, then presses every 0.1 s (held 0.05 s)
            const int cycle = static_cast<int>(now / 2.4);
            const double t = now - cycle * 2.4;
            uint32_t h = static_cast<uint32_t>(cycle) * 2654435761u;
            h ^= h >> 15;
            static const uint16_t kDirs[] = {kPadBtnRight, kPadBtnLeft, kPadBtnRight, kPadBtnUp, kPadBtnDown, kPadBtnRight};
            if (t < 0.4)
            {
                state.buttons = static_cast<uint16_t>(state.buttons & ~kDirs[h % 6u]);
                return;
            }
            // two combos (a press every 0.18 s, held 0.07 s) with a step towards the opponent between them:
            // strike strings (Square, Triangle), or a grab (X) into a throw (Triangle + direction) or knees (Square)
            static const uint16_t S = kPadBtnSquare, T = kPadBtnTriangle, X = kPadBtnCross;
            static const uint16_t kCombos[][4] = {{S, S, S, 0}, {S, S, T, 0}, {T, T, S, 0}, {S, T, S, T},
                                                  {S, S, S, T}, {X, 0, T, 0}, {X, 0, S, S}, {S, S, X, T}};
            const bool second = t >= 1.3;
            if (t >= 1.15 && t < 1.4)
            {
                // between the combos: a step in, or (every other cycle) a short block (R1) for their attack, with a
                // grapple reversal (L1) at the end
                if (h % 2u == 0u)
                    state.buttons = static_cast<uint16_t>(state.buttons & ~kDirs[h % 6u]);
                else if (t < 1.32)
                    state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnR1);
                else
                    state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnL1);
                return;
            }
            const double ct = t - (second ? 1.45 : 0.4);
            const int step = static_cast<int>(ct / 0.18);
            if (ct < 0.0 || step > 3 || ct - step * 0.18 >= 0.07)
                return;
            const uint16_t *combo = kCombos[(h >> (second ? 7 : 3)) % 8u];
            uint16_t press = combo[step];
            if (press == T && step > 0 && combo[0] == X)
                press = static_cast<uint16_t>(press | kDirs[(h >> 11) % 6u]); // a throw takes a direction
            state.buttons = static_cast<uint16_t>(state.buttons & ~press);
        }

''' + old, 1)
    old = '''                    applySkipIntro(state);
                    applyScriptState(state);
'''
    assert s.count(old) == 1
    s = s.replace(old, '''                    applySkipIntro(state);
                    applyTestBot(state, runtime ? runtime->memory().getRDRAM() : nullptr);
                    applyScriptState(state);
''', 1)
    pad.write_text(s)
s = pad.read_text()
if "extern std::atomic<bool> g_ps2xInFight" not in s:
    anchor = "namespace ps2_stubs\n{"
    assert s.count(anchor) == 1
    s = s.replace(anchor, "extern std::atomic<bool> g_ps2xInFight; // gs_gpu_renderer.cpp: a fight is on screen\n" + anchor, 1)
    pad.write_text(s)
s = pad.read_text()
if "#include <cstring>" not in s:  # std::memcpy in the test player
    s = s.replace("#include <cstdio>\n", "#include <cstdio>\n#include <cstring>\n", 1)
    pad.write_text(s)
print("testbot_patch: ok")
