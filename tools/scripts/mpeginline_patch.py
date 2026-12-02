#!/usr/bin/env python3
"""Run the sceMpegCbNodata callback inline, on the thread that called sceMpegGetPicture.

Real libmpeg calls the nodata callback from inside sceMpegGetPicture, on the
caller's own thread and stack. Queuing it as an asynchronous invocation made it
run on top of whatever thread happened to be current. EA's movie player takes a
recursive mutex (GetThreadId + WaitSema at 0x1F6AE8) in that callback, so with
the wrong thread id it eventually deadlocks: the intro played ~60 frames and froze.

If the callback returns 0 (stop), sceMpegGetPicture returns -1.
Run after mpegretry_patch.py.  Usage: mpeginline_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

mpeg = Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = mpeg.read_text()
if "invokeMpegNodataInline" in s:
    print("already patched", mpeg)
    sys.exit(0)

helper = r'''
        // Runs the nodata callback on the current thread, then re-enters sceMpegGetPicture on it.
        [[noreturn]] void invokeMpegNodataInline(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime,
                                                 uint32_t mpegAddr, const MpegRegisteredCallback &callback)
        {
            const uint32_t cbDataAddr = runtime->guestMalloc(kMpegCallbackDataSize, 16u);
            MpegStreamCallbackEvent event{};
            event.mpegAddr = mpegAddr;
            event.streamType = kMpegCbNodata;
            if (cbDataAddr != 0u)
                (void)writeMpegCallbackData(rdram, cbDataAddr, event);
            g_mpegNodataCalls.fetch_add(1);
            const uint64_t bytesBefore = g_mpegAddBsBytes.load();

            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::HleCall;
            invocation.context = *ctx;
            invocation.context.pc = callback.func;
            SET_GPR_U32(&invocation.context, 4, mpegAddr);
            SET_GPR_U32(&invocation.context, 5, cbDataAddr);
            SET_GPR_U32(&invocation.context, 6, callback.data);
            SET_GPR_U32(&invocation.context, 7, 0u);
            // below the caller's frame on its own stack, as libmpeg would
            SET_GPR_U32(&invocation.context, 29, (getRegU32(ctx, 29) - 0x100u) & ~0xFu);
            SET_GPR_U32(&invocation.context, 31, 0u);
            invocation.onComplete = [rdram, runtime, cbDataAddr, bytesBefore](const R5900Context &done, R5900Context &parent)
            {
                if (cbDataAddr != 0u)
                    runtime->guestFree(cbDataAddr);
                if (g_mpegAddBsBytes.load() == bytesBefore)
                    g_mpegNodataEmpty.fetch_add(1);
                if (static_cast<int32_t>(getRegU32(&done, 2)) == 0)
                {
                    setReturnS32(&parent, -1); // callback asked to stop
                    return;
                }
                sceMpegGetPicture(rdram, &parent, runtime);
            };
            runtime->eeScheduler().invokeCurrent(std::move(invocation));
        }
'''

anchor = "        void dispatchStreamCallbacks(uint8_t *rdram,\n"
assert s.count(anchor) == 1, "dispatchStreamCallbacks anchor"
s = s.replace(anchor, helper + "\n" + anchor, 1)

old = ("                if (!nodataCallbacks.empty())\n"
       "                    requestMpegNodata(rdram, ctx, runtime, mpegAddr, nodataCallbacks);\n"
       "                runtime->eeScheduler().waitExternal(\n")
new = ("                if (!nodataCallbacks.empty())\n"
       "                    invokeMpegNodataInline(rdram, ctx, runtime, mpegAddr, nodataCallbacks.front());\n"
       "                runtime->eeScheduler().waitExternal(\n")
assert s.count(old) == 1, "GetPicture nodata site"
s = s.replace(old, new, 1)

# sceMpegGetPicture is defined later in the file
decl = "namespace ps2_stubs\n{\n"
assert decl in s
s = s.replace(decl, decl + "    void sceMpegGetPicture(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);\n", 1)

mpeg.write_text(s)
print("patched", mpeg)
