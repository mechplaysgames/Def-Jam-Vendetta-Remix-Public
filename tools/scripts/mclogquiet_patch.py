#!/usr/bin/env python3
"""Memory card lines in run.log: the menus ask for the card's state many times a second, which filled the log with one
endless line. It is now logged when the answer changes, and every entry ends its line.

Usage: mclogquiet_patch.py <PS2Recomp root>
"""
import sys

p = sys.argv[1] + '/ps2xRuntime/src/lib/Kernel/Stubs/MemoryCard.cpp'
s = open(p).read()
if 'mclogquiet_patch.py' in s:
    print('already patched')
    sys.exit(0)
for old, new in [
    ('''        RUNTIME_LOG("[MC] GetInfo port=" << port << " type=" << cardType
                                         << " free=" << freeBlocks << " format=" << format
                                         << " result=" << result);
''', '''        // the menus poll this: only a new answer is logged (mclogquiet_patch.py)
        static std::atomic<uint64_t> s_lastLogged[2]{};
        const uint64_t answer = 1u | (static_cast<uint64_t>(cardType & 0xFF) << 1) | (static_cast<uint64_t>(format & 0xFF) << 9) |
                                (static_cast<uint64_t>(result & 0xFF) << 17) | (static_cast<uint64_t>(static_cast<uint32_t>(freeBlocks)) << 25);
        if (s_lastLogged[port & 1].exchange(answer) != answer)
            RUNTIME_LOG("[MC] GetInfo port=" << port << " type=" << cardType
                                             << " free=" << freeBlocks << " format=" << format
                                             << " result=" << result << std::endl);
'''),
    ('''        RUNTIME_LOG("[MC] Sync cmd=" << cmd << " result=" << result);
''', '''        if (cmd != kMcCmdGetInfo)
            RUNTIME_LOG("[MC] Sync cmd=" << cmd << " result=" << result << std::endl);
'''),
]:
    assert s.count(old) == 1, old
    s = s.replace(old, new)
if '#include <atomic>' not in s:
    s = s.replace('#include ', '#include <atomic>\n#include ', 1)
open(p, 'w').write(s)
print('patched')
