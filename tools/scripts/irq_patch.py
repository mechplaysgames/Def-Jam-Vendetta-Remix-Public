import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_IRQ_TRACE' in s: print('already'); raise SystemExit
old='''void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)
{
    assertExecutor();
    const uint32_t mask = dmac ? m_enabledDmacMask : m_enabledIntcMask;
    if (cause < 32u && (mask & (1u << cause)) == 0u)
    {
        return;
    }'''
new='''void EeScheduler::dispatchIrq(bool dmac, uint32_t cause)
{
    assertExecutor();
    const uint32_t mask = dmac ? m_enabledDmacMask : m_enabledIntcMask;
    // Optional IRQ trace (PS2X_IRQ_TRACE=1): first 8 dispatches per source, then every 256th.
    static const bool s_irqTrace = []()
    {
        const char *v = std::getenv("PS2X_IRQ_TRACE");
        return v && v[0] != '\\0' && v[0] != '0';
    }();
    if (s_irqTrace && cause < 32u)
    {
        static uint64_t s_counts[2][32] = {};
        const uint64_t n = ++s_counts[dmac ? 1 : 0][cause];
        if (n <= 8u || (n % 256u) == 0u)
        {
            size_t handlerCount = 0u;
            for (const auto &[id, handler] : (dmac ? m_dmacHandlers : m_intcHandlers))
            {
                (void)id;
                if (handler.cause == cause)
                {
                    ++handlerCount;
                }
            }
            std::cerr << "[irq] " << (dmac ? "dmac" : "intc") << " cause=" << cause << " n=" << n
                      << " enabled=" << (((mask >> cause) & 1u) != 0u) << " handlers=" << handlerCount
                      << " eeCycle=" << m_eeCycle << std::endl;
        }
    }
    if (cause < 32u && (mask & (1u << cause)) == 0u)
    {
        return;
    }'''
assert s.count(old)==1; s=s.replace(old,new)
if '#include <cstdlib>' not in s: s='#include <cstdlib>\n'+s
if '#include <iostream>' not in s: s='#include <iostream>\n'+s
open(p,'w').write(s); print('patched')
