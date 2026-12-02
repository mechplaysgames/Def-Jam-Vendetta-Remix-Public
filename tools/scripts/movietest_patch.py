#!/usr/bin/env python3
"""Diagnostic: PS2X_MOVIE_RATE_TEST=1 rewrites the sample rate in EA movie audio headers (SCHl chunk,
tag 0x84) from 44100 to 48000 as sectors are read from the disc (in guest memory only; the disc image
is untouched). Every movie except EABIG.MPC uses 44.1 kHz audio and is abandoned before playback; if
they play with this switch, the sample rate is what the game (or the runtime under it) rejects.
Usage: movietest_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/CD.cpp"
s = p.read_text()
if "PS2X_MOVIE_RATE_TEST" in s:
    print("already patched", p)
    sys.exit(0)
old = """        const uint32_t traceRa = getRegU32(ctx, 31);
        sceCdReadSync(rdram, ctx, runtime);
"""
new = """        const uint32_t traceRa = getRegU32(ctx, 31);
        sceCdReadSync(rdram, ctx, runtime);
        {
            static const bool s_rateTest = std::getenv("PS2X_MOVIE_RATE_TEST") != nullptr;
            const uint64_t bytes = static_cast<uint64_t>(traceSectors) * 2048u;
            const uint32_t start = traceBuf & 0x1FFFFFFFu;
            if (s_rateTest && bytes != 0u && start + bytes <= PS2_RAM_SIZE)
            {
                uint8_t *data = rdram + start;
                for (uint64_t i = 0; i + 48u <= bytes; ++i)
                {
                    if (data[i] != 'S' || data[i + 1] != 'C' || data[i + 2] != 'H' || data[i + 3] != 'l')
                        continue;
                    for (uint64_t j = i + 8u; j + 5u <= i + 48u; ++j)
                        if (data[j] == 0x84 && data[j + 1] == 0x03 && data[j + 2] == 0x00 && data[j + 3] == 0xAC && data[j + 4] == 0x44)
                        {
                            data[j + 3] = 0xBB;
                            data[j + 4] = 0x80;
                            std::cerr << "[cd] PS2X_MOVIE_RATE_TEST: movie audio header at lbn 0x" << std::hex << traceLbn
                                      << std::dec << " changed from 44100 to 48000 Hz" << std::endl;
                        }
                }
            }
        }
"""
assert s.count(old) == 1, "sceCdRead anchor"
s = s.replace(old, new, 1)
p.write_text(s)
print("patched", p)
