#!/usr/bin/env python3
"""Dev aid: PS2X_VU1_SATLOG=1 logs VU1 FTOIx results that saturate to 0x7fffffff.

For each saturating FTOI (at most 4 reports per pc, 40 in total) it prints the
last 48 instruction pairs the interpreter ran (pc, upper, lower and the value
each wrote), plus every VF and VI register, to stderr. Use it with
PS2X_VU1_ACCURATE=1 so the interpreter, not native VU1 code, runs the programs.
Usage: vu1satlog_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
upper = root / "ps2xRuntime/src/lib/vu/ps2_vu1_upper.cpp"

c = core.read_text()
import re
def strip_old(c):
    if "ps2xSatRingPush" not in c:
        return c
    a = c.index("\n#include <cstdio>\n#include <cstdlib>\n#include <map>\n#include <mutex>\nnamespace\n{\n    struct SatRingEntry")
    b = c.index("void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,")
    c = c[:a] + "\n" + c[b:]
    return re.sub(r"        ps2xSatRingPush\(m_state.pc.*// vu1satlog_patch.py\n", "", c)
def strip_old_u(u):
    if "vuDataSize" in u or "m_activeVuDataSize);" in u or "ps2xSatReport" not in u:
        return u
    u = re.sub(r"void ps2xSatReport.*// vu1satlog_patch.py\nvoid ps2xSatRingPush.*\n", "", u)
    return re.sub(r"                if \(iv == 0x7fffffff\) ps2xSatReport.*\n", "", u)
if "vuDataSize)\n{" not in c:
    c = strip_old(c)
if "ps2xSatRingPush" not in c:
    helper = r'''
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
namespace
{
    struct SatRingEntry
    {
        uint32_t pc, upper, lower;
        uint32_t ureg, lreg;
        float uval[4], lval[4];
    };
    SatRingEntry s_satRing[48];
    uint32_t s_satRingPos = 0;
    bool satLogOn()
    {
        static const bool on = std::getenv("PS2X_VU1_SATLOG") != nullptr;
        return on;
    }
}
void ps2xSatRingPush(uint32_t pc, uint32_t up, uint32_t lo, uint32_t ureg, const float *uval, uint32_t lreg, const float *lval)
{
    if (!satLogOn())
        return;
    SatRingEntry &e = s_satRing[s_satRingPos++ % 48u];
    e.pc = pc; e.upper = up; e.lower = lo; e.ureg = ureg; e.lreg = lreg;
    for (int k = 0; k < 4; ++k) { e.uval[k] = uval ? uval[k] : 0.0f; e.lval[k] = lval ? lval[k] : 0.0f; }
}
void ps2xSatReport(const VU1State &st, uint32_t fs, uint32_t lane, float value, const uint8_t *vuData, uint32_t vuDataSize)
{
    if (!satLogOn())
        return;
    static std::mutex m;
    static std::map<uint32_t, unsigned> perPc;
    static unsigned total = 0;
    std::lock_guard<std::mutex> lock(m);
    if (total >= 40u || perPc[st.pc]++ >= 4u)
        return;
    ++total;
    uint32_t vb = 0; std::memcpy(&vb, &value, 4);
    std::fprintf(stderr, "[vu1sat] #%u pc %04x FTOI vf%u.%c = %g (%08x)\n", total, st.pc, fs, "xyzw"[lane & 3u], value, vb);
    for (uint32_t n = 0; n < 48u; ++n)
    {
        const SatRingEntry &e = s_satRing[(s_satRingPos + n) % 48u];
        if (e.upper == 0u && e.lower == 0u && e.pc == 0u)
            continue;
        std::fprintf(stderr, "[vu1sat]   %04x %08x %08x", e.pc, e.upper, e.lower);
        if (e.ureg) std::fprintf(stderr, "  U vf%u=(%g %g %g %g)", e.ureg, e.uval[0], e.uval[1], e.uval[2], e.uval[3]);
        if (e.lreg) std::fprintf(stderr, "  L vf%u=(%g %g %g %g)", e.lreg, e.lval[0], e.lval[1], e.lval[2], e.lval[3]);
        std::fprintf(stderr, "\n");
    }
    for (uint32_t r = 0; r < 32u; ++r)
    {
        uint32_t b[4]; std::memcpy(b, st.vf[r], 16);
        std::fprintf(stderr, "[vu1sat]   vf%02u %g %g %g %g  [%08x %08x %08x %08x]\n", r, st.vf[r][0], st.vf[r][1], st.vf[r][2], st.vf[r][3], b[0], b[1], b[2], b[3]);
    }
    std::fprintf(stderr, "[vu1sat]   vi");
    for (uint32_t r = 0; r < 16u; ++r)
        std::fprintf(stderr, " %d", st.vi[r]);
    std::fprintf(stderr, "  acc %g %g %g %g q %g p %g i %g\n", st.acc[0], st.acc[1], st.acc[2], st.acc[3], st.q, st.p, st.i);
    unsigned shown = 0;
    for (uint32_t a = 0; vuData && a + 16u <= vuDataSize && shown < 24u; a += 16u)
    {
        uint32_t w[4]; std::memcpy(w, vuData + a, 16);
        bool hit = false;
        for (int k = 0; k < 4; ++k) hit |= ((w[k] >> 23) & 0xffu) == 0xffu && w[k] != 0xffffffffu && w[k] != 0x7fffffffu;
        if (!hit) continue;
        ++shown;
        std::fprintf(stderr, "[vu1sat]   mem %04x: %08x %08x %08x %08x\n", a / 16u, w[0], w[1], w[2], w[3]);
    }
}
'''
    anchor = "void VU1Interpreter::run(uint8_t *vuCode, uint32_t codeSize,"
    assert c.count(anchor) == 1
    c = c.replace(anchor, helper + "\n" + anchor, 1)
    old = "        m_viBranchBackupValid = false;\n\n        if (hasUpperWrite)"
    assert c.count(old) == 1, c.count(old)
    new = ("        ps2xSatRingPush(m_state.pc, decoded.upper, decoded.lower,"
           " hasUpperWrite ? upperWrite.reg : 0u, hasUpperWrite ? m_state.vf[upperWrite.reg] : nullptr,"
           " hasDistinctLowerWrite ? lowerWrite.reg : 0u, hasDistinctLowerWrite ? m_state.vf[lowerWrite.reg] : nullptr); // vu1satlog_patch.py\n"
           + old)
    c = c.replace(old, new, 1)
    core.write_text(c)

u = upper.read_text()
u = strip_old_u(u)
if "ps2xSatReport" not in u:
    decl = ("void ps2xSatReport(const VU1State &st, uint32_t fs, uint32_t lane, float value, const uint8_t *, uint32_t); // vu1satlog_patch.py\n"
            "void ps2xSatRingPush(uint32_t, uint32_t, uint32_t, uint32_t, const float *, uint32_t, const float *);\n")
    u = u.replace("namespace\n{", decl + "namespace\n{", 1)
    n = 0
    for scale in ("1.0f", "16.0f", "4096.0f", "32768.0f"):
        old = f"                int32_t iv = vuFloatToInt(vs[c], {scale});\n"
        assert u.count(old) == 1, scale
        u = u.replace(old, old + "                if (iv == 0x7fffffff) ps2xSatReport(m_state, fs, (uint32_t)c, vs[c], m_activeVuData, m_activeVuDataSize);\n", 1)
        n += 1
    upper.write_text(u)
print("vu1satlog_patch: ok")
