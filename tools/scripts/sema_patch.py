import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_SEMA_TRACE' in s: print('already'); raise SystemExit
helper='''
namespace
{
    // Optional tracing of semaphore syscalls: PS2X_SEMA_TRACE=1
    bool semaTraceEnabled()
    {
        static const bool enabled = []()
        {
            const char *v = std::getenv("PS2X_SEMA_TRACE");
            return v && v[0] != '\\0' && v[0] != '0';
        }();
        return enabled;
    }

    void semaTrace(const char *op, R5900Context *ctx, int id, int result, bool hasResult)
    {
        if (!semaTraceEnabled() || !ctx)
        {
            return;
        }
        std::cerr << "[sema] " << op << " id=" << id;
        if (hasResult)
        {
            std::cerr << " -> " << result;
        }
        std::cerr << " ra=0x" << std::hex << getRegU32(ctx, 31) << std::dec << std::endl;
    }
}
'''
anchor='    void CreateSema(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)'
assert s.count(anchor)==1
# insert helper before the namespace that contains CreateSema: put it right before the function inside same namespace scope
s=s.replace(anchor, helper.replace('\nnamespace\n{','\n    namespace\n    {').replace('\n}\n','\n    }\n')+'\n'+anchor,1)
old_create='''        setReturnS32(ctx,
                     scheduler(rdram, ctx, runtime)
                         .createSemaphore(param->init_count,
                                          param->max_count,
                                          param->attr,
                                          param->option));
    }'''
new_create='''        const int createdId = scheduler(rdram, ctx, runtime)
                                  .createSemaphore(param->init_count,
                                                   param->max_count,
                                                   param->attr,
                                                   param->option);
        if (semaTraceEnabled())
        {
            std::cerr << "[sema] create init=" << param->init_count << " max=" << param->max_count << ' ';
        }
        semaTrace("created", ctx, createdId, 0, false);
        setReturnS32(ctx, createdId);
    }'''
assert s.count(old_create)==1; s=s.replace(old_create,new_create)
for name,impl in (('SignalSema','signalSemaphoreImpl(rdram, ctx, runtime, false);'),('iSignalSema','signalSemaphoreImpl(rdram, ctx, runtime, true);')):
    old=f'''    void {name}(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {{
        {impl}
    }}'''
    new=f'''    void {name}(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {{
        semaTrace("{name}", ctx, static_cast<int>(getRegU32(ctx, 4)), 0, false);
        {impl}
    }}'''
    assert s.count(old)==1, name; s=s.replace(old,new)
old='''        scheduler(rdram, ctx, runtime).waitSemaphore(static_cast<int>(getRegU32(ctx, 4)));'''
new='''        semaTrace("WaitSema", ctx, static_cast<int>(getRegU32(ctx, 4)), 0, false);
        scheduler(rdram, ctx, runtime).waitSemaphore(static_cast<int>(getRegU32(ctx, 4)));'''
assert s.count(old)==1; s=s.replace(old,new)
old='''        setReturnS32(ctx,
                     scheduler(rdram, ctx, runtime).pollSemaphore(static_cast<int>(getRegU32(ctx, 4))));'''
new='''        const int pollResult = scheduler(rdram, ctx, runtime).pollSemaphore(static_cast<int>(getRegU32(ctx, 4)));
        semaTrace("PollSema", ctx, static_cast<int>(getRegU32(ctx, 4)), pollResult, true);
        setReturnS32(ctx, pollResult);'''
assert s.count(old)==1; s=s.replace(old,new)
if '#include <cstdlib>' not in s: s='#include <cstdlib>\n#include <iostream>\n'+s
open(p,'w').write(s); print('patched')
