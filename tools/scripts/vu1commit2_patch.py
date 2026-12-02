#!/usr/bin/env python3
"""VU1 speed-up, part 4: one-pass pipeline commit.

After part 3 commitReadyPipelines() was still 18% of CPU: in 3D code some result
is due almost every cycle, and each commit scanned every pipeline array twice
(commit, then find the next due cycle) and zeroed whole entries. It now commits
and finds the next due cycle in a single pass and only clears the valid flag.
Run after vu1commit_patch.py.  Usage: vu1commit2_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

core = Path(sys.argv[1]) / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
c = core.read_text()
if "one-pass pipeline commit" in c:
    print("already patched", core)
    sys.exit(0)

head = "void VU1Interpreter::commitReadyPipelines()\n{\n"
start = c.index(head)
end = c.index("\nvoid VU1Interpreter::progressXgkick()", start)

new = r'''void VU1Interpreter::commitReadyPipelines()
{
    // one-pass pipeline commit: commit what is due and find the next due cycle together
    if (m_cycle < m_nextCommitCycle)
        return;
    const uint64_t now = m_cycle;
    uint64_t next = UINT64_MAX;

    for (FlagPipelineEntry &entry : m_flagPipeline)
    {
        if (!entry.valid)
            continue;
        if (entry.readyCycle > now)
        {
            if (entry.readyCycle < next)
                next = entry.readyCycle;
            continue;
        }
        if (entry.writesMac)
            m_state.mac = entry.mac;
        if (entry.writesStatus)
        {
            const uint32_t current = entry.status & 0xFu;
            m_state.status = (m_state.status & 0xFF0u) | current | ((current | entry.extraSticky) << 6);
        }
        if (entry.writesSticky)
        {
            m_state.status = (m_state.status & 0x03Fu) | (entry.status & 0xFC0u);
        }
        if (entry.writesClip)
            m_state.clip = entry.clip;
        entry = {};
    }

    if (m_fdiv.valid)
    {
        if (m_fdiv.readyCycle <= now)
        {
            m_state.q = m_fdiv.value;
            const uint32_t currentDi = m_fdiv.statusDi & 0x30u;
            m_state.status = (m_state.status & 0xFCFu) | currentDi | (currentDi << 6);
            m_fdiv = {};
        }
        else if (m_fdiv.readyCycle < next)
            next = m_fdiv.readyCycle;
    }

    for (ScalarPipelineEntry &entry : m_efu)
    {
        if (!entry.valid)
            continue;
        if (entry.readyCycle <= now)
        {
            m_state.p = entry.value;
            entry.valid = false;
        }
        else if (entry.readyCycle < next)
            next = entry.readyCycle;
    }

    for (PendingStore &store : m_storePipeline)
    {
        if (!store.valid)
            continue;
        if (store.readyCycle > now)
        {
            if (store.readyCycle < next)
                next = store.readyCycle;
            continue;
        }
        if (m_activeVuData && store.address + 16u <= m_activeVuDataSize)
        {
            uint32_t oldWords[4]{};
            std::memcpy(oldWords, m_activeVuData + store.address, sizeof(oldWords));
            for (uint32_t component = 0; component < 4u; ++component)
            {
                if ((store.laneMask & laneForComponent(component)) != 0u)
                    oldWords[component] = store.words[component];
            }
            std::memcpy(m_activeVuData + store.address, oldWords, sizeof(oldWords));
        }
        store.valid = false;
    }

    for (PendingVfWrite &write : m_vfWritePipeline)
    {
        if (!write.valid)
            continue;
        if (write.readyCycle > now)
        {
            if (write.readyCycle < next)
                next = write.readyCycle;
            continue;
        }
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_vfLatestWrite[write.reg][component] == write.sequence)
            {
                m_state.vf[write.reg][component] = write.value[component];
            }
        }
        write.valid = false;
    }

    for (PendingViWrite &write : m_viWritePipeline)
    {
        if (!write.valid)
            continue;
        if (write.readyCycle > now)
        {
            if (write.readyCycle < next)
                next = write.readyCycle;
            continue;
        }
        if (m_viLatestWrite[write.reg] == write.sequence)
            m_state.vi[write.reg] = static_cast<int16_t>(write.value);
        write.valid = false;
    }

    for (PendingAccWrite &write : m_accWritePipeline)
    {
        if (!write.valid)
            continue;
        if (write.readyCycle > now)
        {
            if (write.readyCycle < next)
                next = write.readyCycle;
            continue;
        }
        for (uint32_t component = 0; component < 4u; ++component)
        {
            if ((write.laneMask & laneForComponent(component)) != 0u &&
                m_accLatestWrite[component] == write.sequence)
            {
                m_state.acc[component] = write.value[component];
            }
        }
        write.valid = false;
    }

    m_nextCommitCycle = next;
}
'''
c = c[:start] + new + c[end:]
core.write_text(c)
print("patched", core)
