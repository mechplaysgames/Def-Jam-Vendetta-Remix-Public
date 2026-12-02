#!/usr/bin/env python3
"""Scripted pad input for unattended testing. While the game runs, lines appended to claude_ctl/pad.txt
press pad 1 buttons: "<seq> <button[+button...]> <hold_ms> [gap_ms]" (buttons: up down left right cross
circle square triangle l1 r1 l2 r2 start select, or "wait"). Each seq number runs once, in order.
Usage: padscript_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
pad = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "claude_ctl/pad.txt" not in s:
    old = "        void applyKeyboardState(PadInputState &state, bool allowAnalog)\n"
    assert s.count(old) == 1
    helper = r'''        void applyScriptState(PadInputState &state)
        {
            struct Step { uint16_t mask; double hold; double gap; };
            static std::vector<Step> s_queue;
            static size_t s_pos = 0;
            static long s_lastSeq = -1;
            static double s_nextPoll = 0.0;
            static double s_stepStart = -1.0;
            if (!IsWindowReady())
                return;
            const double now = GetTime();
            if (now >= s_nextPoll)
            {
                s_nextPoll = now + 0.1;
                std::ifstream in("claude_ctl/pad.txt");
                std::string line;
                while (std::getline(in, line))
                {
                    std::istringstream ls(line);
                    long seq = -1;
                    std::string names;
                    double hold = 100.0, gap = 150.0;
                    if (!(ls >> seq >> names) || seq <= s_lastSeq)
                        continue;
                    ls >> hold >> gap;
                    s_lastSeq = seq;
                    uint16_t mask = 0;
                    std::istringstream ns(names);
                    std::string n;
                    static const std::pair<const char *, uint16_t> kNames[] = {
                        {"up", kPadBtnUp}, {"down", kPadBtnDown}, {"left", kPadBtnLeft}, {"right", kPadBtnRight},
                        {"cross", kPadBtnCross}, {"circle", kPadBtnCircle}, {"square", kPadBtnSquare},
                        {"triangle", kPadBtnTriangle}, {"l1", kPadBtnL1}, {"r1", kPadBtnR1}, {"l2", kPadBtnL2},
                        {"r2", kPadBtnR2}, {"start", kPadBtnStart}, {"select", kPadBtnSelect}};
                    while (std::getline(ns, n, '+'))
                        for (const auto &kv : kNames)
                            if (n == kv.first)
                                mask |= kv.second;
                    s_queue.push_back(Step{mask, hold / 1000.0, gap / 1000.0});
                }
            }
            if (s_pos >= s_queue.size())
                return;
            if (s_stepStart < 0.0)
                s_stepStart = now;
            const Step &step = s_queue[s_pos];
            const double t = now - s_stepStart;
            if (t < step.hold)
                state.buttons = static_cast<uint16_t>(state.buttons & ~step.mask);
            else if (t >= step.hold + step.gap)
            {
                ++s_pos;
                s_stepStart = -1.0;
            }
        }

'''
    s = s.replace(old, helper + old, 1)
    old = "                    applyKeyboardState(state, portState.analogMode);\n"
    assert s.count(old) == 1
    s = s.replace(old, old + "                    applyScriptState(state);\n", 1)
    if "#include <vector>" not in s:
        s = s.replace("#include <atomic>\n", "#include <atomic>\n#include <vector>\n", 1)
    pad.write_text(s); print("patched", pad)
