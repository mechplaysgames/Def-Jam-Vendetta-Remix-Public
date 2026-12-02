#!/usr/bin/env python3
"""SPU2 voice volume sweeps (bit 15 of VOLL/VOLR): ramp the level with the envelope operation instead of
jumping to full scale or zero. The jumps clicked and made fading-in voices start at full volume.
Usage: spu2sweep_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
core = Path(sys.argv[1]) / "ps2xIOP/src/emulator/core"
h = core / "iop_spu2.h"
p = core / "iop_spu2.cpp"
s = p.read_text()
if "tickSweep" in s:
    print("already patched", p)
    sys.exit(0)
t = h.read_text()
old = "            int32_t volumeRight = 0;\n"
assert t.count(old) == 1
t = t.replace(old, old + "            uint32_t sweepCounterLeft = 0u;\n            uint32_t sweepCounterRight = 0u;\n", 1)
h.write_text(t)
old = """            case 0x00:
                voice.volumeLeftReg = value;
                voice.volumeLeft = decodeVolume(value);
                break;
            case 0x02:
                voice.volumeRightReg = value;
                voice.volumeRight = decodeVolume(value);
                break;"""
assert s.count(old) == 1
s = s.replace(old, """            case 0x00:
                voice.volumeLeftReg = value;
                // Sweep mode starts from the current level and ramps (tickSweep); only fixed mode sets it at once.
                if ((value & 0x8000u) == 0u)
                    voice.volumeLeft = decodeVolume(value);
                voice.sweepCounterLeft = 0u;
                break;
            case 0x02:
                voice.volumeRightReg = value;
                if ((value & 0x8000u) == 0u)
                    voice.volumeRight = decodeVolume(value);
                voice.sweepCounterRight = 0u;
                break;""", 1)
old = "    void IopSpu2::tickEnvelope(Voice &voice)\n"
assert s.count(old) == 1
s = s.replace(old, """    namespace
    {
        // Bit 14 exponential, bit 13 decrease, bit 12 negative phase, bits 0-6 rate (same operation as ADSR).
        void tickSweep(uint16_t reg, int32_t &volume, uint32_t &counter)
        {
            if ((reg & 0x8000u) == 0u)
                return;
            const bool exponential = (reg & 0x4000u) != 0u;
            const bool decrease = (reg & 0x2000u) != 0u;
            const bool negative = (reg & 0x1000u) != 0u;
            const uint32_t rate = reg & 0x7Fu;
            int32_t level = std::clamp(negative ? -volume : volume, 0, 0x7FFF);
            const int32_t shift = static_cast<int32_t>(rate >> 2u);
            const int32_t stepBits = static_cast<int32_t>(rate & 3u);
            int32_t step = decrease ? (-8 + stepBits) : (7 - stepBits);
            uint32_t cycles = 1u << std::min(std::max(0, shift - 11), 30);
            step = static_cast<int32_t>(static_cast<uint32_t>(step) << std::max(0, 11 - shift));
            if (exponential && !decrease && level > 0x6000)
                cycles *= 4u;
            if (exponential && decrease)
                step = (step * level) >> 15;
            if (++counter < cycles)
                return;
            counter = 0u;
            level = std::clamp(level + step, 0, 0x7FFF);
            volume = negative ? -level : level;
        }
    }

""" + old, 1)
old = """                    const int32_t value = (sample * voice.envelope) >> 15;
                    tickEnvelope(voice);"""
assert s.count(old) == 1
s = s.replace(old, old + """
                    tickSweep(voice.volumeLeftReg, voice.volumeLeft, voice.sweepCounterLeft);
                    tickSweep(voice.volumeRightReg, voice.volumeRight, voice.sweepCounterRight);""", 1)
p.write_text(s)
print("patched", p)
