#!/usr/bin/env python3
"""Stop the sceMpegCbNodata busy loop.

The previous nodata patch re-invoked the game's nodata callback as soon as it
returned, even when the callback fed no bitstream (EA's movie player returns
empty-handed while its CD stream thread is still reading). That spin starves
the stream thread and the audio, so the intro stutters, crackles and stops.

Now a callback that added no data is retried on the next VBlank instead.
PS2X_MPEG_TRACE=1 prints a one-line summary every 60 VBlanks.

Usage: mpegretry_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
mpeg = root / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
sched = root / "ps2xRuntime/src/lib/Kernel/EeScheduler.cpp"

s = mpeg.read_text()
if "g_mpegAddBsBytes" not in s:
    s = s.replace(
        "        std::unordered_map<uint32_t, uint32_t> g_mpegNodataInFlight;\n",
        "        std::unordered_map<uint32_t, uint32_t> g_mpegNodataInFlight;\n"
        "        std::atomic<uint64_t> g_mpegAddBsBytes{0};\n"
        "        std::atomic<uint64_t> g_mpegNodataCalls{0};\n"
        "        std::atomic<uint64_t> g_mpegNodataEmpty{0};\n"
        "        std::atomic<uint64_t> g_mpegPictures{0};\n"
        "        struct MpegNodataRetry\n"
        "        {\n"
        "            uint8_t *rdram = nullptr;\n"
        "            R5900Context ctx{};\n"
        "            std::vector<MpegRegisteredCallback> callbacks;\n"
        "        };\n"
        "        std::unordered_map<uint32_t, MpegNodataRetry> g_mpegNodataRetry;\n",
        1)
    s = s.replace("#include <mutex>\n", "#include <atomic>\n#include <mutex>\n", 1)
    # count calls / bytes seen at request time
    s = s.replace(
        "                MpegStreamCallbackEvent event{};\n"
        "                event.mpegAddr = mpegAddr;\n"
        "                event.streamType = kMpegCbNodata; // sceMpegCbData.type\n",
        "                MpegStreamCallbackEvent event{};\n"
        "                event.mpegAddr = mpegAddr;\n"
        "                event.streamType = kMpegCbNodata; // sceMpegCbData.type\n"
        "                const uint64_t bytesBefore = g_mpegAddBsBytes.load();\n"
        "                g_mpegNodataCalls.fetch_add(1);\n",
        1)
    s = s.replace(
        "invocation.onComplete = [rdram, runtime, cbDataAddr, mpegAddr, callbackCtx, nodataCallbacks](",
        "invocation.onComplete = [rdram, runtime, cbDataAddr, mpegAddr, callbackCtx, nodataCallbacks, bytesBefore](",
        1)
    old = (
        "                    if (needMore)\n"
        "                    {\n"
        "                        R5900Context ctxCopy = callbackCtx;\n"
        "                        requestMpegNodata(rdram, &ctxCopy, runtime, mpegAddr, nodataCallbacks);\n"
        "                    }\n")
    new = (
        "                    if (needMore)\n"
        "                    {\n"
        "                        if (g_mpegAddBsBytes.load() != bytesBefore)\n"
        "                        {\n"
        "                            R5900Context ctxCopy = callbackCtx;\n"
        "                            requestMpegNodata(rdram, &ctxCopy, runtime, mpegAddr, nodataCallbacks);\n"
        "                        }\n"
        "                        else\n"
        "                        {\n"
        "                            // nothing fed yet: let the stream thread run, retry next VBlank\n"
        "                            g_mpegNodataEmpty.fetch_add(1);\n"
        "                            std::lock_guard<std::mutex> lock(g_mpegNodataMutex);\n"
        "                            MpegNodataRetry &retry = g_mpegNodataRetry[mpegAddr];\n"
        "                            retry.rdram = rdram;\n"
        "                            retry.ctx = callbackCtx;\n"
        "                            retry.callbacks = nodataCallbacks;\n"
        "                        }\n"
        "                    }\n")
    assert old in s, "onComplete block not found"
    s = s.replace(old, new, 1)
    # AddBs byte counter
    old = ("        if (wakePictureWaiter)\n        {\n            runtime->eeScheduler().completeExternalWait(kMpegPictureWaitType, mpegAddr, KE_OK);\n"
           "        }\n        setReturnS32(ctx, static_cast<int32_t>(copied));")
    assert s.count(old) == 1, "AddBs wake not found"
    s = s.replace(old, "        g_mpegAddBsBytes.fetch_add(copied);\n" + old, 1)
    # picture counter
    old = "                haveFrame = true;\n"
    assert old in s
    s = s.replace(old, old + "                g_mpegPictures.fetch_add(1);\n", 1)
    # VBlank hook (global scope, end of file)
    s = s.rstrip() + r'''

// Called by the EE scheduler on every VBlank start.
void ps2xMpegVBlank(PS2Runtime *runtime)
{
    using namespace ps2_stubs;
    static const bool s_trace = std::getenv("PS2X_MPEG_TRACE") != nullptr;
    static uint32_t s_vblanks = 0u;
    if (s_trace && (++s_vblanks % 60u) == 0u)
    {
        std::fprintf(stderr, "[MPEG:trace] nodata_calls=%llu nodata_empty=%llu addbs_bytes=%llu pictures=%llu\n",
                     static_cast<unsigned long long>(g_mpegNodataCalls.load()),
                     static_cast<unsigned long long>(g_mpegNodataEmpty.load()),
                     static_cast<unsigned long long>(g_mpegAddBsBytes.load()),
                     static_cast<unsigned long long>(g_mpegPictures.load()));
    }
    std::unordered_map<uint32_t, MpegNodataRetry> pending;
    {
        std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
        if (g_mpegNodataRetry.empty())
            return;
        pending.swap(g_mpegNodataRetry);
    }
    for (auto &[mpegAddr, retry] : pending)
    {
        bool needMore = false;
        {
            std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
            MpegPlaybackState &playback = getPlaybackState(mpegAddr);
            needMore = playback.decodedFrames.empty() && !playback.streamEnded && !playback.decoderFailed &&
                       !g_mpeg_stub_state.currentCdStreamEofSeen;
        }
        if (needMore)
            requestMpegNodata(retry.rdram, &retry.ctx, runtime, mpegAddr, retry.callbacks);
    }
}
'''
    mpeg.write_text(s)
    print("patched", mpeg)

t = sched.read_text()
if "ps2xMpegVBlank" not in t:
    t = t.replace(
        "void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime, uint64_t nowCycle, bool force); // Kernel/Stubs/CD.cpp\n",
        "void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime, uint64_t nowCycle, bool force); // Kernel/Stubs/CD.cpp\n"
        "void ps2xMpegVBlank(PS2Runtime *runtime); // Kernel/Stubs/MPEG.cpp\n", 1)
    old = "        ps2xFlushDeferredCdCallbacks(&m_runtime, m_eeCycle, true);\n        dispatchIrq(false, 2u);\n"
    assert old in t, "VBlank hook site not found"
    t = t.replace(old, "        ps2xFlushDeferredCdCallbacks(&m_runtime, m_eeCycle, true);\n        ps2xMpegVBlank(&m_runtime);\n        dispatchIrq(false, 2u);\n", 1)
    sched.write_text(t)
    print("patched", sched)
