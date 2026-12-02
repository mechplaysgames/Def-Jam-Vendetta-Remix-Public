#!/usr/bin/env python3
"""Run EE interrupt/alarm/callback handlers on stacks in kernel RAM (0x40000-0x80000), not in the
bottom 256 KB of the game's own main stack.

Def Jam Vendetta's crt0 sets up a 1 MB main stack at 0x1F00000-0x2000000, which covers the area the
runtime carves callback stacks from. The old fallback kept the bottom of that guest stack for
callbacks ("the main thread rarely grows that far"), but it does at fight start and on the victory
screen: a vblank handler then overwrote a saved return address in a live frame, the main thread
"returned" to address 0 and the game froze. Real PS2 handlers run on the kernel's stack in kernel
RAM, which games never touch; the runtime keeps nothing there.
Usage: stackfix_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "kKernelCallbackStackBase" in s:
    print("already patched", p)
    sys.exit(0)

old = """    constexpr uint32_t kMinAsyncCallbackArea = 0x40000u; // 256 KB
    if (newTop < m_asyncCallbackStackFloor + kMinAsyncCallbackArea)
    {
        const uint64_t keepTop = static_cast<uint64_t>(m_asyncCallbackStackFloor) + kMinAsyncCallbackArea;
        newTop = static_cast<uint32_t>(std::min<uint64_t>(keepTop, std::min<uint64_t>(end, m_asyncCallbackStackTop)));
        std::cerr << "[runtime] guest stack 0x" << std::hex << base << "-0x" << end
                  << " covers the async callback area; reserving 0x" << m_asyncCallbackStackFloor
                  << "-0x" << newTop << " (bottom of guest stack) for callbacks" << std::dec << std::endl;
    }
    m_asyncCallbackStackTop = newTop;"""
new = """    constexpr uint32_t kMinAsyncCallbackArea = 0x40000u; // 256 KB
    if (newTop < m_asyncCallbackStackFloor + kMinAsyncCallbackArea)
    {
        // No room left above the heap: put handler stacks in kernel RAM, where the PS2 kernel runs
        // interrupt handlers. Games load at 0x100000 and never use 0x00000-0x7FFFF.
        constexpr uint32_t kKernelCallbackStackBase = 0x40000u;
        constexpr uint32_t kKernelCallbackStackTop = 0x80000u;
        if (m_asyncCallbackStackTop == PS2_RAM_SIZE || m_asyncCallbackStackFloor >= kKernelCallbackStackTop)
        {
            m_asyncCallbackStackFloor = kKernelCallbackStackBase;
            m_asyncCallbackStackTop = kKernelCallbackStackTop;
            std::cerr << "[runtime] guest stack 0x" << std::hex << base << "-0x" << end
                      << " covers the async callback area; callback stacks moved to kernel RAM 0x"
                      << kKernelCallbackStackBase << "-0x" << kKernelCallbackStackTop << std::dec << std::endl;
        }
        return;
    }
    m_asyncCallbackStackTop = newTop;"""
assert s.count(old) == 1, "callback stack fallback not found"
s = s.replace(old, new, 1)
p.write_text(s)
print("patched", p)
