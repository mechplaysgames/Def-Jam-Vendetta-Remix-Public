import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_CD_TRACE' in s: print('already'); raise SystemExit
assert 'queueCdUserCallback' in s, 'apply cdcb_patch.py first'
# helper
s=s.replace('''        // Guest function registered with sceCdCallback(); invoked when a CD command completes.''','''        bool cdTraceEnabled()
        {
            static const bool enabled = []()
            {
                const char *v = std::getenv("PS2X_CD_TRACE");
                return v && v[0] != '\\0' && v[0] != '0';
            }();
            return enabled;
        }

        // Guest function registered with sceCdCallback(); invoked when a CD command completes.''',1)
old='''        sceCdReadSync(rdram, ctx, runtime);'''
new='''        const uint32_t traceLbn = getRegU32(ctx, 4), traceSectors = getRegU32(ctx, 5), traceBuf = getRegU32(ctx, 6);
        const uint32_t traceRa = getRegU32(ctx, 31);
        sceCdReadSync(rdram, ctx, runtime);
        if (cdTraceEnabled())
        {
            std::cerr << "[cd] sceCdRead lbn=0x" << std::hex << traceLbn << " sectors=0x" << traceSectors
                      << " buf=0x" << traceBuf << " ra=0x" << traceRa << std::dec
                      << " -> " << static_cast<int32_t>(getRegU32(ctx, 2)) << " err=" << g_lastCdError
                      << " callback=0x" << std::hex << g_cdUserCallback << std::dec << std::endl;
        }'''
assert s.count(old)==1; s=s.replace(old,new)
old='''        g_cdUserCallback = getRegU32(ctx, 4);
        g_cdUserCallbackGp = getRegU32(ctx, 28);'''
new=old+'''
        if (cdTraceEnabled())
        {
            std::cerr << "[cd] sceCdCallback new=0x" << std::hex << g_cdUserCallback << " old=0x" << previous
                      << " ra=0x" << getRegU32(ctx, 31) << std::dec << std::endl;
        }'''
assert s.count(old)==1; s=s.replace(old,new)
for fn,body in (('sceCdSync','        setReturnS32(ctx, 0); // 0 = completed/not busy\n'),('sceCdGetError','        setReturnS32(ctx, g_lastCdError);\n')):
    old=f'    void {fn}(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)\n    {{\n{body}    }}'
    assert s.count(old)==1, fn
    new=f'''    void {fn}(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {{
{body}        if (cdTraceEnabled())
        {{
            static uint32_t s_count = 0u;
            if (++s_count <= 64u || (s_count % 256u) == 0u)
            {{
                std::cerr << "[cd] {fn} a0=" << getRegU32(ctx, 4) << " -> " << static_cast<int32_t>(getRegU32(ctx, 2))
                          << " n=" << s_count << " ra=0x" << std::hex << getRegU32(ctx, 31) << std::dec << std::endl;
            }}
        }}
    }}'''
    s=s.replace(old,new)
if '#include <cstdlib>' not in s: s='#include <cstdlib>\n'+s
if '#include <iostream>' not in s: s='#include <iostream>\n'+s
open(p,'w').write(s); print('patched')
