#!/usr/bin/env python3
"""Debug aids for unattended testing.
- claude_ctl/peek.txt "<seq> <addr> <words> [repeats] [interval_s]": appends EE RAM words to claude_ctl/peek_<seq>.txt.
- Timer reads: the first 40 T0/T1 COUNT reads log the last guest call target and caller ("[t0read]").
Usage: peek_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
root = Path(sys.argv[1]) / "ps2xRuntime"
rt = root / "src/lib/ps2_runtime.cpp"
mem = root / "src/lib/ps2_memory.cpp"
s = rt.read_text()
if "claude_ctl/peek.txt" not in s:
    anchor = "std::atomic<bool> g_ps2xCallProfOn{false};\n"
    assert s.count(anchor) == 1
    s = s.replace(anchor, anchor + "uint32_t g_ps2xLastCallTarget = 0, g_ps2xLastCallSource = 0;\n", 1)
    old = "    if (isCall && g_ps2xCallProfOn.load(std::memory_order_relaxed) && targetPc < 0x400000u)\n"
    assert s.count(old) == 1
    s = s.replace(old, "    if (isCall)\n    {\n        g_ps2xLastCallTarget = targetPc;\n        g_ps2xLastCallSource = sourcePc;\n    }\n" + old, 1)
    old = "        ps2xCallProfPoll();\n"
    assert s.count(old) == 1
    s = s.replace(old, old + r'''        {
            struct Peek { long seq; uint32_t addr; int words; int left; double interval; double next; };
            static std::vector<Peek> s_peeks;
            static double s_nextPoll = 0.0;
            static long s_lastSeq = -1;
            static bool s_primed = false;
            const double now = GetTime();
            if (now >= s_nextPoll)
            {
                s_nextPoll = now + 0.1;
                long seq = -1;
                unsigned addr = 0;
                int words = 4, repeats = 1;
                double interval = 1.0;
                if (FILE *f = std::fopen("claude_ctl/peek.txt", "r"))
                {
                    if (std::fscanf(f, "%ld %x %d %d %lf", &seq, &addr, &words, &repeats, &interval) < 2)
                        seq = -1;
                    std::fclose(f);
                }
                if (!s_primed)
                    s_primed = true;
                else if (seq > s_lastSeq)
                    s_peeks.push_back(Peek{seq, addr & 0x1FFFFFCu, std::min(std::max(words, 1), 1024),
                                           std::min(std::max(repeats, 1), 10000), std::max(interval, 0.0), now});
                s_lastSeq = std::max(s_lastSeq, seq);
            }
            const uint8_t *ram = m_memory.getRDRAM();
            for (Peek &p : s_peeks)
            {
                if (p.left <= 0 || now < p.next)
                    continue;
                p.next = now + p.interval;
                --p.left;
                char name[64];
                std::snprintf(name, sizeof(name), "claude_ctl/peek_%ld.txt", p.seq);
                if (FILE *f = std::fopen(name, "a"))
                {
                    std::fprintf(f, "t=%.3f", now);
                    for (int i = 0; i < p.words; ++i)
                    {
                        uint32_t v = 0;
                        const uint32_t a = (p.addr + 4u * i) & 0x1FFFFFCu;
                        std::memcpy(&v, ram + a, 4);
                        std::fprintf(f, "%s%08x", (i % 8) ? " " : "\n  ", v);
                    }
                    std::fprintf(f, "\n");
                    std::fclose(f);
                }
            }
        }
''', 1)
    rt.write_text(s); print("patched", rt)
m = mem.read_text()
if "[t0read]" not in m:
    old = """        case kEeTimerCountOffset:
            return timer.count & 0xFFFFu;
        case kEeTimerModeOffset:
            return timer.mode & (kEeTimerModeConfigMask | kEeTimerModeStatusMask);"""
    assert m.count(old) == 1
    m = m.replace(old, """        case kEeTimerCountOffset:
        {
            extern uint32_t g_ps2xLastCallTarget, g_ps2xLastCallSource;
            static int s_logged = 0;
            if (timerIndex < 2u && s_logged < 40)
            {
                ++s_logged;
                std::fprintf(stderr, "[t0read] T%zu count=%u in func %06x (called from %06x)\\n", timerIndex,
                             timer.count & 0xFFFFu, g_ps2xLastCallTarget, g_ps2xLastCallSource);
            }
            return timer.count & 0xFFFFu;
        }
        case kEeTimerModeOffset:
            return timer.mode & (kEeTimerModeConfigMask | kEeTimerModeStatusMask);""", 1)
    mem.write_text(m); print("patched", mem)
