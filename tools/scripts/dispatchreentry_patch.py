#!/usr/bin/env python3
"""Fix: a yield at a nested call to the same function was taken for the outer call returning.

PS2Runtime::dispatchGuestBranch calls the target and then, if ctx->pc still equals the target's entry address,
assumes the target was a stub that returned without setting pc, and continues at the fall-through address.

That guess is wrong when the target is re-entered further down the guest call chain and the EE yields at that
inner call: dispatchGuestBranch sets ctx->pc to the inner target, the checkpoint returns, every C++ frame unwinds,
and the outer dispatch of the same function sees ctx->pc == its own entry. It then resumes the caller at the
fall-through with the inner frame's stack pointer, loads a wrong return address and the thread runs to pc 0.
Seen in Def Jam Vendetta during fights (the sound/sequence thread at 0x1ceaf8 -> 0x1ceb18, which 0x1ce110 calls
again): "[EeScheduler] thread 3 reached pc=0 from branch_pc=0x1ceb0c ra=0x0".

A stub that returns without setting pc leaves the stack pointer alone, so the guess is now made only when $sp is
the same as at the call. Otherwise the yield is left to the scheduler, which resumes at ctx->pc as usual.
Usage: dispatchreentry_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "dispatch re-entry fix" in s:
    print("[dispatchreentry] already applied"); sys.exit(0)
def rep(old, new, what):
    global s
    if s.count(old) != 1:
        sys.exit(f"[dispatchreentry] anchor not found/unique: {what}")
    s = s.replace(old, new)
rep("""    RecompiledFunction targetFn = lookupFunction(targetPc);
    const uint32_t entryPc = ctx->pc;
    targetFn(rdram, ctx, this);
""", """    RecompiledFunction targetFn = lookupFunction(targetPc);
    const uint32_t entryPc = ctx->pc;
    const uint32_t entrySp = getRegU32(ctx, 29); // dispatch re-entry fix (dispatchreentry_patch.py)
    targetFn(rdram, ctx, this);
""", "entry pc")
rep("""    if (ctx->pc == entryPc)
    {
        ctx->pc = fallthroughPc;
    }

    return ctx->pc == fallthroughPc;
}""", """    if (ctx->pc == entryPc)
    {
        if (getRegU32(ctx, 29) == entrySp)
        {
            ctx->pc = fallthroughPc; // a stub returned without setting pc
        }
        else
        {
            // A nested call to this same function yielded: leave pc for the scheduler to resume.
            static std::atomic<unsigned> s_reentryYields{0};
            const unsigned n = s_reentryYields.fetch_add(1u, std::memory_order_relaxed);
            if (n < 20u || (n & (n - 1u)) == 0u)
                std::fprintf(stderr, "[dispatch] nested yield at %06x kept (sp %08x, outer call from %06x at sp %08x), #%u\\n",
                             entryPc, getRegU32(ctx, 29), sourcePc, entrySp, n + 1u);
            return false;
        }
    }

    return ctx->pc == fallthroughPc;
}""", "entry pc check")
p.write_text(s)
print("[dispatchreentry] ps2_runtime.cpp patched")
