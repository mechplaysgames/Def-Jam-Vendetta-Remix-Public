#!/usr/bin/env python3
"""PS2X_SPU2_STATS=1: every 5 s of audio, log where the SPU2 mix clips and which volumes are in use.

Fight audio was found clipping at the 16-bit limit thousands of times per second (heard as crackling)
while movie audio peaks under it. Per core: how often the summed voices (dry), the core mix and the
master output saturate, the busiest moment's active voice count, how many voices use sweep-mode
volumes (approximated as full volume by the emulator), and the core MVOL/AVOL/BVOL registers.
Usage: spu2stats_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xIOP/src/emulator/core/iop_spu2.cpp"
s = p.read_text()
if "PS2X_SPU2_STATS" in s:
    print("already patched", p)
    sys.exit(0)

s = s.replace('#include <cstring>\n', '#include <cstring>\n#include <cstdio>\n#include <cstdlib>\n', 1)

helper = r'''
namespace
{
    struct Spu2MixStats
    {
        uint64_t frames = 0;
        uint64_t dryClip[2]{};
        uint64_t mixClip[2]{};
        uint64_t masterClip[2]{};
        uint32_t maxVoices[2]{};
        uint32_t maxSweepVoices[2]{};
        int32_t peakDry[2]{};
    };
    bool spu2StatsEnabled()
    {
        static const bool enabled = std::getenv("PS2X_SPU2_STATS") != nullptr;
        return enabled;
    }
    Spu2MixStats &spu2Stats()
    {
        static Spu2MixStats stats;
        return stats;
    }
}
'''
anchor = "    void IopSpu2::generate(uint32_t frames, std::vector<int16_t> &out)\n"
assert s.count(anchor) == 1
# helper must live outside the class namespace scope: put it before the namespace that holds IopSpu2
ns = s.find("namespace ps2x")
if ns == -1:
    ns = s.find("namespace ")
s = s[:ns] + helper + "\n" + s[ns:]

old = """                int32_t dryL = 0;
                int32_t dryR = 0;
                for (uint32_t i = 0; i < kVoicesPerCore; ++i)
                {
                    Voice &voice = core.voices[i];
                    if (voice.phase == Phase::Off)
                        continue;
"""
assert s.count(old) == 1, "voice loop"
s = s.replace(old, """                int32_t dryL = 0;
                int32_t dryR = 0;
                uint32_t activeVoices = 0u, sweepVoices = 0u;
                for (uint32_t i = 0; i < kVoicesPerCore; ++i)
                {
                    Voice &voice = core.voices[i];
                    if (voice.phase == Phase::Off)
                        continue;
                    ++activeVoices;
                    if (((voice.volumeLeftReg | voice.volumeRightReg) & 0x8000u) != 0u)
                        ++sweepVoices;
""", 1)

old = """                const int32_t masteredL = clamp16((clamp16(left) * globalVolume(volumes + kRegMvolL)) >> 15);
                const int32_t masteredR = clamp16((clamp16(right) * globalVolume(volumes + kRegMvolR)) >> 15);"""
assert s.count(old) == 1, "master"
s = s.replace(old, old + """
                if (spu2StatsEnabled())
                {
                    Spu2MixStats &st = spu2Stats();
                    if (dryL > 0x7FFF || dryL < -0x8000 || dryR > 0x7FFF || dryR < -0x8000)
                        ++st.dryClip[coreIndex];
                    if (left > 0x7FFF || left < -0x8000 || right > 0x7FFF || right < -0x8000)
                        ++st.mixClip[coreIndex];
                    if (masteredL >= 0x7FFF || masteredL <= -0x8000 || masteredR >= 0x7FFF || masteredR <= -0x8000)
                        ++st.masterClip[coreIndex];
                    st.maxVoices[coreIndex] = std::max(st.maxVoices[coreIndex], activeVoices);
                    st.maxSweepVoices[coreIndex] = std::max(st.maxSweepVoices[coreIndex], sweepVoices);
                    st.peakDry[coreIndex] = std::max(st.peakDry[coreIndex], std::max(std::abs(dryL), std::abs(dryR)));
                }""", 1)

old = """            out.push_back(static_cast<int16_t>(result[0]));
            out.push_back(static_cast<int16_t>(result[1]));"""
assert s.count(old) == 1, "out"
s = s.replace(old, old + """
            if (spu2StatsEnabled() && ++spu2Stats().frames >= 48000u * 5u)
            {
                Spu2MixStats &st = spu2Stats();
                for (uint32_t c = 0; c < 2u; ++c)
                {
                    const uint32_t v = kCoreVolumeStride * c;
                    std::fprintf(stderr,
                                 "[spu2] core%u clips dry=%llu mix=%llu master=%llu peak_dry=%d voices<=%u sweep_voices<=%u "
                                 "mvol=%04x/%04x avol=%04x/%04x bvol=%04x/%04x mmix=%04x\\n",
                                 c, static_cast<unsigned long long>(st.dryClip[c]), static_cast<unsigned long long>(st.mixClip[c]),
                                 static_cast<unsigned long long>(st.masterClip[c]), st.peakDry[c], st.maxVoices[c], st.maxSweepVoices[c],
                                 m_globals[(v + kRegMvolL) / 2u], m_globals[(v + kRegMvolL) / 2u + 1u],
                                 m_globals[(v + kRegAvolL) / 2u], m_globals[(v + kRegAvolL) / 2u + 1u],
                                 m_globals[(v + kRegBvolL) / 2u], m_globals[(v + kRegBvolL) / 2u + 1u],
                                 m_cores[c].regs[kRegMmix / 2u]);
                }
                for (uint32_t c = 0; c < 2u; ++c)
                    for (uint32_t i = 0; i < kVoicesPerCore; ++i)
                    {
                        const Voice &voice = m_cores[c].voices[i];
                        if (voice.phase != Phase::Off && ((voice.volumeLeftReg | voice.volumeRightReg) & 0x8000u) != 0u)
                            std::fprintf(stderr, "[spu2]   sweep voice core%u v%u volL=%04x volR=%04x -> %d/%d env=%d pitch=%04x\\n", c, i,
                                         voice.volumeLeftReg, voice.volumeRightReg, voice.volumeLeft, voice.volumeRight, voice.envelope,
                                         static_cast<unsigned>(voice.pitch));
                    }
                st = Spu2MixStats{};
            }""", 1)
p.write_text(s)
print("patched", p)
