#!/usr/bin/env python3
"""COP0 Count ticks at the EE clock, like hardware.

The recompiler turned MFC0 Count into a read of ctx->cop0_count, which only MTC0 Count ever changed,
so the guest saw a frozen cycle counter. Def Jam Vendetta's engine times frames with it (it calibrates
game time from Count deltas every ~1000 frames), so time-scaled animation (the fight crowd) ran wrong.
Now MFC0 Count returns the scheduler's EE cycle count (294.912 MHz) offset by the last MTC0 Count.
Needs the recompiler rebuilt and the game recompiled (rebuild_game.sh does both after this patch).
Usage: cop0count_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1])


def patch(path, marker, edits):
    s = path.read_text()
    if marker in s:
        print("already patched", path)
        return
    for old, new in edits:
        assert s.count(old) == 1, f"{path.name}: anchor {old[:60]!r}"
        s = s.replace(old, new, 1)
    path.write_text(s)
    print("patched", path)


patch(root / "ps2xRecomp/src/lib/cop0_translator.cpp", "readCop0Count", [
    ('return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)ctx->cop0_count);", rt);',
     'return fmt::format("SET_GPR_S32(ctx, {}, (int32_t)runtime->readCop0Count(ctx));", rt);'),
    ('return fmt::format("ctx->cop0_count = GPR_U32(ctx, {});", rt);',
     'return fmt::format("runtime->writeCop0Count(ctx, GPR_U32(ctx, {}));", rt);'),
])

patch(root / "ps2xRuntime/include/runtime/ee_scheduler.h", "eeCycleNow", [
    ("public:\n",
     "public:\n    uint64_t eeCycleNow() const noexcept { return m_eeCycle; }\n"),
])

patch(root / "ps2xRuntime/include/ps2_runtime.h", "readCop0Count", [
    ("    bool eeCheckpointDue(uint32_t cycles = 32u) noexcept;\n",
     "    bool eeCheckpointDue(uint32_t cycles = 32u) noexcept;\n"
     "    // COP0 Count: the EE cycle counter (294.912 MHz), offset by the last MTC0 Count.\n"
     "    uint32_t readCop0Count(R5900Context *ctx) noexcept;\n"
     "    void writeCop0Count(R5900Context *ctx, uint32_t value) noexcept;\n"
     "    uint64_t m_cop0CountBaseCycle = 0;\n"
     "    uint32_t m_cop0CountBaseValue = 0;\n"),
])

patch(root / "ps2xRuntime/src/lib/ps2_runtime.cpp", "PS2Runtime::readCop0Count", [
    ("bool PS2Runtime::eeCheckpointDue(uint32_t cycles) noexcept\n{",
     """uint32_t PS2Runtime::readCop0Count(R5900Context *ctx) noexcept
{
    const uint64_t now = m_eeScheduler ? m_eeScheduler->eeCycleNow() : 0u;
    const uint32_t count = m_cop0CountBaseValue + static_cast<uint32_t>(now - m_cop0CountBaseCycle);
    if (ctx)
        ctx->cop0_count = count;
    return count;
}

void PS2Runtime::writeCop0Count(R5900Context *ctx, uint32_t value) noexcept
{
    m_cop0CountBaseCycle = m_eeScheduler ? m_eeScheduler->eeCycleNow() : 0u;
    m_cop0CountBaseValue = value;
    if (ctx)
        ctx->cop0_count = value;
}

bool PS2Runtime::eeCheckpointDue(uint32_t cycles) noexcept
{"""),
])
