#!/usr/bin/env python3
"""VU1 speed-up, part 3: skip pipeline commits when nothing is due.

The profiler put 26% of all CPU time in VU1Interpreter::commitReadyPipelines():
it runs twice per VU cycle and scans ~60 pipeline slots each time, even when
none of them is ready. The interpreter now tracks the earliest readyCycle of any
queued entry and returns immediately before that cycle.
Usage: vu1commit_patch.py <PS2Recomp root>
"""
import re
import sys
from pathlib import Path

root = Path(sys.argv[1])
hdr = root / "ps2xRuntime/include/runtime/ps2_vu1.h"
core = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"

h = hdr.read_text()
if "m_nextCommitCycle" not in h:
    old = "    std::array<FlagPipelineEntry, kMaxFlagEntries> m_flagPipeline{};\n"
    assert h.count(old) == 1
    h = h.replace(old, "    uint64_t m_nextCommitCycle = 0; // earliest readyCycle of any queued pipeline entry\n" + old, 1)
    hdr.write_text(h)
    print("patched", hdr)

c = core.read_text()
if "m_nextCommitCycle" in c:
    print("already patched", core)
    sys.exit(0)

# every place that schedules an entry lowers the next commit cycle
count = 0
def add(m):
    global count
    count += 1
    indent, lhs = m.group(1), m.group(2)
    return m.group(0) + f"\n{indent}if ({lhs}readyCycle < m_nextCommitCycle) m_nextCommitCycle = {lhs}readyCycle;"
c = re.sub(r"^( +)((?:\w+(?:->|\.)))readyCycle = [^;\n]+;", add, c, flags=re.M)
assert count == 10, f"expected 10 readyCycle assignments, found {count}"

# resetting the scheduler forces a full scan
old = "    m_flagPipeline = {};\n"
assert c.count(old) == 1
c = c.replace(old, old + "    m_nextCommitCycle = 0;\n", 1)

head = "void VU1Interpreter::commitReadyPipelines()\n{\n"
assert c.count(head) == 1
c = c.replace(head, head + "    if (m_cycle < m_nextCommitCycle)\n        return;\n", 1)

# recompute the earliest pending cycle at the end of a scan
start = c.index(head)
end = c.index("\nvoid VU1Interpreter::progressXgkick()", start)
body = c[start:end]
closing = body.rstrip().rfind("}")
recompute = r'''
    uint64_t next = UINT64_MAX;
    for (const FlagPipelineEntry &entry : m_flagPipeline)
        if (entry.valid && entry.readyCycle < next)
            next = entry.readyCycle;
    if (m_fdiv.valid && m_fdiv.readyCycle < next)
        next = m_fdiv.readyCycle;
    for (const ScalarPipelineEntry &entry : m_efu)
        if (entry.valid && entry.readyCycle < next)
            next = entry.readyCycle;
    for (const PendingStore &store : m_storePipeline)
        if (store.valid && store.readyCycle < next)
            next = store.readyCycle;
    for (const PendingVfWrite &write : m_vfWritePipeline)
        if (write.valid && write.readyCycle < next)
            next = write.readyCycle;
    for (const PendingViWrite &write : m_viWritePipeline)
        if (write.valid && write.readyCycle < next)
            next = write.readyCycle;
    for (const PendingAccWrite &write : m_accWritePipeline)
        if (write.valid && write.readyCycle < next)
            next = write.readyCycle;
    m_nextCommitCycle = next;
'''
body = body[:closing] + recompute.lstrip("\n") + body[closing:]
c = c[:start] + body + c[end:]
core.write_text(c)
print("patched", core, f"({count} schedule points)")

