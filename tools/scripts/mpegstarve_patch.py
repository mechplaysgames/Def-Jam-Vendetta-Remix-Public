#!/usr/bin/env python3
"""Handle the movie stream running dry instead of spinning.

When EA's nodata callback (0x1BD680) has no stream chunk ready it feeds 16 bytes of
MPEG sequence_end codes (00 00 01 B7). The host decoder ignored those, so
sceMpegGetPicture re-ran the callback in a tight loop on the game thread (238k
calls in a few seconds), which starved the CD stream thread: the intro froze.

Now an end-code-only feed is treated as "starved": it is not passed to the
decoder and the calling thread waits one VBlank before asking again, so the
stream thread can read. After ~4 s of continuous starvation the end codes are
accepted and the movie ends normally.
Run after mpeginline_patch.py.  Usage: mpegstarve_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

mpeg = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = mpeg.read_text()
if "g_mpegStarvedFeeds" in s:
    print("already patched", mpeg)
    sys.exit(0)

# globals
old = "        std::atomic<uint64_t> g_mpegPictures{0};\n"
assert s.count(old) == 1
s = s.replace(old, old +
    "        std::atomic<uint64_t> g_mpegStarvedFeeds{0};\n"
    "        thread_local bool g_mpegLastFeedWasEndPad = false;\n"
    "        uint32_t g_mpegStarveVBlanks = 0u;\n"
    "        constexpr uint32_t kMpegStarveLimitVBlanks = 240u;\n"
    "        inline bool isSequenceEndPadding(const uint8_t *p, uint32_t n)\n"
    "        {\n"
    "            if (!p || n == 0u || (n & 3u) != 0u)\n"
    "                return false;\n"
    "            for (uint32_t i = 0; i < n; i += 4u)\n"
    "                if (!(p[i] == 0 && p[i + 1] == 0 && p[i + 2] == 1 && p[i + 3] == 0xB7))\n"
    "                    return false;\n"
    "            return true;\n"
    "        }\n", 1)

# AddBs: swallow end padding while starving
old = ("        size_t copied = 0u;\n"
       "        bool wakePictureWaiter = false;\n"
       "        {\n"
       "            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);\n"
       "            MpegPlaybackState &playback = getPlaybackState(mpegAddr);\n"
       "            const size_t framesBefore = playback.decodedFrames.size();\n")
assert s.count(old) == 1, "AddBs head"
s = s.replace(old,
       "        if (byteCount <= 64u && isSequenceEndPadding(getConstMemPtr(rdram, dataAddr), byteCount) &&\n"
       "            g_mpegStarveVBlanks < kMpegStarveLimitVBlanks)\n"
       "        {\n"
       "            g_mpegLastFeedWasEndPad = true;\n"
       "            g_mpegStarvedFeeds.fetch_add(1);\n"
       "            setReturnS32(ctx, static_cast<int32_t>(byteCount));\n"
       "            return;\n"
       "        }\n"
       "        g_mpegLastFeedWasEndPad = false;\n"
       "        g_mpegStarveVBlanks = 0u;\n" + old, 1)

# inline callback completion: wait a VBlank when starved
old = ("                if (static_cast<int32_t>(getRegU32(&done, 2)) == 0)\n"
       "                {\n"
       "                    setReturnS32(&parent, -1); // callback asked to stop\n"
       "                    return;\n"
       "                }\n"
       "                sceMpegGetPicture(rdram, &parent, runtime);\n")
assert s.count(old) == 1, "inline onComplete"
s = s.replace(old,
       "                if (static_cast<int32_t>(getRegU32(&done, 2)) == 0)\n"
       "                {\n"
       "                    setReturnS32(&parent, -1); // callback asked to stop\n"
       "                    return;\n"
       "                }\n"
       "                if (g_mpegLastFeedWasEndPad)\n"
       "                {\n"
       "                    g_mpegLastFeedWasEndPad = false;\n"
       "                    ++g_mpegStarveVBlanks;\n"
       "                    runtime->eeScheduler().waitVSync(\n"
       "                        runtime->eeScheduler().currentVSyncTick(), -1,\n"
       "                        [rdram, runtime](R5900Context &resumeContext)\n"
       "                        {\n"
       "                            if (static_cast<int32_t>(getRegU32(&resumeContext, 2)) < 0)\n"
       "                                return;\n"
       "                            sceMpegGetPicture(rdram, &resumeContext, runtime);\n"
       "                        });\n"
       "                }\n"
       "                sceMpegGetPicture(rdram, &parent, runtime);\n", 1)

# trace line
old = '"[MPEG:trace] nodata_calls=%llu nodata_empty=%llu addbs_bytes=%llu pictures=%llu\\n",'
assert s.count(old) == 1, "trace fmt"
s = s.replace(old, '"[MPEG:trace] nodata_calls=%llu nodata_empty=%llu addbs_bytes=%llu pictures=%llu starved=%llu\\n",', 1)
old = "                     static_cast<unsigned long long>(g_mpegPictures.load()));\n"
assert s.count(old) == 1
s = s.replace(old,
    "                     static_cast<unsigned long long>(g_mpegPictures.load()),\n"
    "                     static_cast<unsigned long long>(g_mpegStarvedFeeds.load()));\n", 1)

mpeg.write_text(s)
print("patched", mpeg)
