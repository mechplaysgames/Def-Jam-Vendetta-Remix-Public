import sys
cd, sched = sys.argv[1], sys.argv[2]
s=open(cd).read()
if 'kCdCompletionDelayCycles' in s: print('cd already')
else:
    assert 'ps2xFlushDeferredCdCallbacks' in s, 'apply cddefer_patch.py first'
    s=s.replace('''        std::vector<R5900Context> g_deferredCdCallbacks;''','''        struct DeferredCdCallback
        {
            R5900Context context;
            uint64_t firstSeenCycle = 0u; // set by the scheduler hook the first time it sees the entry
            bool seen = false;
        };
        std::vector<DeferredCdCallback> g_deferredCdCallbacks;''',1)
    s=s.replace('''            g_deferredCdCallbacks.push_back(callbackCtx);''','''            g_deferredCdCallbacks.push_back(DeferredCdCallback{callbackCtx});''',1)
    a=s.index('// Called by the EE scheduler on VBlank start')
    s=s[:a]+'''// Called by the EE scheduler (executor thread). Delivers CD completions once ~0.7 ms of EE time has
// passed since the read (so the game can finish its own bookkeeping first), or on VBlank (force).
void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime, uint64_t nowCycle, bool force)
{
    using ps2_stubs::g_deferredCdCallbacks;
    constexpr uint64_t kCdCompletionDelayCycles = 200000u;
    if (!runtime || g_deferredCdCallbacks.empty())
    {
        return;
    }
    std::vector<R5900Context> due;
    auto it = g_deferredCdCallbacks.begin();
    while (it != g_deferredCdCallbacks.end())
    {
        if (!it->seen)
        {
            it->seen = true;
            it->firstSeenCycle = nowCycle;
        }
        if (force || nowCycle - it->firstSeenCycle >= kCdCompletionDelayCycles)
        {
            due.push_back(it->context);
            it = g_deferredCdCallbacks.erase(it);
        }
        else
        {
            ++it;
        }
    }
    for (const R5900Context &callbackCtx : due)
    {
        GuestInvocation invocation{};
        invocation.kind = GuestInvocationKind::RpcCallback;
        invocation.context = callbackCtx;
        runtime->eeScheduler().queueInvocation(std::move(invocation));
    }
}
'''
    open(cd,'w').write(s); print('cd patched')
t=open(sched).read()
if 'ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime, uint64_t' in t: print('sched already')
else:
    t=t.replace('void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime); // Kernel/Stubs/CD.cpp','void ps2xFlushDeferredCdCallbacks(PS2Runtime *runtime, uint64_t nowCycle, bool force); // Kernel/Stubs/CD.cpp',1)
    t=t.replace('        ps2xFlushDeferredCdCallbacks(&m_runtime);\n','        ps2xFlushDeferredCdCallbacks(&m_runtime, m_eeCycle, true);\n',1)
    old='''void EeScheduler::processPendingEvents()
{
    assertExecutor();
    processDueDeadlines();'''
    new='''void EeScheduler::processPendingEvents()
{
    assertExecutor();
    ps2xFlushDeferredCdCallbacks(&m_runtime, m_eeCycle, false);
    processDueDeadlines();'''
    assert t.count(old)==1; t=t.replace(old,new); open(sched,'w').write(t); print('sched patched')
