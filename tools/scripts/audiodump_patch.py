#!/usr/bin/env python3
"""PS2X_AUDIO_DUMP=1: record the first 4 minutes of audio twice, to find where crackling starts:
  audio_spu2.wav - what the emulated SPU2 produced (pushed into the output ring)
  audio_out.wav  - what was handed to the host audio device (after rate matching)
Also counts frames the ring had to discard because it was full ("push_dropped" on the perf line).
Usage: audiodump_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_audio_stream.cpp"
s = p.read_text()
if "PS2X_AUDIO_DUMP" in s:
    print("already patched", p)
    sys.exit(0)

helper = r'''
namespace
{
    // PS2X_AUDIO_DUMP=1: 16-bit stereo 48 kHz WAV files, first 4 minutes. The header claims the maximum size;
    // audio tools read such files fine.
    struct AudioDump
    {
        FILE *file = nullptr;
        size_t frames = 0;
        explicit AudioDump(const char *path)
        {
            if (!std::getenv("PS2X_AUDIO_DUMP"))
                return;
            file = std::fopen(path, "wb");
            if (!file)
                return;
            const uint32_t rate = 48000u, byteRate = rate * 4u, dataSize = 0x7FFFFFFFu, riffSize = dataSize + 36u;
            const uint16_t format = 1u, channels = 2u, align = 4u, bits = 16u;
            const uint32_t fmtSize = 16u;
            std::fwrite("RIFF", 1, 4, file);
            std::fwrite(&riffSize, 4, 1, file);
            std::fwrite("WAVEfmt ", 1, 8, file);
            std::fwrite(&fmtSize, 4, 1, file);
            std::fwrite(&format, 2, 1, file);
            std::fwrite(&channels, 2, 1, file);
            std::fwrite(&rate, 4, 1, file);
            std::fwrite(&byteRate, 4, 1, file);
            std::fwrite(&align, 2, 1, file);
            std::fwrite(&bits, 2, 1, file);
            std::fwrite("data", 1, 4, file);
            std::fwrite(&dataSize, 4, 1, file);
        }
        void write(const int16_t *samples, size_t count)
        {
            if (!file || frames >= 48000u * 240u)
                return;
            std::fwrite(samples, sizeof(int16_t) * 2u, count, file);
            frames += count;
            if (frames >= 48000u * 240u)
            {
                std::fclose(file);
                file = nullptr;
                std::fprintf(stderr, "[audio] dump finished\n");
            }
        }
    };
    AudioDump &spu2Dump()
    {
        static AudioDump dump("audio_spu2.wav");
        return dump;
    }
    AudioDump &outDump()
    {
        static AudioDump dump("audio_out.wav");
        return dump;
    }
    std::atomic<uint64_t> g_pushDropped{0};
}

uint64_t spu2AudioPushDroppedFrames()
{
    return g_pushDropped.load(std::memory_order_relaxed);
}
'''

old = "Spu2FrameRing::Spu2FrameRing("
assert s.count(old) == 1
s = s.replace(old, helper + "\n" + old, 1)

old = """    m_writeIndex.store((write + count) % m_capacity, std::memory_order_release);
    return count;"""
assert s.count(old) == 1, "push"
s = s.replace(old, """    m_writeIndex.store((write + count) % m_capacity, std::memory_order_release);
    if (count < frames)
        g_pushDropped.fetch_add(frames - count, std::memory_order_relaxed);
    return count;""", 1)

old = """        ring->pop(static_cast<int16_t *>(buffer), frames);"""
assert s.count(old) == 1, "fillHostAudio"
s = s.replace(old, """        ring->pop(static_cast<int16_t *>(buffer), frames);
        outDump().write(static_cast<const int16_t *>(buffer), frames);""", 1)

old = """        m_impl->ring.push(samples, frames);"""
assert s.count(old) == 1, "submit"
s = s.replace(old, """        spu2Dump().write(samples, frames);
        m_impl->ring.push(samples, frames);""", 1)
p.write_text(s)
print("patched", p)

# perf line: frames the full ring discarded
rt = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
r = rt.read_text()
if "spu2AudioPushDroppedFrames" not in r:
    old = """                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n","""
    assert r.count(old) == 1, "perf anchor"
    r = r.replace(old, """                    extern uint64_t spu2AudioPushDroppedFrames();
                    static uint64_t s_lastPushDropped = 0u;
                    const uint64_t pushDropped = spu2AudioPushDroppedFrames();
                    std::fprintf(stderr, "[perf] audio push_dropped=+%llu\\n", static_cast<unsigned long long>(pushDropped - s_lastPushDropped));
                    s_lastPushDropped = pushDropped;
""" + old, 1)
    rt.write_text(r)
    print("patched", rt)
