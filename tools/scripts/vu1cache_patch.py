#!/usr/bin/env python3
"""VU1 speed-up, part 1: stop throwing away the decoded microcode.

Every VIF MPG upload bumped the VU1 code generation, and the interpreter then
re-decoded all 2048 instruction pairs on its next run. Def Jam Vendetta
re-uploads the same microcode constantly (thousands of VU1 runs per second in a
fight), so most VU1 time went into decoding.
  * MPG only marks the code modified when the uploaded bytes actually differ;
  * the decode cache is filled lazily, one pair at a time, per code generation.
PS2X_PERF_LOG reports how many full-cache invalidations still happen.
Usage: vu1cache_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
vif = root / "ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp"
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"

v = vif.read_text()
old = ("                    std::memcpy(m_vu1Code + destAddr, data + pos, copyBytes);\n"
       "                    markVU1CodeModified();\n")
if old in v:
    v = v.replace(old,
        "                    if (std::memcmp(m_vu1Code + destAddr, data + pos, copyBytes) != 0)\n"
        "                    {\n"
        "                        std::memcpy(m_vu1Code + destAddr, data + pos, copyBytes);\n"
        "                        markVU1CodeModified();\n"
        "                    }\n", 1)
    vif.write_text(v)
    print("patched", vif)

h = hdr.read_text()
if "m_decodedPairGeneration" not in h:
    old = "    std::array<DecodedInstructionPair, kMaxDecodedPairs> m_decodedCodeCache{};\n"
    assert h.count(old) == 1
    h = h.replace(old, old + "    std::array<uint64_t, kMaxDecodedPairs> m_decodedPairGeneration{}; // generation + 1 when decoded\n", 1)
    hdr.write_text(h)
    print("patched", hdr)

c = core.read_text()
if "m_decodedPairGeneration" not in c:
    old = ("    const uint32_t pairCount = std::min<uint32_t>(codeSize / 8u, kMaxDecodedPairs);\n"
           "    for (uint32_t i = 0; i < pairCount; ++i)\n"
           "        m_decodedCodeCache[i] = decodeInstructionPair(vuCode, i * 8u);\n")
    assert c.count(old) == 1, "rebuild loop"
    c = c.replace(old,
        "    // pairs are decoded lazily in getDecodedInstructionPairForPc\n"
        "    (void)vuCode;\n"
        "    {\n"
        "        extern std::atomic<uint64_t> g_ps2xVu1CacheRebuilds;\n"
        "        g_ps2xVu1CacheRebuilds.fetch_add(1u, std::memory_order_relaxed);\n"
        "    }\n", 1)
    old = ("    return m_decodedCodeCache[pairIndex];\n"
           "}\n")
    assert c.count(old) == 1, "cache return"
    c = c.replace(old,
        "    if (m_decodedPairGeneration[pairIndex] != generation + 1u)\n"
        "    {\n"
        "        m_decodedCodeCache[pairIndex] = decodeInstructionPair(vuCode, pc);\n"
        "        m_decodedPairGeneration[pairIndex] = generation + 1u;\n"
        "    }\n"
        "    return m_decodedCodeCache[pairIndex];\n"
        "}\n", 1)
    c = c.replace("void VU1Interpreter::rebuildDecodedCodeCache(",
                  "std::atomic<uint64_t> g_ps2xVu1CacheRebuilds{0};\n\nvoid VU1Interpreter::rebuildDecodedCodeCache(", 1)
    if "#include <atomic>" not in c:
        c = "#include <atomic>\n" + c
    core.write_text(c)
    print("patched", core)

rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
r = rt.read_text()
if "g_ps2xVu1CacheRebuilds" not in r:
    old = '                    std::fprintf(stderr, "[perf] vu1 time=%.1f%% calls/s=%.0f\\n",\n'
    assert r.count(old) == 1, "vu1 perf line (run vu1time_patch.py first)"
    r = r.replace(old,
        '                    extern std::atomic<uint64_t> g_ps2xVu1CacheRebuilds;\n'
        '                    static uint64_t s_lastRebuilds = 0u;\n'
        '                    const uint64_t rebuilds = g_ps2xVu1CacheRebuilds.load();\n'
        '                    std::fprintf(stderr, "[perf] vu1 code invalidations/s=%.0f\\n", static_cast<double>(rebuilds - s_lastRebuilds) / elapsed);\n'
        '                    s_lastRebuilds = rebuilds;\n' + old, 1)
    rt.write_text(r)
    print("patched", rt)
