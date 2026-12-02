#!/usr/bin/env python3
"""PS2X_UNLOCK_ALL=1: every fighter, stage and gallery picture is unlocked (launcher: Extras, "Unlock all").

The game keeps the profile in use at 0x243100: one byte per fighter / costume from +0xFC and one per stage
from +0x138 (non-zero = unlocked). sub_00157038 walks them through three index tables in the game's data:
0x27D610 (63 rows of up to three fighter indices, -1 ends a row), 0x27D968 / 0x27DA08 (39 and 5 more fighter
indices) and 0x27D908 / 0x27D938 (12 stage indices each). The gallery is 5 sets of 24 bytes from +0x144. Four times a second the runtime sets the bytes those tables point at, so only real entries are touched
and a profile loaded later is covered too. The memory card is not written by this; but a user record saved
while it is on keeps the unlocks.
Usage: unlockall_patch.py <PS2Recomp root>   (idempotent; after callprof_patch.py)
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "PS2X_UNLOCK_ALL" in s:
    print("[unlockall] already patched"); sys.exit(0)
a = "        ps2xCallProfPoll();\n"
if s.count(a) != 1:
    sys.exit("[unlockall] anchor not found/unique")
s = s.replace(a, a + r'''        {
            static const bool s_unlockAll = []
            {
                const char *v = std::getenv("PS2X_UNLOCK_ALL");
                return v != nullptr && v[0] != '\0' && v[0] != '0';
            }();
            static double s_unlockNext = 0.0;
            if (s_unlockAll && GetTime() >= s_unlockNext)
            {
                s_unlockNext = GetTime() + 0.25;
                uint8_t *ram = const_cast<uint8_t *>(m_memory.getRDRAM());
                const uint32_t kProfile = 0x243100u;
                const auto word = [ram](uint32_t addr)
                {
                    int32_t v = 0;
                    std::memcpy(&v, ram + addr, 4);
                    return v;
                };
                // the tables are part of the game's data: skip until the program is loaded
                const int32_t first = word(0x27D610u);
                if (ram != nullptr && first >= 0 && first < 60)
                {
                    static bool s_said = false;
                    if (!s_said)
                    {
                        s_said = true;
                        std::fprintf(stderr, "[unlock] all fighters, stages and gallery pictures unlocked for this run\n");
                    }
                    for (uint32_t i = 0; i < 63u * 3u; ++i)
                    {
                        const int32_t v = word(0x27D610u + i * 4u);
                        if (v >= 0 && v < 60)
                            ram[kProfile + 0xFCu + static_cast<uint32_t>(v)] = 1;
                    }
                    for (uint32_t i = 0; i < 24u; ++i)
                    {
                        const int32_t v = word(0x27D908u + i * 4u);
                        if (v >= 0 && v < 12)
                            ram[kProfile + 0x138u + static_cast<uint32_t>(v)] = 1;
                    }
                    for (uint32_t i = 0; i < 39u + 5u; ++i) // two more fighter lists (39 entries at 0x27D968, 5 at 0x27DA08)
                    {
                        const int32_t v = word((i < 39u ? 0x27D968u : 0x27DA08u - 39u * 4u) + i * 4u);
                        if (v >= 0 && v < 60)
                            ram[kProfile + 0xFCu + static_cast<uint32_t>(v)] = 1;
                    }
                    std::memset(ram + kProfile + 0x144u, 1, 5u * 24u); // gallery: 5 sets of 24 pictures
                }
            }
        }
''')
p.write_text(s)
print("[unlockall] ps2_runtime.cpp patched")
