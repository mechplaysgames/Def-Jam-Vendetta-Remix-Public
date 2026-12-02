import sys
p=sys.argv[1]; s=open(p).read()
if 's_lastWords' in s: print('already'); raise SystemExit
old='''            static uint32_t s_count = 0u;
            if (++s_count > 400u)
                return;'''
new='''            // Log only packets that differ from the previous one (status updates repeat every frame).
            static std::array<uint32_t, 8> s_lastWords{};
            static uint32_t s_repeats = 0u;
            std::array<uint32_t, 8> words{};
            for (size_t w = 0; packet && w < packetSize / 4u && w < 8u; ++w)
                std::memcpy(&words[w], static_cast<const uint8_t *>(packet) + w * 4u, 4u);
            if (words == s_lastWords)
            {
                ++s_repeats;
                return;
            }
            if (s_repeats)
                std::cerr << "[sif-cmd] (previous packet repeated " << s_repeats << " more times)" << std::endl;
            s_repeats = 0u;
            s_lastWords = words;
            static uint32_t s_count = 0u;
            if (++s_count > 400u)
                return;'''
assert s.count(old)==1; s=s.replace(old,new)
if '#include <array>' not in s: s='#include <array>\n'+s
open(p,'w').write(s); print('patched')
