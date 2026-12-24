Offline checks for the VU1 AOT translation (run in the cloud/dev box, not part of the game build).

`compare_harness.cpp` replays every `vu1_dump/ctx_*.bin` snapshot (captured with `PS2X_VU1_DUMP=1`)
through the interpreter (fast mode) and through the translated code, and compares VF/VI/ACC/Q/CLIP,
the final PC, VU1 data memory and every GIF packet byte for byte. `bench.cpp` times both.

Build (paths: runtime include dir, the patched vu sources, the generated file):
    g++ -std=gnu++20 -O1 -Iinclude -Isrc/lib/vu harness.cpp ps2_vu1_core.cpp ps2_vu1_upper.cpp \
        ps2_vu1_lower.cpp vu1_aot_generated.cpp -o harness
(they define stub GS::processGIFPacket / PS2Memory::submitGifPacket to capture packets, and use
`#define private public` to load snapshots).
`dump/` next to the program is the folder with the snapshots. A snapshot of the Da Bridge sky program (`ae063ec5122699e0`, entry
0x60) reports a mismatch by design: that one is left to the pipeline-accurate interpreter.

`fuzz.cpp` is for changes to the generator: it runs the snapshots with awkward numbers mixed in and prints a checksum per case.
Build it with the old and with the new generated file and compare the two outputs.

`../undump.py` gets the programs back out of a `vu1_aot_generated.cpp` when the `vu1_dump/` folder isn't at hand.

Results, 2026-12-23, after the generator went from one lane at a time to SSE (-O3, x86-64-v2, snapshots from the Junkyard, Da
Bridge and two other Story fights): 154 snapshots, all identical to the interpreter except the one above; about 235,000 fuzz cases
identical to the old generated code; 40x the interpreter's speed, against 13x before. In the game, the DMX fight at the
Junkyard: 0.92 ms of VU1 per picture instead of 3.62. The file compiles in 11 seconds instead of 4 minutes.
