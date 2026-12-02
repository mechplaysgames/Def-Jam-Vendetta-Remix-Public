#!/usr/bin/env python3
"""On-demand guest call profile. Writing "<seq> <seconds>" to claude_ctl/prof.txt while the game runs counts
every guest function call for that many seconds and writes the most called functions (calls/s, and the
most common caller) to claude_ctl/prof_<seq>.txt. Used to find which code runs too often.
Usage: callprof_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
rt = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = rt.read_text()
if "g_ps2xCallProfOn" not in s:
    anchor = "bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,\n"
    assert s.count(anchor) == 1
    s = s.replace(anchor, """std::atomic<bool> g_ps2xCallProfOn{false};
static constexpr uint32_t kCallProfWords = 0x400000u >> 2; // code below 4 MB
static uint32_t g_ps2xCallProfCount[kCallProfWords];
static uint32_t g_ps2xCallProfCaller[kCallProfWords];

static void ps2xCallProfPoll()
{
    static double s_nextPoll = 0.0, s_end = 0.0;
    static long s_lastSeq = -1, s_activeSeq = -1;
    static bool s_primed = false;
    const double now = GetTime();
    if (s_activeSeq >= 0 && now >= s_end)
    {
        g_ps2xCallProfOn.store(false);
        const double seconds = now - (s_end - 0.0) + 0.0;
        (void)seconds;
        std::vector<std::pair<uint32_t, uint32_t>> top;
        for (uint32_t i = 0; i < kCallProfWords; ++i)
            if (g_ps2xCallProfCount[i])
                top.emplace_back(g_ps2xCallProfCount[i], i << 2);
        std::sort(top.begin(), top.end(), [](auto &a, auto &b) { return a.first > b.first; });
        char name[64];
        std::snprintf(name, sizeof(name), "claude_ctl/prof_%ld.txt", s_activeSeq);
        if (FILE *f = std::fopen(name, "w"))
        {
            static double s_len = 1.0;
            for (size_t i = 0; i < top.size() && i < 400; ++i)
                std::fprintf(f, "%06x %10u caller=%06x\\n", top[i].second, top[i].first,
                             g_ps2xCallProfCaller[top[i].second >> 2]);
            std::fclose(f);
        }
        s_activeSeq = -1;
    }
    if (now < s_nextPoll)
        return;
    s_nextPoll = now + 0.1;
    long seq = -1;
    double len = 2.0;
    if (FILE *f = std::fopen("claude_ctl/prof.txt", "r"))
    {
        if (std::fscanf(f, "%ld %lf", &seq, &len) < 1)
            seq = -1;
        std::fclose(f);
    }
    if (!s_primed)
        s_primed = true;
    else if (seq > s_lastSeq && s_activeSeq < 0)
    {
        std::memset(g_ps2xCallProfCount, 0, sizeof(g_ps2xCallProfCount));
        s_activeSeq = seq;
        s_end = now + std::max(0.2, std::min(len, 30.0));
        g_ps2xCallProfOn.store(true);
    }
    s_lastSeq = std::max(s_lastSeq, seq);
}

""" + anchor, 1)
    old = "    if (isCall && g_ps2xCallTraceBudget.load(std::memory_order_relaxed) > 0)\n"
    assert s.count(old) == 1
    s = s.replace(old, """    if (isCall && g_ps2xCallProfOn.load(std::memory_order_relaxed) && targetPc < 0x400000u)
    {
        ++g_ps2xCallProfCount[targetPc >> 2];
        g_ps2xCallProfCaller[targetPc >> 2] = sourcePc;
    }
""" + old, 1)
    old = """        {
            static const char *s_shots = std::getenv("PS2X_SHOTS");"""
    assert s.count(old) == 1
    s = s.replace(old, "        ps2xCallProfPoll();\n" + old, 1)
    rt.write_text(s); print("patched", rt)
