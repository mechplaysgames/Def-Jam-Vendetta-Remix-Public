import sys
p=sys.argv[1]; s=open(p).read()
if 'PS2X_SIF_TRACE' in s: print('already'); raise SystemExit
old='''        if (!rdram || !runtime || !packet || packetSize < 16u || packetSize > 112u)
            return false;

        SifCmdHandler registered{};
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            const auto handler = g_sifCmdHandlers.find(commandId);
            if (handler == g_sifCmdHandlers.end() || handler->second.function == 0u)
                return false;
            registered = handler->second;
        }

        if (!runtime->hasFunction(registered.function))
            return false;'''
new='''        static const bool s_trace = []()
        {
            const char *v = std::getenv("PS2X_SIF_TRACE");
            return v && v[0] != '\\0' && v[0] != '0';
        }();
        auto trace = [&](const char *what, uint32_t fn)
        {
            if (!s_trace)
                return;
            static uint32_t s_count = 0u;
            if (++s_count > 400u)
                return;
            std::cerr << "[sif-cmd] IOP->EE cid=" << commandId << " size=" << packetSize << ' ' << what
                      << " handler=0x" << std::hex << fn << " words:";
            for (size_t w = 0; packet && w < packetSize / 4u && w < 8u; ++w)
            {
                uint32_t word = 0;
                std::memcpy(&word, static_cast<const uint8_t *>(packet) + w * 4u, 4u);
                std::cerr << ' ' << word;
            }
            std::cerr << std::dec << std::endl;
        };
        if (!rdram || !runtime || !packet || packetSize < 16u || packetSize > 112u)
        {
            trace("DROP(bad args)", 0u);
            return false;
        }

        SifCmdHandler registered{};
        {
            std::lock_guard<std::mutex> lock(g_sifCmdStateMutex);
            const auto handler = g_sifCmdHandlers.find(commandId);
            if (handler == g_sifCmdHandlers.end() || handler->second.function == 0u)
            {
                trace("DROP(no EE handler)", 0u);
                return false;
            }
            registered = handler->second;
        }

        if (!runtime->hasFunction(registered.function))
        {
            trace("DROP(handler not recompiled)", registered.function);
            return false;
        }
        trace("queued", registered.function);'''
assert s.count(old)==1; s=s.replace(old,new)
for inc in ('#include <cstdlib>','#include <iostream>'):
    if inc not in s: s=inc+'\n'+s
open(p,'w').write(s); print('patched')
