#!/usr/bin/env python3
"""The in-game Cheats page's STORY SCENE SELECT: the game's hidden debug Story mode (The Cutting Room Floor:
code 0016FF84 00000001 for SLUS-20639).

sub_0016FF78 stores the Story mode type when Story starts: 0x16ff84 `addiu $s1, $zero, 2`, then `sw $s1, 0($s0)`.
The code changes the instruction's low byte, 2 -> 1, and type 1 is a debug Story mode with a screen to pick the
story scene, money and language. In the recompiled game that instruction is C++ in the generated code, so a
memory write cannot change it: this makes the constant 1 while the cheat is on (g_ps2xCheats bit 8, Pad.cpp,
cheats_patch.py) and 2 otherwise.
Run after the generated code has been copied into the runtime (rebuild_game.sh does this).
Usage: storyselect_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

f = Path(sys.argv[1]) / "ps2xRuntime/src/runner/sub_0016FF78_0x16ff78.cpp"
c = f.read_text()
if "g_ps2xCheats" in c:
    print("already patched", f)
    sys.exit(0)
line = "    ctx->pc = 0x16ff84u;\n    SET_GPR_S32(ctx, 17, (int32_t)ADD32(GPR_U32(ctx, 0), 2));\n"
assert c.count(line) == 1, "sub_0016FF78: the Story mode type instruction was not found"
c = c.replace(line, "    ctx->pc = 0x16ff84u;\n"
                    "    SET_GPR_S32(ctx, 17, (int32_t)ADD32(GPR_U32(ctx, 0), (g_ps2xCheats.load(std::memory_order_relaxed) & 8) ? 1 : 2)); // storyselect_patch.py\n", 1)
anchor = '#include "ps2_runtime.h"\n'
assert c.count(anchor) == 1
c = c.replace(anchor, anchor + "#include <atomic>\nextern std::atomic<int> g_ps2xCheats; // Pad.cpp (cheats_patch.py): bit 8 = story scene select\n", 1)
f.write_text(c)
print("patched", f)
