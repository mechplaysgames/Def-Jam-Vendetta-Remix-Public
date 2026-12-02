import sys
p=sys.argv[1]; s=open(p).read()
if 'ps2_stubs::sceSifSendCmd' in s: print('already'); raise SystemExit
start=s.index('    void sceSifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)\n    {')
end=s.index('    void sceRpcGetPacket(', start)
new='''    void sceSifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        static int logCount = 0;
        if (logCount < 5)
        {
            uint32_t destExtra = 0;
            readStackU32(rdram, getRegU32(ctx, 29), 0x10, destExtra);
            RUNTIME_LOG("[sceSifSendCmd] cid=0x" << std::hex << getRegU32(ctx, 4)
                                                 << " packet=0x" << getRegU32(ctx, 5)
                                                 << " psize=0x" << getRegU32(ctx, 6)
                                                 << " extra=0x" << destExtra << std::dec << std::endl);
            ++logCount;
        }
        // The stub copies extra data into IOP memory (not EE RAM at the IOP address) and delivers the
        // packet to the IOP module's registered command handler.
        ps2_stubs::sceSifSendCmd(rdram, ctx, runtime);
    }

'''
s=s[:start]+new+s[end:]
decl='''namespace ps2_stubs
{
    void sceSifSendCmd(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime); // Kernel/Stubs/SIF.cpp
}

'''
i=s.index('namespace ps2_syscalls')
s=s[:i]+decl+s[i:]
open(p,'w').write(s); print('patched')
