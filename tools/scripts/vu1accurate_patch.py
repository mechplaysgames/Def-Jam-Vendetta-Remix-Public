#!/usr/bin/env python3
"""Per-program VU1 pipeline accuracy (fixes the Da Bridge sky).

The translated VU1 code and the fast interpreter write results at once and never
stall, so MAC-flag / Q timing differs from the real pipeline. One microprogram
(the Da Bridge sky, image ae063ec5122699e0 entry 0x60) depends on that timing and
drew the sky as diagonal streaks. tools/vu1aot/gen_vu1_aot.py marks such programs
`accurate`; this patch makes the runtime honour the mark per program run:

* g_ps2xVuAccBits  (1 exact FMAC results, 2 always compute flags, 4 pipeline latency);
  PS2X_VU1_ACCURATE=1 sets all three for every program (slow).
* g_ps2xVuRunAccurate: set by the AOT lookup for a marked program; that run uses
  the interpreter with pipeline latency.
* claude_ctl/vu.txt "<bits> <hexmask>": change bits / flip programs while running.

usage: vu1accurate_patch.py <PS2Recomp root>   (idempotent; run after vu1aot_patch.py)
"""
import sys, pathlib
root = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib"

def patch(path, edits):
    s = path.read_text()
    if "g_ps2xVuAccBits" in s:
        print(f"[vu1accurate] {path.name}: already patched"); return
    for old, new, count in edits:
        if s.count(old) < count:
            sys.exit(f"[vu1accurate] {path.name}: anchor not found: {old[:60]!r}")
        s = s.replace(old, new)
    path.write_text(s); print(f"[vu1accurate] {path.name}: patched")

BIT = "(g_ps2xVuAccBits.load(std::memory_order_relaxed) & %du)"
patch(root / "vu/ps2_vu1_core.cpp", [
    ("void VU1Interpreter::normalizeFmacResult(float *result, uint8_t dest,",
     'std::atomic<uint32_t> g_ps2xVuAccBits{std::getenv("PS2X_VU1_ACCURATE") ? 7u : 0u};\n'
     "std::atomic<uint32_t> g_ps2xVuAccMask{0u}; // AOT program indexes whose accurate/fast choice is flipped\n"
     "bool g_ps2xVuRunAccurate = false;       // set per program start by the AOT lookup\n\n"
     "void VU1Interpreter::normalizeFmacResult(float *result, uint8_t dest,", 1),
    ('static const bool s_accurate = std::getenv("PS2X_VU1_ACCURATE") != nullptr;',
     "const bool s_accurate = " + BIT % 1 + " != 0u;", 1),
    ("if (!m_codeReadsFlags && m_decodedCodeCacheValid)",
     "if (!m_codeReadsFlags && m_decodedCodeCacheValid && " + BIT % 2 + " == 0u)", 2),
    ('static const bool s_vu1FastResults = std::getenv("PS2X_VU1_ACCURATE") == nullptr;',
     "#define s_vu1FastResults (!g_ps2xVuRunAccurate && " + BIT % 4 + " == 0u)", 1),
    ("        bool ranNative = false;\n        const bool finished = ps2xVu1AotRun(",
     "        bool ranNative = false;\n        g_ps2xVuRunAccurate = false;\n        const bool finished = ps2xVu1AotRun(", 1),
])
patch(root / "ps2_runtime.cpp", [
    ('// claude_ctl/skip.txt "<seq> pc,pc,..."',
     "extern std::atomic<uint32_t> g_ps2xVuAccBits; // ps2_vu1_core.cpp\n"
     "extern std::atomic<uint32_t> g_ps2xVuAccMask;\n"
     '// claude_ctl/skip.txt "<seq> pc,pc,..."', 1),
    ('                if (FILE *f = std::fopen("claude_ctl/skip.txt", "r"))',
     '                if (FILE *vf = std::fopen("claude_ctl/vu.txt", "r"))\n'
     "                {\n"
     "                    unsigned bits = 0, mask = 0;\n"
     '                    const int got = std::fscanf(vf, "%u %x", &bits, &mask);\n'
     "                    if (got >= 1 && (bits != g_ps2xVuAccBits.load() || mask != g_ps2xVuAccMask.load()))\n"
     "                    {\n"
     "                        g_ps2xVuAccBits.store(bits);\n"
     "                        g_ps2xVuAccMask.store(mask);\n"
     '                        std::fprintf(stderr, "[vu] accuracy bits=%u mask=%#x\\n", bits, mask);\n'
     "                    }\n"
     "                    std::fclose(vf);\n"
     "                }\n"
     '                if (FILE *f = std::fopen("claude_ctl/skip.txt", "r"))', 1),
])
