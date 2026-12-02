#!/usr/bin/env python3
"""Keep IOP time locked to EE time.
RPC handlers, waits outside threads and guest callbacks advance the IOP clock on top of the EE-driven
budget, so IOP time ran ahead of real time: IOP timers (sound driver tempo) fired too often and SPU2
produced audio faster than it plays. runEeCycles now runs the IOP only up to the EE-derived target.
PS2X_IOP_FREE_RUN=1 restores the old behaviour. Adds "[perf] iop" (IOP Mcycles/s, cycles ahead).
Usage: iopsync_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
emu = root / "ps2xIOP/src/emulator/iop_emulator.cpp"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

s = emu.read_text()
if "g_ps2xIopCycles" not in s:
    old = "        uint64_t eeCycleCarry = 0;\n"
    assert s.count(old) == 1, "carry decl"
    s = s.replace(old, old + "        uint64_t eeTargetCycles = 0;\n", 1)
    old = "            eeCycleCarry = 0;\n"
    assert s.count(old) == 1, "carry reset"
    s = s.replace(old, old + "            eeTargetCycles = 0;\n", 1)
    old = """        m_impl->eeCycleCarry = total % 8u;
        if (iopCycles)
            m_impl->runCycles(iopCycles);"""
    assert s.count(old) == 1, "runEeCycles"
    new = """        m_impl->eeCycleCarry = total % 8u;
        static const bool s_freeRun = std::getenv("PS2X_IOP_FREE_RUN") != nullptr;
        if (s_freeRun)
        {
            if (iopCycles)
                m_impl->runCycles(iopCycles);
        }
        else
        {
            // RPC handlers and waits outside threads already spent IOP time; only run up to EE time.
            m_impl->eeTargetCycles += iopCycles;
            if (m_impl->totalCycles < m_impl->eeTargetCycles)
                m_impl->runCycles(m_impl->eeTargetCycles - m_impl->totalCycles);
        }
        ::g_ps2xIopCycles.store(m_impl->totalCycles, std::memory_order_relaxed);
        ::g_ps2xIopAhead.store(static_cast<int64_t>(m_impl->totalCycles - m_impl->eeTargetCycles), std::memory_order_relaxed);"""
    s = s.replace(old, new, 1)
    s = s.replace('#include "iop_emulator.h"\n',
                  '#include "iop_emulator.h"\n#include <atomic>\nstd::atomic<uint64_t> g_ps2xIopCycles{0};\nstd::atomic<int64_t> g_ps2xIopAhead{0};\n', 1)
    emu.write_text(s)
    print("patched", emu)
else:
    print("already patched", emu)

r = rt.read_text()
if "g_ps2xIopCycles" not in r:
    old = """                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n","""
    assert r.count(old) == 1, "perf anchor"
    r = r.replace(old, """                    {
                        extern std::atomic<uint64_t> g_ps2xIopCycles;
                        extern std::atomic<int64_t> g_ps2xIopAhead;
                        static uint64_t s_lastIop = 0u;
                        const uint64_t iop = g_ps2xIopCycles.load();
                        std::fprintf(stderr, "[perf] iop Mcycles/s=%.2f (PS2: 36.86) ahead=%lld\\n",
                                     static_cast<double>(iop - s_lastIop) / elapsed / 1e6,
                                     static_cast<long long>(g_ps2xIopAhead.load()));
                        s_lastIop = iop;
                    }
""" + old, 1)
    rt.write_text(r)
    print("patched", rt)
else:
    print("already patched", rt)
