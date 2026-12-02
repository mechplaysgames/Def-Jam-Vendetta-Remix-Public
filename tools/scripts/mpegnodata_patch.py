import sys
p=sys.argv[1]; s=open(p).read()
if 'kMpegCbNodata' in s: print('already'); raise SystemExit
# 1) helper after dispatchGuestStreamCallback definition
anchor='''        void dispatchStreamCallbacks(uint8_t *rdram,'''
helper='''        // libmpeg sceMpegCbNodata: the decoder asks the game for more bitstream; games that feed video
        // with sceMpegAddBs from this callback (e.g. Def Jam Vendetta's EA movie player) otherwise never
        // provide input and sceMpegGetPicture waits forever.
        constexpr uint32_t kMpegCbNodata = 1u;
        std::mutex g_mpegNodataMutex;
        std::unordered_map<uint32_t, uint32_t> g_mpegNodataInFlight;

        void requestMpegNodata(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime, uint32_t mpegAddr,
                               const std::vector<MpegRegisteredCallback> &nodataCallbacks)
        {
            for (const MpegRegisteredCallback &callback : nodataCallbacks)
            {
                if (callback.func == 0u || !runtime->hasFunction(callback.func))
                    continue;
                {
                    std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
                    if (g_mpegNodataInFlight[mpegAddr] != 0u)
                        return;
                    ++g_mpegNodataInFlight[mpegAddr];
                }
                const uint32_t cbDataAddr = runtime->guestMalloc(kMpegCallbackDataSize, 16u);
                if (cbDataAddr == 0u)
                {
                    std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
                    g_mpegNodataInFlight[mpegAddr] = 0u;
                    return;
                }
                MpegStreamCallbackEvent event{};
                event.mpegAddr = mpegAddr;
                event.streamType = kMpegCbNodata; // sceMpegCbData.type
                (void)writeMpegCallbackData(rdram, cbDataAddr, event);

                R5900Context callbackCtx = *ctx;
                SET_GPR_U32(&callbackCtx, 4, mpegAddr);
                SET_GPR_U32(&callbackCtx, 5, cbDataAddr);
                SET_GPR_U32(&callbackCtx, 6, callback.data);
                SET_GPR_U32(&callbackCtx, 7, 0u);
                SET_GPR_U32(&callbackCtx, 29, 0u);
                SET_GPR_U32(&callbackCtx, 31, 0u);
                callbackCtx.pc = callback.func;

                GuestInvocation invocation{};
                invocation.kind = GuestInvocationKind::RpcCallback;
                invocation.context = callbackCtx;
                invocation.onComplete = [runtime, cbDataAddr, mpegAddr](const R5900Context &, R5900Context &)
                {
                    runtime->guestFree(cbDataAddr);
                    std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
                    g_mpegNodataInFlight[mpegAddr] = 0u;
                };
                runtime->eeScheduler().queueInvocation(std::move(invocation));
                return; // one nodata request at a time
            }
        }

'''
assert s.count(anchor)==1; s=s.replace(anchor, helper+anchor,1)
# 2) in sceMpegGetPicture: collect nodata callbacks while locked, request before waiting
old='''                lock.unlock();
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,'''
new='''                std::vector<MpegRegisteredCallback> nodataCallbacks;
                if (auto cbs = g_mpeg_stub_state.callbacksByMpeg.find(mpegAddr); cbs != g_mpeg_stub_state.callbacksByMpeg.end())
                {
                    for (const MpegRegisteredCallback &callback : cbs->second)
                        if (!callback.stream && callback.type == kMpegCbNodata)
                            nodataCallbacks.push_back(callback);
                }
                lock.unlock();
                if (!nodataCallbacks.empty())
                    requestMpegNodata(rdram, ctx, runtime, mpegAddr, nodataCallbacks);
                runtime->eeScheduler().waitExternal(
                    EeWaitReason::Mpeg,
                    kMpegPictureWaitType,
                    mpegAddr,'''
assert s.count(old)==1, 'getpicture anchor'; s=s.replace(old,new)
for inc in ('#include <unordered_map>','#include <mutex>'):
    if inc not in s: s=inc+'\n'+s
open(p,'w').write(s); print('patched')
