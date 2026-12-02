#!/usr/bin/env python3
"""Continue a GIF IMAGE transfer across PATH3 packets.

GS::processGIFPacket parses every packet from a fresh GIFtag. When a game sends an
IMAGE tag whose NLOOP is larger than the DMA kick that carries it (EA's movie player
uploads each 16x448 strip as one tag spread over two kicks), the second half of the
pixels was parsed as GIFtags/registers. Result: every other 32-line band of the
movie stayed black and the GS got garbage register writes.

PATH3 now remembers how many IMAGE qwords are still owed and wraps the next
packet's leading data in a synthetic IMAGE tag (as the VIF1 DIRECT path already does).
Usage: path3carry_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])
mem = root / "ps2xRuntime/src/lib/ps2_memory.cpp"
hdr = root / "ps2xRuntime/include/runtime/ps2_memory.h"

h = hdr.read_text()
if "m_path3ImageCarryQwc" not in h:
    old = "    uint32_t m_vif1PendingPath2ImageQwc = 0u;\n"
    assert h.count(old) == 1
    h = h.replace(old, old + "    uint32_t m_path3ImageCarryQwc = 0u;\n", 1)
    hdr.write_text(h)
    print("patched", hdr)

s = mem.read_text()
if "ps2xGifImageOwedQwc" not in s:
    helper = r'''
// IMAGE qwords a packet's last GIFtag still expects beyond the end of the packet (0 if none).
static uint32_t ps2xGifImageOwedQwc(const uint8_t *data, uint32_t sizeBytes)
{
    uint32_t offset = 0u;
    while (offset + 16u <= sizeBytes)
    {
        uint64_t tagLo = 0u;
        std::memcpy(&tagLo, data + offset, sizeof(tagLo));
        offset += 16u;
        const uint32_t nloop = static_cast<uint32_t>(tagLo & 0x7FFFu);
        const uint32_t flg = static_cast<uint32_t>((tagLo >> 58) & 0x3u);
        uint32_t nreg = static_cast<uint32_t>((tagLo >> 60) & 0xFu);
        if (nreg == 0u)
            nreg = 16u;
        uint64_t payload = 0u;
        if (flg == 0u)
            payload = static_cast<uint64_t>(nloop) * nreg * 16ull;
        else if (flg == 1u)
            payload = ((static_cast<uint64_t>(nloop) * nreg * 8ull) + 15ull) & ~15ull;
        else
        {
            payload = static_cast<uint64_t>(nloop) * 16ull;
            const uint64_t avail = sizeBytes - offset;
            if (payload > avail)
                return static_cast<uint32_t>((payload - avail) / 16ull);
        }
        if (payload > static_cast<uint64_t>(sizeBytes - offset))
            return 0u;
        offset += static_cast<uint32_t>(payload);
    }
    return 0u;
}

'''
    anchor = "void PS2Memory::submitGifPacket(GifPathId pathId, const uint8_t *data, uint32_t sizeBytes, bool drainImmediately, bool path2DirectHl)\n{\n"
    assert s.count(anchor) == 1, "submitGifPacket anchor"
    s = s.replace(anchor, helper + anchor, 1)

    old = ("        flushMaskedPath3Packets(false);\n"
           "    }\n"
           "\n"
           "    if (m_gifArbiter)\n"
           "        m_gifArbiter->submit(pathId, data, sizeBytes, path2DirectHl);\n")
    assert s.count(old) == 1, "path3 submit site"
    new = ("        flushMaskedPath3Packets(false);\n"
           "\n"
           "        if (m_path3ImageCarryQwc != 0u)\n"
           "        {\n"
           "            const uint32_t availQw = sizeBytes / 16u;\n"
           "            const uint32_t chunkQw = std::min<uint32_t>(m_path3ImageCarryQwc, availQw);\n"
           "            std::vector<uint8_t> packet(16u + static_cast<size_t>(chunkQw) * 16u, 0u);\n"
           "            const uint64_t tag = static_cast<uint64_t>(chunkQw & 0x7FFFu) |\n"
           "                                 ((chunkQw == m_path3ImageCarryQwc) ? (1ull << 15) : 0ull) |\n"
           "                                 (2ull << 58);\n"
           "            std::memcpy(packet.data(), &tag, sizeof(tag));\n"
           "            std::memcpy(packet.data() + 16u, data, static_cast<size_t>(chunkQw) * 16u);\n"
           "            m_path3ImageCarryQwc -= chunkQw;\n"
           "            if (m_gifArbiter)\n"
           "                m_gifArbiter->submit(pathId, packet.data(), static_cast<uint32_t>(packet.size()), false);\n"
           "            else if (m_gifPacketCallback)\n"
           "                m_gifPacketCallback(packet.data(), static_cast<uint32_t>(packet.size()));\n"
           "            data += static_cast<size_t>(chunkQw) * 16u;\n"
           "            sizeBytes -= chunkQw * 16u;\n"
           "            if (sizeBytes < 16u)\n"
           "            {\n"
           "                if (m_gifArbiter && drainImmediately)\n"
           "                    m_gifArbiter->drain();\n"
           "                return;\n"
           "            }\n"
           "        }\n"
           "        m_path3ImageCarryQwc = ps2xGifImageOwedQwc(data, sizeBytes);\n"
           "    }\n"
           "\n"
           "    if (m_gifArbiter)\n"
           "        m_gifArbiter->submit(pathId, data, sizeBytes, path2DirectHl);\n")
    s = s.replace(old, new, 1)
    mem.write_text(s)
    print("patched", mem)
