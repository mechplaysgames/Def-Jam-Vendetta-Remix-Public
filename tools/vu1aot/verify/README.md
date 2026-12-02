Offline checks for the VU1 AOT translation (run in the cloud/dev box, not part of the game build).

`compare_harness.cpp` replays every `vu1_dump/ctx_*.bin` snapshot (captured with `PS2X_VU1_DUMP=1`)
through the interpreter (fast mode) and through the translated code, and compares VF/VI/ACC/Q/CLIP,
the final PC, VU1 data memory and every GIF packet byte for byte. `bench.cpp` times both.

Build (paths: runtime include dir, the patched vu sources, the generated file):
    g++ -std=gnu++20 -O1 -Iinclude -Isrc/lib/vu harness.cpp ps2_vu1_core.cpp ps2_vu1_upper.cpp \
        ps2_vu1_lower.cpp vu1_aot_generated.cpp -o harness
(they define stub GS::processGIFPacket / PS2Memory::submitGifPacket to capture packets, and use
`#define private public` to load snapshots).
Result at the time of writing: 29/29 snapshots identical, ~14x faster than the interpreter.
