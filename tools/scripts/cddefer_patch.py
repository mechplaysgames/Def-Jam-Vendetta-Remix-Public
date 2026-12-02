import sys
cd, sched = sys.argv[1], sys.argv[2]
s=open(cd).read()
if 'ps2xFlushDeferredCdCallbacks' in s: print('cd already')
else:
    assert 'queueCdUserCallback' in s, 'apply cdcb_patch.py first'
    old='''            GuestInvocation invocation{};
            invocation.kind = GuestInvocationKind::RpcCallback;
            invocation.context = callbackCtx;
            runtime->eeScheduler().queueInvocation(std::move(invocation));
        }'''
    new='''            // Host reads finish instantly, but games set up their bookkeeping after issuing the
            // read (Def Jam Vendetta stores the job's completion callback and slot afterwards).
            // Deliver the completion on the next VBlank, like a real drive finishing a few ms later.
            g_deferredCdCallbacks.push_back(callbackCtx);
        }'''
    assert s.count(old)==1; s=s.replace(old,new)
    s=s.replace('''        uint32_t g_cdUserCallbackGp = 0u;''','''        uint32_t g_cdUserCallbackGp = 0u;
        std::vector<R5900Context> g_deferredCdCallbacks;''',1)
    s=s.rstrip()+'''

// Called by the EE scheduler on VBlank start (executor thread): deliver deferred CD completions.
void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime)
{
    using ps2_stubs::g_deferredCdCallbacks;
    if (!runtime || g_deferredCdCallbacks.empty())
    {
        return;
    }
    std::vector<R5900Context> pending;
    pending.swap(g_deferredCdCallbacks);
    for (const R5900Context &callbackCtx : pending)
    {
        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::RpcCallback;
        invocation.context = callbackCtx;
        runtime->eeScheduler().queueInvocation(std::move(invocation));
    }
}
'''
    if '#include <vector>' not in s: s='#include <vector>\n'+s
    open(cd,'w').write(s); print('cd patched')
t=open(sched).read()
if 'ps2xFlushDeferredCdCallbacks' in t: print('sched already')
else:
    t=t.replace('#include "runtime/ee_scheduler.h"\n','#include "runtime/ee_scheduler.h"\n\nclass PS2Runtime;\nvoid ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime); // Kernel/Stubs/CD.cpp\n',1)
    old='''        dispatchIrq(false, 2u);
        break;
    case EeEventType::ExternalWake:'''
    new='''        ps2xFlushDeferredCdCallbacks(&m_runtime);
        dispatchIrq(false, 2u);
        break;
    case EeEventType::ExternalWake:'''
    assert t.count(old)==1; t=t.replace(old,new); open(sched,'w').write(t); print('sched patched')
