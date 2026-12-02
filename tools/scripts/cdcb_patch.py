import sys
p=sys.argv[1]; s=open(p).read()
if 'g_cdUserCallback' in s: print('already'); raise SystemExit
old_cb='''    void sceCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        setReturnS32(ctx, 0);
    }'''
new_cb='''    void sceCdCallback(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        (void)rdram;
        (void)runtime;
        const uint32_t previous = g_cdUserCallback;
        g_cdUserCallback = getRegU32(ctx, 4);
        g_cdUserCallbackGp = getRegU32(ctx, 28);
        setReturnU32(ctx, previous);
    }'''
assert s.count(old_cb)==1; s=s.replace(old_cb,new_cb)
old_rd='    void sceCdRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)\n    {'
assert s.count(old_rd)==1
s=s.replace(old_rd,'''    namespace
    {
        // Guest function registered with sceCdCallback(); invoked when a CD command completes.
        uint32_t g_cdUserCallback = 0u;
        uint32_t g_cdUserCallbackGp = 0u;

        void queueCdUserCallback(R5900Context *ctx, PS2Runtime *runtime, uint32_t function)
        {
            if (g_cdUserCallback == 0u || !ctx || !runtime || !runtime->hasFunction(g_cdUserCallback))
            {
                return;
            }
            R5900Context callbackCtx = *ctx;
            SET_GPR_U32(&callbackCtx, 4, function); // SCECdFuncRead = 1, ...
            SET_GPR_U32(&callbackCtx, 28, g_cdUserCallbackGp);
            SET_GPR_U32(&callbackCtx, 29, 0u);
            SET_GPR_U32(&callbackCtx, 31, 0u);
            callbackCtx.pc = g_cdUserCallback;

            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::RpcCallback;
            invocation.context = callbackCtx;
            runtime->eeScheduler().queueInvocation(std::move(invocation));
        }
    }


    static void sceCdReadSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime);

    void sceCdRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        sceCdReadSync(rdram, ctx, runtime);
        // Reads complete immediately on the host; notify games that wait on the CD callback
        // (e.g. Def Jam Vendetta's streaming thread) as the real drive would on completion.
        if (static_cast<int32_t>(getRegU32(ctx, 2)) == 1)
        {
            queueCdUserCallback(ctx, runtime, 1u);
        }
    }

    static void sceCdReadSync(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {''',1)
open(p,'w').write(s); print('patched')
