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
# an earlier version of the test player is taken out first (this one carries the marker "testbot v35")
import re
if "applyTestBot(" in s and "testbot v35" not in s:
    start = s.index("        // PS2X_TEST_BOT=1 and claude_ctl/bot.txt")
    # up to the end of applyTestBot only (other patches put their functions after it, e.g. cheats_patch.py)
    fn = s.index("        void applyTestBot(", start)
    end = s.index("\n        }\n", fn) + len("\n        }\n")
    while s[end] == "\n":
        end += 1
    s = s[:start] + s[end:]
    s = re.sub(r"\n                    applyTestBot\(state[^\n]*\);", "", s)
if "testbot v35" not in s:
    old = '''        void applyScriptState(PadInputState &state)
        {
'''
    assert s.count(old) == 1
    s = s.replace(old, '''        // PS2X_TEST_BOT=1 and claude_ctl/bot.txt "1": a button-mashing test player on the first pad (testbot_patch.py,
        // testbot v35). Def Jam Vendetta's pad: Square strike, X grapple (held: hard grapple), Triangle + direction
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
            {
                // a line when a fight comes on screen and when it goes (tools/test/smoke_test.sh counts them)
                static bool s_wasFight = false;
                const bool fight = g_ps2xInFight.load(std::memory_order_relaxed);
                if (s_active && fight != s_wasFight)
                    std::fprintf(stderr, "[testbot] %s\\n", fight ? "fight on screen" : "fight over");
                s_wasFight = s_active && fight;
            }
            if (!s_active || !g_ps2xInFight.load(std::memory_order_relaxed))
                return; // only while a fight is on screen: never in the menus or on the screens after a fight
            // the health bar fractions (1 = full) of the left (P1) and right (P2) side of the HUD
            // The opponent's numbers are read from player 2's HUD block (0x230E88). In a match with more than two
            // fighters (0x236210: player 3's fighter, -1 without one) the opponent is the nearest one who isn't
            // player 1's partner (0x2361E8 and 0x2361EC: the same number for partners): `foe` moves to their block.
            static uint32_t s_foe = 0;
            const uint32_t foe = s_foe;
            const auto bar = [&](uint32_t addr)
            {
                float f = 1.0f;
                if (addr >= 0x230E88u && addr < 0x231B60u)
                    addr += foe;
                if (rdram)
                    std::memcpy(&f, rdram + addr, sizeof(f));
                return std::isfinite(f) ? f : 1.0f;
            };
            static double s_foeAt = 0.0;
            if (rdram && now >= s_foeAt)
            {
                s_foeAt = now + 1.0;
                int32_t third = -1, fourth = -1;
                std::memcpy(&third, rdram + 0x236210u, 4u);
                std::memcpy(&fourth, rdram + 0x236214u, 4u);
                const bool partner = std::memcmp(rdram + 0x2361E8u, rdram + 0x2361ECu, 4u) == 0;
                float nearest = 1.0e9f;
                uint32_t best = 0;
                for (uint32_t i = 0; third >= 0 && i < (fourth >= 0 ? 3u : 2u); ++i)
                {
                    float x = 0.0f, z = 0.0f;
                    std::memcpy(&x, rdram + 0x231234u + 0xCD8u * i, 4u);
                    std::memcpy(&z, rdram + 0x23123Cu + 0xCD8u * i, 4u);
                    const float ex = x - bar(0x23055Cu), ez = z - bar(0x230564u);
                    if ((i > 0 || !partner) && ex * ex + ez * ez < nearest)
                    {
                        nearest = ex * ex + ez * ez;
                        best = i * 0xCD8u;
                    }
                }
                s_foe = best;
            }
            // Being held ("TAP ANY BUTTON"): the opponent's state flags (HUD block +0x208, 0x231090) have 0x80 while they
            // pin player 1 and 0x800 in a submission hold. Mash every face button, fast, until they let go.
            if (rdram && ((rdram[0x231090u + foe] & 0x80u) || (rdram[0x231091u + foe] & 8u)))
            {
                static double s_pinLog = 0.0;
                if (now >= s_pinLog)
                    std::fprintf(stderr, "[testbot] held: mashing\\n");
                s_pinLog = now + 2.0;
                static const uint16_t kMash[] = {kPadBtnCross, kPadBtnSquare, kPadBtnCircle, kPadBtnTriangle};
                // one frame down, one frame up, counted in the game's own frames (by the clock, presses got lost)
                const uint32_t v = g_ps2xTestVblanks.load(std::memory_order_relaxed);
                if (v & 1u)
                    state.buttons = static_cast<uint16_t>(state.buttons & ~kMash[(v >> 1) & 3u]);
                return;
            }
            const float opponent = bar(0x230EA4u);
            static bool s_finisher = false;
            // only once they're in danger: their health (P2 HUD block +0) is gone and only the recovery cap is left.
            // (Health recovers, so finishing early wastes the damage.) The bar fraction alone hovers at 5-6% there.
            // (Once there, stay with it until they've recovered an eighth of their health.)
            const bool finisher = opponent < 0.05f || (rdram && bar(0x230E90u) > 0.5f &&
                                  bar(0x230E88u) <= (s_finisher ? bar(0x230E8Cu) * 0.125f : 0.5f));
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
                if (s_oppLast >= 0.0f && (s_oppLast - cur >= 12.0f || (s_oppLast > 1.0f && cur <= 0.5f)))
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
            // the game's own Blazin' state (P1 HUD block +0x21B: 1 ready, 6 starting, 2 Blazin')
            const uint8_t blazeState = rdram ? rdram[0x2303CBu] : 0;
            const bool blazing = blazeState == 2 || blazeState == 6;
            static uint8_t s_lastBlaze = 0;
            if (blazeState != s_lastBlaze)
            {
                std::fprintf(stderr, "[testbot] blaze state %d -> %d (momentum %.0f, opponent health %.0f cap %.0f)\\n",
                             s_lastBlaze, blazeState, momentum, bar(0x230E88u), bar(0x230E90u));
                s_lastBlaze = blazeState;
            }
            if (!blazing && now < s_blazeUntil)
            {
                state.ry = 0x00; // the first 0.2 s: the flick that starts Blazin'
                return;
            }
            // Walking up to the opponent (positions: HUD block +0x3AC x, +0x3B4 z; P2 is 0xCD8 on). Which stick
            // direction is "towards" depends on the camera, so learn what each direction does and pick the best.
            // True while still walking (farther than `stopAt`).
            const float dx = bar(0x231234u) - bar(0x23055Cu), dz = bar(0x23123Cu) - bar(0x230564u);
            const float dist = std::sqrt(dx * dx + dz * dz);
            const auto walkTo = [&](float stopAt, bool away = false, bool toMiddle = false, bool sprint = false)
            {
                static const uint16_t kWalk[] = {kPadBtnRight, kPadBtnUp, kPadBtnLeft, kPadBtnDown};
                static float s_vx[4] = {0, 0, 0, 0}, s_vz[4] = {0, 0, 0, 0};
                static bool s_known[4] = {false, false, false, false};
                static uint32_t s_dir = 0;
                static double s_stepAt = 0.0;
                static float s_fromX = 0.0f, s_fromZ = 0.0f;
                static double s_blockedAt[4] = {-10.0, -10.0, -10.0, -10.0}; // walked into the ropes that way
                const float px = bar(0x23055Cu), pz = bar(0x230564u);
                // the ring's middle is 0, 0 and the ropes are about 30 away
                const float tx = toMiddle ? -px : dx, tz = toMiddle ? -pz : dz;
                const float far = std::sqrt(tx * tx + tz * tz);
                if (away ? far >= stopAt : far <= stopAt)
                    return false;
                if (now >= s_stepAt)
                {
                    if (s_stepAt > 0.0 && now - s_stepAt < 0.5)
                    {
                        const float mx = px - s_fromX, mz = pz - s_fromZ, m = std::sqrt(mx * mx + mz * mz);
                        if (m > 0.5f && m < (sprint ? 30.0f : 5.0f)) // (not a knock-back or a jump)
                        {
                            s_vx[s_dir] = mx / m;
                            s_vz[s_dir] = mz / m;
                            s_known[s_dir] = true;
                        }
                        else if (m <= 0.5f) // not getting anywhere (the ropes): try the others for a while
                        {
                            s_blockedAt[s_dir] = now;
                            s_known[s_dir] = false;
                        }
                    }
                    // the direction that points most at the opponent; one not learnt yet is tried first
                    uint32_t best = s_dir;
                    float bestDot = -2.0f;
                    for (uint32_t d = 0; d < 4u; ++d)
                    {
                        float dot = s_known[d] ? (s_vx[d] * tx + s_vz[d] * tz) / far : 2.0f;
                        if (away && s_known[d])
                            dot = -dot;
                        if (now - s_blockedAt[d] < 1.0)
                            dot -= 4.0f;
                        if (dot > bestDot) { bestDot = dot; best = d; }
                    }
                    s_dir = best;
                    s_stepAt = now + 0.25;
                    s_fromX = px;
                    s_fromZ = pz;
                }
                state.buttons = static_cast<uint16_t>(state.buttons & ~(kWalk[s_dir] | (sprint ? kPadBtnCircle : 0)));
                return true;
            };
            // the opponent in Blazin' (P2 HUD block +0x21B): one grapple of theirs can knock out even with most health
            // left, so keep away until it runs out (about 30 s), and tap the grapple reversal (L1) when they're close
            const uint8_t theirBlaze = rdram ? rdram[0x2310A3u + foe] : 0;
            if (!blazing && (theirBlaze == 2 || theirBlaze == 6))
            {
                static double s_fleeLog = 0.0;
                if (now >= s_fleeLog)
                    std::fprintf(stderr, "[testbot] opponent Blazin': keeping away (own %.0f%%)\\n", bar(0x2301CCu) * 100.0f);
                s_fleeLog = now + 2.0;
                walkTo(60.0f, true);
                if (dist < 12.0f && std::fmod(now, 0.2) < 0.08)
                    state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnL1);
                return;
            }
            // outside the ring (pins don't count there): sprint (Circle) at the ropes, which jumps back in
            if (rdram && (std::fabs(bar(0x23055Cu)) > 34.0f || std::fabs(bar(0x230564u)) > 34.0f) && std::fmod(now, 12.0) < 8.0)
            {
                walkTo(5.0f, false, true, true);
                return;
            }
            // player 1 holds somebody in a grapple (state flags at HUD block +0x20C: 0x40 and 0x400)
            const bool holding = rdram && (rdram[0x2303BCu] & 0x40u) != 0u && (rdram[0x2303BDu] & 0x04u) != 0u;
            if (blazing && !holding && walkTo(7.0f))
                return;
            // the opponent lying down (P2 HUD block +0x204, bit 7). In danger and standing, keep trading blows: only
            // waiting for the pin lets them come back
            const bool theyAreDown = rdram && (rdram[0x23108Cu + foe] & 0x80u) != 0u;
            if (finisher && (blazing || theyAreDown))
            {
                uint16_t press = 0;
                if (blazing)
                {
                    // grab (X), and only once the grapple holds the Blazin' move (a right stick flick): a flick
                    // without one is a taunt, which uses up the time
                    const double u = std::fmod(now, 0.6);
                    if (holding && u < 0.2) state.ry = 0x00;
                    else if (!holding && u < 0.08) press = kPadBtnCross;
                }
                else if (theyAreDown)
                {
                    // near the ropes a pin is broken at once (the ring's middle is 0, 0 and the ropes are about 30 away)
                    const float ox = std::fabs(bar(0x231234u)), oz = std::fabs(bar(0x23123Cu));
                    const bool ropes = ox > 22.0f || oz > 22.0f;
                    if (blazeState == 1 || momentum >= 99.0f)
                    {
                        // start Blazin' (a 0.2 s flick every 0.5 s; the game takes it once the full bar has set state
                        // 1), then the walk and grapples above. Only while they're down: otherwise they climb out of
                        // the ring and wait until it is over
                        if (now >= s_blazeUntil + 0.3)
                        {
                            s_blazeUntil = now + 0.2;
                            state.ry = 0x00;
                            std::fprintf(stderr, "[testbot] Blazin' (opponent in danger, momentum %.0f)\\n", momentum);
                        }
                        return;
                    }
                    // (the game's own tip: a pin that comes too early gives them momentum. Wait until the health they
                    // can recover to is low)
                    const float recoverTo = bar(0x230E90u) / std::max(bar(0x230E8Cu), 1.0f);
                    if (recoverTo > 0.15f && (ropes || momentum >= 55.0f || recoverTo > 0.35f))
                    {
                        if (std::fmod(now, 0.6) < 0.2)
                            state.ry = 0x00; // taunt over them, for the rest of the bar
                        return;
                    }
                    if (dist > 22.0f && walkTo(5.0f))
                        return;
                    // step in, let go of the direction, then pin (L1 with a direction is a dodge)
                    const double u = std::fmod(now, 0.6);
                    if (u < 0.3)
                    {
                        walkTo(4.0f);
                        return;
                    }
                    if (u >= 0.4 && u < 0.52)
                        press = kPadBtnL1;
                }
                state.buttons = static_cast<uint16_t>(state.buttons & ~press);
                return;
            }
            if (blazing)
            {
                // Blazin' with the opponent not (yet) in danger: the Blazin' move still hurts
                const double u = std::fmod(now, 0.6);
                if (holding && u < 0.2) state.ry = 0x00;
                else if (!holding && u < 0.08) state.buttons = static_cast<uint16_t>(state.buttons & ~kPadBtnCross);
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
if "g_ps2xTestVblanks; //" not in s:
    first = "extern std::atomic<bool> g_ps2xInFight; // gs_gpu_renderer.cpp: a fight is on screen\n"
    assert s.count(first) == 1
    s = s.replace(first, first + "extern std::atomic<uint32_t> g_ps2xTestVblanks; // gs_cpu_backend.cpp: vertical blanks so far (fasttest_patch.py)\n")
    pad.write_text(s)
s = pad.read_text()
if "#include <cstring>" not in s:  # std::memcpy in the test player
    s = s.replace("#include <cstdio>\n", "#include <cstdio>\n#include <cstring>\n", 1)
    pad.write_text(s)
print("testbot_patch: ok")
