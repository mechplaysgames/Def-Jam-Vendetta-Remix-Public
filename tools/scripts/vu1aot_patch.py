#!/usr/bin/env python3
"""Hook ahead-of-time translated VU1 programs into the interpreter.

* VU1Interpreter gets `friend struct Vu1Aot;` (the generated code drives it).
* VU1Interpreter::execute() asks ps2xVu1AotRun() first; when the VU1 code memory
  holds a translated program at the entry pc, the native version runs and the
  interpreter only takes over if it leaves translated code (unknown JR target).
* PS2X_VU1_DUMP=1 additionally saves up to 3 register/data snapshots per entry
  point (vu1_dump/ctx_*.bin) for offline verification of the translation.
* CMake compiles src/lib/vu/vu1_aot_generated.cpp (written by
  tools/vu1aot/gen_vu1_aot.py; an empty one is created if missing).
* PS2X_PERF_LOG shows how many VU1 programs ran natively.
PS2X_VU1_NO_AOT=1 (or PS2X_VU1_ACCURATE=1) turns native VU1 code off.
Run after vu1dump_patch.py.  Usage: vu1aot_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
cmake = root / "ps2xRuntime/CMakeLists.txt"
gen = root / "ps2xRuntime/src/lib/vu/vu1_aot_generated.cpp"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

h = hdr.read_text()
if "friend struct Vu1Aot;" not in h:
    old = "class VU1Interpreter\n{\npublic:\n"
    assert h.count(old) == 1
    h = h.replace(old, "class VU1Interpreter\n{\n    friend struct Vu1Aot;\npublic:\n", 1)
    hdr.write_text(h)
    print("patched", hdr)

c = core.read_text()
if "ps2xVu1AotRun" not in c:
    helper = r'''
void ps2xVu1DumpContext(uint64_t generation, uint32_t pc, const VU1State &state, uint32_t workingClip,
                        const uint8_t *data, uint32_t dataSize)
{
    if (!vu1DumpEnabled() || !data)
        return;
    Vu1DumpState &d = vu1Dump();
    std::lock_guard<std::mutex> lock(d.mutex);
    if (generation != d.generation)
        return; // image hash not known for this generation
    static std::map<std::pair<uint64_t, uint32_t>, int> taken;
    int &n = taken[{d.hash, pc}];
    if (n >= 3)
        return;
    char name[96];
    std::snprintf(name, sizeof(name), "vu1_dump/ctx_%016llx_%04x_%d.bin", static_cast<unsigned long long>(d.hash), pc, n);
    ++n;
    if (FILE *f = std::fopen(name, "wb"))
    {
        const uint32_t header[4] = {0x31555643u /*'CVU1'*/, static_cast<uint32_t>(sizeof(VU1State)), dataSize, workingClip};
        std::fwrite(header, 1, sizeof(header), f);
        std::fwrite(&state, 1, sizeof(VU1State), f);
        std::fwrite(data, 1, dataSize, f);
        std::fclose(f);
    }
}

bool ps2xVu1AotRun(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                   uint64_t generation, uint32_t pc, bool *ranNative); // vu1_aot_generated.cpp
std::atomic<uint64_t> g_ps2xVu1AotRuns{0};

'''
    anchor = "void VU1Interpreter::execute(uint8_t *vuCode, uint32_t codeSize,"
    assert c.count(anchor) == 1
    c = c.replace(anchor, helper + anchor, 1)
    old = ("    m_state.vf[0][3] = 1.0f;\n"
           "    run(vuCode, codeSize, vuData, dataSize, gs, memory, maxCycles);\n"
           "}\n\nvoid VU1Interpreter::resume(")
    assert c.count(old) == 1, "execute tail"
    c = c.replace(old,
        "    m_state.vf[0][3] = 1.0f;\n"
        "    if (m_unit == Unit::VU1 && memory && vuCode == memory->getVU1Code())\n"
        "    {\n"
        "        const uint64_t generation = memory->getVU1CodeGeneration();\n"
        "        ps2xVu1DumpContext(generation, m_state.pc, m_state, m_workingClip, vuData, dataSize);\n"
        "        m_activeVuData = vuData;\n"
        "        m_activeVuDataSize = dataSize;\n"
        "        m_activeGs = &gs;\n"
        "        m_activeMemory = memory;\n"
        "        bool ranNative = false;\n"
        "        const bool finished = ps2xVu1AotRun(*this, vuCode, codeSize, vuData, dataSize, generation, m_state.pc, &ranNative);\n"
        "        if (ranNative)\n"
        "            g_ps2xVu1AotRuns.fetch_add(1u, std::memory_order_relaxed);\n"
        "        if (finished)\n"
        "        {\n"
        "            m_state.ebit = false;\n"
        "            m_state.haltAfterDelaySlot = false;\n"
        "            m_pendingHaltD = false;\n"
        "            m_pendingHaltT = false;\n"
        "            return;\n"
        "        }\n"
        "    }\n"
        "    run(vuCode, codeSize, vuData, dataSize, gs, memory, maxCycles);\n"
        "}\n\nvoid VU1Interpreter::resume(", 1)
    core.write_text(c)
    print("patched", core)

m = cmake.read_text()
if "vu1_aot_generated.cpp" not in m:
    old = "    src/lib/vu/ps2_vu1_lower.cpp\n"
    assert m.count(old) == 1
    m = m.replace(old, old + "    src/lib/vu/vu1_aot_generated.cpp\n", 1)
    m += "\n# translated VU1 microcode is large; keep it out of unity batches\nset_source_files_properties(src/lib/vu/vu1_aot_generated.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)\n"
    cmake.write_text(m)
    print("patched", cmake)

if not gen.exists():
    gen.write_text(
        "// Empty placeholder: run tools/vu1aot/gen_vu1_aot.py to translate VU1 programs.\n"
        "#include \"runtime/ps2_vu1.h\"\n"
        "bool ps2xVu1AotRun(VU1Interpreter &, uint8_t *, uint32_t, uint8_t *, uint32_t, uint64_t, uint32_t, bool *ranNative)\n"
        "{\n    *ranNative = false;\n    return false;\n}\n")
    print("created", gen)

r = rt.read_text()
if "g_ps2xVu1AotRuns" not in r:
    old = '                    std::fprintf(stderr, "[perf] vu1 time=%.1f%% calls/s=%.0f\\n",\n'
    assert r.count(old) == 1
    r = r.replace(old,
        '                    extern std::atomic<uint64_t> g_ps2xVu1AotRuns;\n'
        '                    static uint64_t s_lastAot = 0u;\n'
        '                    const uint64_t aot = g_ps2xVu1AotRuns.load();\n'
        '                    std::fprintf(stderr, "[perf] vu1 native programs/s=%.0f\\n", static_cast<double>(aot - s_lastAot) / elapsed);\n'
        '                    s_lastAot = aot;\n' + old, 1)
    rt.write_text(r)
    print("patched", rt)
