#!/usr/bin/env python3
"""End the movie when the game feeds sequence_end codes.

EA's nodata callback (0x1BD680) feeds 16 bytes of 00 00 01 B7 (sequence_end_code)
once the .MPC file is fully read. That is the normal end of a movie (EABIG.MPC is
only ~105 frames). The host decoder ignored it, so the movie sat on its last frame.

Now that feed marks the stream ended, flushes the decoder, and once the queued
frames are shown sceMpegGetPicture sets the libmpeg "end" flag (mp->sys+0, read by
sceMpegIsEnd at 0x1FFEA0) so the game moves on. Real bitstream arriving after
that starts a fresh stream (next movie).
Replaces the swallow-and-wait behaviour of mpegstarve_patch.py; run after it.
Usage: mpegend_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

mpeg = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = mpeg.read_text()
if "g_mpegEndedByPad" in s:
    print("already patched", mpeg)
    sys.exit(0)

old = "        uint32_t g_mpegStarveVBlanks = 0u;\n"
assert s.count(old) == 1
s = s.replace(old, old + "        std::unordered_map<uint32_t, bool> g_mpegEndedByPad;\n", 1)

old = ("        if (byteCount <= 64u && isSequenceEndPadding(getConstMemPtr(rdram, dataAddr), byteCount) &&\n"
       "            g_mpegStarveVBlanks < kMpegStarveLimitVBlanks)\n"
       "        {\n"
       "            g_mpegLastFeedWasEndPad = true;\n"
       "            g_mpegStarvedFeeds.fetch_add(1);\n"
       "            setReturnS32(ctx, static_cast<int32_t>(byteCount));\n"
       "            return;\n"
       "        }\n"
       "        g_mpegLastFeedWasEndPad = false;\n"
       "        g_mpegStarveVBlanks = 0u;\n")
assert s.count(old) == 1, "starve block"
new = ("        if (byteCount <= 64u && isSequenceEndPadding(getConstMemPtr(rdram, dataAddr), byteCount))\n"
       "        {\n"
       "            {\n"
       "                std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);\n"
       "                MpegPlaybackState &playback = getPlaybackState(mpegAddr);\n"
       "                if (!playback.streamEnded)\n"
       "                {\n"
       "                    playback.streamEnded = true;\n"
       "                    flushDecoderIfEnded(playback);\n"
       "                }\n"
       "                g_mpegEndedByPad[mpegAddr] = true;\n"
       "            }\n"
       "            g_mpegStarvedFeeds.fetch_add(1);\n"
       "            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);\n"
       "            setReturnS32(ctx, static_cast<int32_t>(byteCount));\n"
       "            return;\n"
       "        }\n"
       "        {\n"
       "            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);\n"
       "            auto ended = g_mpegEndedByPad.find(mpegAddr);\n"
       "            if (ended != g_mpegEndedByPad.end() && ended->second)\n"
       "            {\n"
       "                // new bitstream after an ended movie: start over\n"
       "                MpegPlaybackState &playback = getPlaybackState(mpegAddr);\n"
       "                playback = makeFreshPlaybackStatePreservingConfig(playback);\n"
       "                ended->second = false;\n"
       "            }\n"
       "        }\n")
s = s.replace(old, new, 1)

# GetPicture: raise libmpeg's end flag once an ended stream has no frames left
old = ("            else\n"
       "            {\n"
       "                width = playback.width;\n"
       "                height = playback.height;\n"
       "                frameCount = playback.picturesServed;\n"
       "            }\n"
       "        }\n")
assert s.count(old) == 1, "GetPicture else"
s = s.replace(old,
       "            else\n"
       "            {\n"
       "                width = playback.width;\n"
       "                height = playback.height;\n"
       "                frameCount = playback.picturesServed;\n"
       "                streamFinished = playback.streamEnded || playback.decoderFailed;\n"
       "            }\n"
       "        }\n"
       "        if (streamFinished)\n"
       "        {\n"
       "            if (uint8_t *endBase = getMemPtr(rdram, mpegAddr))\n"
       "            {\n"
       "                const uint32_t endInner = *reinterpret_cast<uint32_t *>(endBase + 0x40);\n"
       "                if (endInner != 0u)\n"
       "                    mpegGuestWrite32(rdram, endInner + 0x00u, 1u); // sceMpegIsEnd\n"
       "            }\n"
       "        }\n", 1)
old = "        bool haveFrame = false;\n        MpegDecodedFrame frame;\n"
assert s.count(old) == 1, "GetPicture locals"
s = s.replace(old, old + "        bool streamFinished = false;\n", 1)

# sceMpegReset after an ended EA movie must start clean (upstream keeps streamEnded set)
old = "            if (playback.streamEnded || playback.decoderFailed)\n            {\n                resetState.sawInput = true;"
assert s.count(old) == 1, "Reset preserve"
s = s.replace(old,
    "            const bool endedByPad = g_mpegEndedByPad[param_1];\n"
    "            g_mpegEndedByPad[param_1] = false;\n"
    "            if ((playback.streamEnded || playback.decoderFailed) && !endedByPad)\n            {\n                resetState.sawInput = true;", 1)

mpeg.write_text(s)
print("patched", mpeg)
