#!/usr/bin/env python3
"""PS2X_VU1_DUMP=1: collect the game's VU1 microcode for ahead-of-time translation.

Every distinct VU1 code-memory image the game runs is saved once to
vu1_dump/img_<hash>.bin (16 KB), and vu1_dump/index.txt lists
"<hash> <entry pc> <times started>" for every MSCAL entry point seen (0x1xxxx = MSCNT resume pc), so the
programs can be translated offline into native code. Hashing only happens when
the VU1 code memory changes.
Usage: vu1dump_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
rt = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"

c = core.read_text()
if "ps2xVu1DumpNoteStart" not in c:
    helper = r'''
#include <map>
#include <mutex>
#include <string>
#include <sys/stat.h>
namespace
{
    struct Vu1DumpState
    {
        std::mutex mutex;
        uint64_t generation = UINT64_MAX;
        uint64_t hash = 0;
        std::map<std::pair<uint64_t, uint32_t>, uint64_t> entries;
        std::map<uint64_t, bool> saved;
    };
    Vu1DumpState &vu1Dump()
    {
        static Vu1DumpState s;
        return s;
    }
    bool vu1DumpEnabled()
    {
        static const bool on = std::getenv("PS2X_VU1_DUMP") != nullptr;
        return on;
    }
}

void ps2xVu1DumpNoteStart(const uint8_t *code, uint32_t size, uint64_t generation, uint32_t pc)
{
    if (!vu1DumpEnabled() || !code)
        return;
    Vu1DumpState &d = vu1Dump();
    std::lock_guard<std::mutex> lock(d.mutex);
    if (generation != d.generation)
    {
        uint64_t h = 1469598103934665603ull;
        for (uint32_t i = 0; i < size; ++i)
            h = (h ^ code[i]) * 1099511628211ull;
        d.hash = h;
        d.generation = generation;
        if (!d.saved[h])
        {
            d.saved[h] = true;
            mkdir("vu1_dump", 0755);
            char name[64];
            std::snprintf(name, sizeof(name), "vu1_dump/img_%016llx.bin", static_cast<unsigned long long>(h));
            if (FILE *f = std::fopen(name, "wb"))
            {
                std::fwrite(code, 1, size, f);
                std::fclose(f);
            }
        }
    }
    ++d.entries[{d.hash, pc}];
}

void ps2xVu1DumpWriteIndex()
{
    if (!vu1DumpEnabled())
        return;
    Vu1DumpState &d = vu1Dump();
    std::lock_guard<std::mutex> lock(d.mutex);
    mkdir("vu1_dump", 0755);
    if (FILE *f = std::fopen("vu1_dump/index.txt", "w"))
    {
        for (const auto &[key, count] : d.entries)
            std::fprintf(f, "%016llx %04x %llu\n", static_cast<unsigned long long>(key.first), key.second,
                         static_cast<unsigned long long>(count));
        std::fclose(f);
    }
    std::fprintf(stderr, "[vu1-dump] %zu images, %zu entry points -> vu1_dump/\n", d.saved.size(), d.entries.size());
}

'''
    anchor = "void VU1Interpreter::execute(uint8_t *vuCode, uint32_t codeSize,"
    assert c.count(anchor) == 1
    c = c.replace(anchor, helper + anchor, 1)
    old = "    resetScheduler();\n    m_state.pc = startPC & microAddressMask();\n"
    assert c.count(old) == 1, "execute body"
    c = c.replace(old,
        "    if (m_unit == Unit::VU1 && memory && vuCode == memory->getVU1Code())\n"
        "        ps2xVu1DumpNoteStart(vuCode, codeSize, memory->getVU1CodeGeneration(), startPC & microAddressMask());\n" + old, 1)
    old = "    m_state.top = top;\n    m_state.itop = itop;\n    m_state.stoppedByD = false;\n    m_state.stoppedByT = false;\n    run(vuCode"
    assert c.count(old) == 1, "resume body"
    c = c.replace(old,
        "    if (m_unit == Unit::VU1 && memory && vuCode == memory->getVU1Code())\n"
        "        ps2xVu1DumpNoteStart(vuCode, codeSize, memory->getVU1CodeGeneration(), m_state.pc | 0x10000u); // resume\n" + old, 1)
    core.write_text(c)
    print("patched", core)

r = rt.read_text()
if "ps2xVu1DumpWriteIndex" not in r:
    old = "    ps2xProfWrite();\n"
    assert r.count(old) == 1, "run profiler_patch.py first"
    r = r.replace(old, old + "    {\n        extern void ps2xVu1DumpWriteIndex();\n        ps2xVu1DumpWriteIndex();\n    }\n", 1)
    rt.write_text(r)
    print("patched", rt)
