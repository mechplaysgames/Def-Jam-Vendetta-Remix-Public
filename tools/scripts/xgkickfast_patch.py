#!/usr/bin/env python3
"""Cheaper XGKICK (VU1 handing geometry to the GS), same results.

Every XGKICK started with `m_xgkick = {}`, which also cleared the 64 KB packet buffer, and copied each qword into it
a byte at a time with a modulo per byte. On The Face Club, with fighting on screen, VU1 kicks about 22,000 times a
second: that is about 1.4 GB/s of clearing on the game thread for packets of a few hundred bytes, and about 90 ms
of every second (PS2X_VU1_PROFILE=1 measured 275 ms/s inside XGKICK, of it about 185 ms/s the GS packet itself).
Now only the small fields are reset (the buffer is only ever read up to the bytes copied in), and a qword that does
not wrap around the end of VU1 data memory is copied in one go.
PS2X_XGKICK_SLOW=1 brings back the old way, for comparison.
Usage: xgkickfast_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
s = p.read_text()
if "PS2X_XGKICK_SLOW" in s:
    print("xgkickfast_patch: already patched")
    sys.exit(0)

def rep(old, new, what):
    global s
    if s.count(old) != 1:
        sys.exit(f"xgkickfast_patch: anchor not found/unique: {what}")
    s = s.replace(old, new, 1)

rep('''    const uint32_t sourceAddress = (qwordAddress * 16u) % m_activeVuDataSize;
    m_xgkick = {};
    m_xgkick.active = true;''',
    '''    const uint32_t sourceAddress = (qwordAddress * 16u) % m_activeVuDataSize;
    static const bool s_slow = std::getenv("PS2X_XGKICK_SLOW") != nullptr; // xgkickfast_patch.py
    if (s_slow)
        m_xgkick = {};
    else
    {
        // the 64 KB packet buffer is only read up to the bytes copied in: no need to clear it every time
        m_xgkick.sourceAddress = 0;
        m_xgkick.totalBytes = 0;
        m_xgkick.copiedBytes = 0;
        m_xgkick.currentTagEnd = 0;
        m_xgkick.cycleCredit = 0;
        m_xgkick.issueCycle = 0;
        m_xgkick.active = false;
        m_xgkick.currentTagEop = false;
    }
    m_xgkick.active = true;''', "startXgkick reset")

rep('''        const uint32_t qwordOffset = m_xgkick.copiedBytes;
        for (uint32_t i = 0; i < 16u; ++i)
        {
            const uint32_t source = (m_xgkick.sourceAddress + m_xgkick.copiedBytes + i) % m_activeVuDataSize;
            m_xgkick.packet[m_xgkick.copiedBytes + i] = m_activeVuData[source];
        }
        m_xgkick.copiedBytes += 16u;''',
    '''        const uint32_t qwordOffset = m_xgkick.copiedBytes;
        static const bool s_slowCopy = std::getenv("PS2X_XGKICK_SLOW") != nullptr; // xgkickfast_patch.py
        const uint32_t first = (m_xgkick.sourceAddress + m_xgkick.copiedBytes) % m_activeVuDataSize;
        if (!s_slowCopy && first + 16u <= m_activeVuDataSize)
            std::memcpy(m_xgkick.packet.data() + m_xgkick.copiedBytes, m_activeVuData + first, 16u); // no wrap: one copy
        else
            for (uint32_t i = 0; i < 16u; ++i)
            {
                const uint32_t source = (m_xgkick.sourceAddress + m_xgkick.copiedBytes + i) % m_activeVuDataSize;
                m_xgkick.packet[m_xgkick.copiedBytes + i] = m_activeVuData[source];
            }
        m_xgkick.copiedBytes += 16u;''', "progressXgkick copy")

if "#include <cstdlib>" not in s:
    first_include = s.index("#include")
    s = s[:first_include] + "#include <cstdlib>\n" + s[first_include:]
if "#include <cstring>" not in s:
    first_include = s.index("#include")
    s = s[:first_include] + "#include <cstring>\n" + s[first_include:]
p.write_text(s)
print("xgkickfast_patch: ok")
