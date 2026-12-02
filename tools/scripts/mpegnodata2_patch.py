import sys
p=sys.argv[1]; s=open(p).read()
if 'keep asking while the decoder' in s: print('already'); raise SystemExit
assert 'requestMpegNodata' in s, 'apply mpegnodata_patch.py first'
old='''                invocation.onComplete = [runtime, cbDataAddr, mpegAddr](const R5900Context &, R5900Context &)
                {
                    runtime->guestFree(cbDataAddr);
                    std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
                    g_mpegNodataInFlight[mpegAddr] = 0u;
                };'''
new='''                invocation.onComplete = [rdram, runtime, cbDataAddr, mpegAddr, callbackCtx, nodataCallbacks](const R5900Context &, R5900Context &)
                {
                    runtime->guestFree(cbDataAddr);
                    {
                        std::lock_guard<std::mutex> lock(g_mpegNodataMutex);
                        g_mpegNodataInFlight[mpegAddr] = 0u;
                    }
                    // keep asking while the decoder still has no picture (one AddBs chunk rarely holds a frame)
                    bool needMore = false;
                    {
                        std::lock_guard<std::mutex> lock(g_mpeg_stub_mutex);
                        MpegPlaybackState &playback = getPlaybackState(mpegAddr);
                        needMore = playback.decodedFrames.empty() && !playback.streamEnded && !playback.decoderFailed &&
                                   !g_mpeg_stub_state.currentCdStreamEofSeen;
                    }
                    if (needMore)
                    {
                        R5900Context ctxCopy = callbackCtx;
                        requestMpegNodata(rdram, &ctxCopy, runtime, mpegAddr, nodataCallbacks);
                    }
                };'''
assert s.count(old)==1; s=s.replace(old,new)
open(p,'w').write(s); print('patched')
