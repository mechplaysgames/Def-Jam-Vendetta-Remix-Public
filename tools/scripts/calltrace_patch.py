#!/usr/bin/env python3
"""PS2X_CALL_TRACE=1: log the next 400000 guest function calls ("[call] source -> target") once the game
reads a chosen disc sector (PS2X_CALL_TRACE_LBN, default 0x3328a = first sector of INTRO.MPC), to see
which checks the movie player runs before abandoning a movie.
Usage: calltrace_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1]) / "ps2xRuntime"
rt = root / "src/lib/ps2_runtime.cpp"
cd = root / "src/lib/Kernel/Stubs/CD.cpp"

s = rt.read_text()
if "g_ps2xCallTraceBudget" not in s:
    anchor = "bool PS2Runtime::dispatchGuestBranch(uint8_t *rdram,\n"
    assert s.count(anchor) == 1
    s = s.replace(anchor, "std::atomic<int> g_ps2xCallTraceBudget{0};\n\n" + anchor, 1)
    old = """    if (!isCall)
    {
        if (!hasFunction(targetPc))
        {
            reportMissingFunction(rdram, ctx, targetPc, sourcePc, kind, debugName);
        }
"""
    assert s.count(old) == 1, "dispatch anchor"
    s = s.replace(old, """    if (isCall && g_ps2xCallTraceBudget.load(std::memory_order_relaxed) > 0)
    {
        g_ps2xCallTraceBudget.fetch_sub(1, std::memory_order_relaxed);
        std::fprintf(stderr, "[call] %06x -> %06x a0=%x a1=%x a2=%x\\n", sourcePc, targetPc, getRegU32(ctx, 4), getRegU32(ctx, 5),
                     getRegU32(ctx, 6));
    }
""" + old, 1)
    rt.write_text(s)
    print("patched", rt)
else:
    print("already patched", rt)

c = cd.read_text()
if "PS2X_CALL_TRACE" not in c:
    old = """        const uint32_t traceRa = getRegU32(ctx, 31);
        sceCdReadSync(rdram, ctx, runtime);
"""
    assert c.count(old) == 1, "sceCdRead anchor"
    c = c.replace(old, old + """        {
            static const bool s_callTrace = std::getenv("PS2X_CALL_TRACE") != nullptr;
            static const uint32_t s_callTraceLbn = []()
            {
                const char *v = std::getenv("PS2X_CALL_TRACE_LBN");
                return v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 0)) : 0x3328au;
            }();
            static bool s_started = false;
            if (s_callTrace && !s_started && traceLbn == s_callTraceLbn)
            {
                s_started = true;
                std::cerr << "[call] trace started at lbn 0x" << std::hex << traceLbn << std::dec << std::endl;
                ::g_ps2xCallTraceBudget.store(400000);
            }
        }
""", 1)
    c = "#include <atomic>\nextern std::atomic<int> g_ps2xCallTraceBudget; // ps2_runtime.cpp, PS2X_CALL_TRACE\n" + c
    cd.write_text(c)
    print("patched", cd)
else:
    print("already patched", cd)
