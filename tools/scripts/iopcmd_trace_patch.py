import sys
p=sys.argv[1]; s=open(p).read()
if 's_traceWindowAfterCmd' in s: print('already'); raise SystemExit
assert 'deliverEeSifCommand' in s and 'PS2X_IOP_IMPORT_TRACE' in s
# global window counter (file scope, before first namespace)
i=s.index('namespace ')
s=s[:i]+'static int s_traceWindowAfterCmd = 0; // IOP import trace window opened by each EE SIF command\n\n'+s[i:]
s=s.replace('''                    if (n <= 24u)
                    {''','''                    if (n <= 24u || s_traceWindowAfterCmd > 0)
                    {
                        if (s_traceWindowAfterCmd > 0)
                            --s_traceWindowAfterCmd;''',1)
old='''            pendingGuestCallbacks.emplace(totalCycles + 64u,
                                          ScheduledGuestCallback{handler->second.function, handler->second.gp,
                                                                 iopPacket, handler->second.data});'''
new=old+'''
            {
                std::ostringstream out;
                out << "[IOP] EE SIF cmd " << cid << " -> handler 0x" << std::hex << handler->second.function
                    << " packet=0x" << iopPacket << " data=0x" << handler->second.data << std::dec << " size=" << size
                    << " words:";
                for (uint32_t w = 0; w < size / 4u && w < 12u; ++w)
                {
                    uint32_t word = 0;
                    std::memcpy(&word, packet.data() + w * 4u, 4u);
                    out << " " << std::hex << word;
                }
                log(LogLevel::Info, out.str());
                s_traceWindowAfterCmd = 64;
            }'''
assert s.count(old)==1; s=s.replace(old,new)
if '#include <cstring>' not in s: s='#include <cstring>\n'+s
open(p,'w').write(s); print('patched')
