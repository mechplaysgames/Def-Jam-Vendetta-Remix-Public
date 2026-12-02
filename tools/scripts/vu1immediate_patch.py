#!/usr/bin/env python3
"""VU1 speed-up, part 6: fast mode without the VF/VI/ACC result pipelines.

VU1 interlocks on FMAC results: an instruction that reads a register before the
result is ready stalls until it is. So writing VF/VI/ACC results immediately
gives the same values the hardware sees; the interpreter's per-cycle result
queues and the stall cycles they cause are pure overhead (14% + most of run()).
Fast mode (default) therefore:
  * writes VF/VI/ACC results at the end of the instruction pair (upper and lower
    still both read the pre-pair values, as before);
  * does not model the read-after-write stalls (no markPairWrites).
Kept as before: Q/P (FDIV/EFU), MAC/status/clip flag pipelines, store timing,
the VI-before-branch delay, XGKICK. PS2X_VU1_ACCURATE=1 restores the exact model.
Usage: vu1immediate_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

core = Path(sys.argv[1]) / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
c = core.read_text()
if "s_vu1FastResults" in c:
    print("already patched", core)
    sys.exit(0)

# 1. immediate VF writes
old = ("            queueVfWrite(upperWrite.reg, upperWrite.lanes, newUpperVf, latency);\n")
assert c.count(old) == 1, "upper vf queue"
c = c.replace(old,
    "            if (s_vu1FastResults)\n"
    "                writeVfLanesNow(upperWrite.reg, upperWrite.lanes, newUpperVf);\n"
    "            else\n"
    "                queueVfWrite(upperWrite.reg, upperWrite.lanes, newUpperVf, latency);\n", 1)
old = ("            queueVfWrite(lowerWrite.reg, lowerWrite.lanes, newLowerVf, latency);\n")
assert c.count(old) == 1, "lower vf queue"
c = c.replace(old,
    "            if (s_vu1FastResults)\n"
    "                writeVfLanesNow(lowerWrite.reg, lowerWrite.lanes, newLowerVf);\n"
    "            else\n"
    "                queueVfWrite(lowerWrite.reg, lowerWrite.lanes, newLowerVf, latency);\n", 1)

# 2. immediate ACC
old = ("            queueAccWrite(decoded.upperUsage.accWrite, newAcc,\n"
       "                          kAccForwardLatency);\n")
assert c.count(old) == 1, "acc queue"
c = c.replace(old,
    "            if (s_vu1FastResults)\n"
    "            {\n"
    "                for (uint32_t component = 0; component < 4u; ++component)\n"
    "                    if ((decoded.upperUsage.accWrite & laneForComponent(component)) != 0u)\n"
    "                        m_state.acc[component] = newAcc[component];\n"
    "            }\n"
    "            else\n"
    "                queueAccWrite(decoded.upperUsage.accWrite, newAcc,\n"
    "                              kAccForwardLatency);\n", 1)

# 3. immediate VI
old = ("            queueViWrite(writtenVi, newVi, latency);\n")
assert c.count(old) == 1, "vi queue"
c = c.replace(old,
    "            if (s_vu1FastResults)\n"
    "                m_state.vi[writtenVi] = static_cast<int16_t>(newVi);\n"
    "            else\n"
    "                queueViWrite(writtenVi, newVi, latency);\n", 1)

# 4. no read-after-write stall bookkeeping
old = "        markPairWrites(decoded);\n"
assert c.count(old) == 1, "markPairWrites call"
c = c.replace(old, "        if (!s_vu1FastResults)\n            markPairWrites(decoded);\n", 1)

# helpers + switch, placed before run()
anchor = "void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,"
assert c.count(anchor) == 1
helper = r'''static const bool s_vu1FastResults = std::getenv("PS2X_VU1_ACCURATE") == nullptr;

void VU1Interpreter::writeVfLanesNow(uint8_t reg, uint8_t lanes, const float value[4])
{
    if (reg == 0u)
        return;
    for (uint32_t component = 0; component < 4u; ++component)
        if ((lanes & laneForComponent(component)) != 0u)
            m_state.vf[reg][component] = value[component];
}

'''
c = c.replace(anchor, helper + anchor, 1)
if "#include <cstdlib>" not in c:
    c = "#include <cstdlib>\n" + c
core.write_text(c)

hdr = Path(sys.argv[1]) / "ps2xRuntime/include/runtime/ps2_vu1.h"
h = hdr.read_text()
if "writeVfLanesNow" not in h:
    i = h.find("    void queueVfWrite(")
    assert i >= 0
    h = h[:i] + "    void writeVfLanesNow(uint8_t reg, uint8_t lanes, const float value[4]);\n" + h[i:]
    hdr.write_text(h)
print("patched", core, hdr)
