import sys
p=sys.argv[1]; s=open(p).read()
if 'g_mpegWriteLimitBytes' in s: print('already'); raise SystemExit
# global limit used by both writers
anchor='        void writeBlankMpegFrame(uint8_t *rdram, uint32_t destAddr, uint32_t width, uint32_t height)'
s=s.replace(anchor,'''        // sceMpegGetPicture(mp, rgb32, mbcount) may only write mbcount * 1024 bytes; games size the buffer
        // from their own movie dimensions, so a full host-decoded frame can overrun it (0 = unlimited).
        thread_local uint64_t g_mpegWriteLimitBytes = 0u;
        inline bool mpegWriteAllowed(uint32_t destAddr, uint32_t addr, uint32_t bytes)
        {
            return g_mpegWriteLimitBytes == 0u ||
                   static_cast<uint64_t>(addr - destAddr) + bytes <= g_mpegWriteLimitBytes;
        }

'''+anchor,1)
# guard writes in both functions: they compute dst = getMemPtr(rdram, destAddr + offset) per row of 16 px (64 bytes)
old_blank='''                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }
                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        dst[x * 4u + 0u] = 0u;'''
new_blank='''                    const uint32_t rowAddr = destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u);
                    uint8_t *dst = mpegWriteAllowed(destAddr, rowAddr, 64u) ? getMemPtr(rdram, rowAddr) : nullptr;
                    if (!dst)
                    {
                        continue;
                    }
                    for (uint32_t x = 0u; x < 16u; ++x)
                    {
                        dst[x * 4u + 0u] = 0u;'''
assert s.count(old_blank)==1, 'blank'; s=s.replace(old_blank,new_blank)
old_dec='''                    uint8_t *dst = getMemPtr(
                        rdram,
                        destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u));
                    if (!dst)
                    {
                        continue;
                    }

                    for (uint32_t x = 0u; x < 16u; ++x)'''
new_dec='''                    const uint32_t rowAddr = destAddr + static_cast<uint32_t>(stripOffset + static_cast<size_t>(y) * 16u * 4u);
                    uint8_t *dst = mpegWriteAllowed(destAddr, rowAddr, 64u) ? getMemPtr(rdram, rowAddr) : nullptr;
                    if (!dst)
                    {
                        continue;
                    }

                    for (uint32_t x = 0u; x < 16u; ++x)'''
assert s.count(old_dec)==1, 'decoded'; s=s.replace(old_dec,new_dec)
# set the limit in sceMpegGetPicture around the writes
old='''        if (haveFrame)
        {
            writeDecodedFrameToGuest(rdram, imageAddr, frame);
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }'''
new='''        {
            const int32_t mbCount = static_cast<int32_t>(getRegU32(ctx, 6));
            g_mpegWriteLimitBytes = mbCount > 0 ? static_cast<uint64_t>(mbCount) * 1024u : 0u;
        }
        if (haveFrame)
        {
            writeDecodedFrameToGuest(rdram, imageAddr, frame);
        }
        else if (frameCount == 0u)
        {
            writeBlankMpegFrame(rdram, imageAddr, width, height);
        }
        g_mpegWriteLimitBytes = 0u;'''
assert s.count(old)==1, 'getpicture'; s=s.replace(old,new)
open(p,'w').write(s); print('patched')
