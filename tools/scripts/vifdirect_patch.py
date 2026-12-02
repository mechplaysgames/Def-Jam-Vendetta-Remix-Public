#!/usr/bin/env python3
"""VIF1 DIRECT: continue a GIF IMAGE transfer in the *next* DIRECT command.

Games (Def Jam Vendetta's small font) send   DIRECT{A+D TRXDIR, IMAGE tag}  then
DIRECT{pixels}. When a DIRECT block ended with IMAGE data still owed, the runtime
treated the following VIF stream bytes as raw pixels - including the next VIF
codes (8 bytes), so every glyph landed 16 T4 pixels to the right and lost its
last 8 bytes: the menu text came out as dots and slivers.

Now an IMAGE transfer that outlives a complete DIRECT block is resumed with the
data of the following DIRECT/DIRECTHL command. A DIRECT that is cut by the end of
the DMA chunk still continues with the raw bytes of the next chunk (old behaviour).
Usage: vifdirect_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/runtime/ps2_memory.h"
vif = root / "ps2xRuntime/src/lib/ps2_vif1_interpreter.cpp"

h = hdr.read_text()
if "m_vif1Path2GifImageOwedQwc" not in h:
    old = "    uint32_t m_vif1PendingPath2ImageQwc = 0u;\n"
    assert h.count(old) == 1
    h = h.replace(old, old + "    uint32_t m_vif1Path2GifImageOwedQwc = 0u;\n", 1)
    hdr.write_text(h)
    print("patched", hdr)

s = vif.read_text()
if "m_vif1Path2GifImageOwedQwc" in s:
    print("already patched", vif)
    sys.exit(0)

old = ("            if (qwCount > 0)\n"
       "            {\n"
       "                const bool directHl = (opcode == VIF_DIRECTHL);\n"
       "                submitGifPacket(GifPathId::Path2, data + pos, qwCount * 16, true, directHl);\n"
       "\n"
       "                const uint32_t pendingImageQw = pendingGifImageQwc(data + pos, qwCount * 16u);\n"
       "                if (pendingImageQw != 0u)\n"
       "                {\n"
       "                    m_vif1PendingPath2ImageQwc = pendingImageQw;\n"
       "                    m_vif1PendingPath2DirectHl = directHl;\n"
       "                }\n"
       "            }\n")
assert s.count(old) == 1, "DIRECT block"
new = ("            if (qwCount > 0)\n"
       "            {\n"
       "                const bool directHl = (opcode == VIF_DIRECTHL);\n"
       "                const uint8_t *directData = data + pos;\n"
       "                uint32_t directQw = qwCount;\n"
       "                if (m_vif1Path2GifImageOwedQwc != 0u)\n"
       "                {\n"
       "                    // an IMAGE tag from an earlier DIRECT still expects these qwords\n"
       "                    const uint32_t chunkQw = std::min<uint32_t>(m_vif1Path2GifImageOwedQwc, directQw);\n"
       "                    std::vector<uint8_t> imagePacket(16u + static_cast<size_t>(chunkQw) * 16u, 0u);\n"
       "                    const uint64_t imageTag =\n"
       "                        static_cast<uint64_t>(chunkQw & 0x7FFFu) |\n"
       "                        ((m_vif1Path2GifImageOwedQwc == chunkQw) ? (1ull << 15) : 0ull) |\n"
       "                        (static_cast<uint64_t>(kGifFmtImage) << 58);\n"
       "                    std::memcpy(imagePacket.data(), &imageTag, sizeof(imageTag));\n"
       "                    std::memcpy(imagePacket.data() + 16u, directData, static_cast<size_t>(chunkQw) * 16u);\n"
       "                    submitGifPacket(GifPathId::Path2, imagePacket.data(), static_cast<uint32_t>(imagePacket.size()), true, directHl);\n"
       "                    m_vif1Path2GifImageOwedQwc -= chunkQw;\n"
       "                    directData += static_cast<size_t>(chunkQw) * 16u;\n"
       "                    directQw -= chunkQw;\n"
       "                }\n"
       "                if (directQw > 0u)\n"
       "                {\n"
       "                    submitGifPacket(GifPathId::Path2, directData, directQw * 16u, true, directHl);\n"
       "                    const uint32_t pendingImageQw = pendingGifImageQwc(directData, directQw * 16u);\n"
       "                    if (pendingImageQw != 0u)\n"
       "                    {\n"
       "                        if (truncated)\n"
       "                        {\n"
       "                            // the rest of this DIRECT arrives with the next DMA chunk\n"
       "                            m_vif1PendingPath2ImageQwc = pendingImageQw;\n"
       "                            m_vif1PendingPath2DirectHl = directHl;\n"
       "                        }\n"
       "                        else\n"
       "                        {\n"
       "                            // the IMAGE data follows in a later DIRECT command\n"
       "                            m_vif1Path2GifImageOwedQwc = pendingImageQw;\n"
       "                        }\n"
       "                    }\n"
       "                }\n"
       "            }\n")
s = s.replace(old, new, 1)
vif.write_text(s)
print("patched", vif)
