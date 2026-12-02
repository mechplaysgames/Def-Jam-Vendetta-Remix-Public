#!/usr/bin/env python3
"""Find out which thread limits the frame rate.

* PS2X_PROFILE=1 samples are tagged with the thread they hit (bits 52+ of the
  address), and profile.txt gains "thread <idx> <name>" lines plus each
  thread's CPU seconds from /proc/self/task at exit.
* The perf line gains "ee waits on gs=%": wall time producer threads spend
  blocked on a full GS command queue or waiting for the GS thread to drain.
* spanMask/markPages/anyPage work on 64-bit words instead of shifting a
  std::bitset<512> (7% of all samples in fights).
Usage: gsprof_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

root = Path(sys.argv[1]) / "ps2xRuntime"
rt = root / "src/lib/ps2_runtime.cpp"
gs = root / "src/lib/gs/gs_cpu_backend.cpp"

s = rt.read_text()
if "ps2xProfThreadIndex" not in s:
    old = "    void ps2xProfSignal(int, siginfo_t *, void *ucv)\n    {\n        auto *uc = static_cast<ucontext_t *>(ucv);\n"
    assert s.count(old) == 1, "prof signal"
    s = s.replace(old, r'''    constexpr uint32_t kProfThreads = 64u;
    char g_profThreadNames[kProfThreads][16];
    std::atomic<uint32_t> g_profThreadCount{0};
    thread_local int t_profThread = -1;

    int ps2xProfThreadIndex()
    {
        if (t_profThread < 0)
        {
            const uint32_t idx = g_profThreadCount.fetch_add(1u, std::memory_order_relaxed);
            if (idx >= kProfThreads)
            {
                t_profThread = kProfThreads - 1;
            }
            else
            {
                prctl(PR_GET_NAME, g_profThreadNames[idx], 0, 0, 0);
                t_profThread = static_cast<int>(idx);
            }
        }
        return t_profThread;
    }

''' + old, 1)
    old = "        g_profTotal.fetch_add(1, std::memory_order_relaxed);\n        uint32_t h = static_cast<uint32_t>((pc >> 2) * 0x9E3779B1u) & (kProfSlots - 1u);"
    assert s.count(old) == 1, "prof key"
    s = s.replace(old, '''        g_profTotal.fetch_add(1, std::memory_order_relaxed);
        const uint64_t pc = rawPc | (static_cast<uint64_t>(ps2xProfThreadIndex()) << 52);
        uint32_t h = static_cast<uint32_t>(((pc >> 2) ^ (pc >> 52) * 0x85EBCA77u) * 0x9E3779B1u) & (kProfSlots - 1u);''', 1)
    old = "        const uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_RIP]);\n#else\n        const uint64_t pc = 0;\n#endif"
    assert s.count(old) == 1, "prof pc"
    s = s.replace(old, "        const uint64_t rawPc = static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_RIP]);\n#else\n        const uint64_t rawPc = 0;\n#endif", 1)
    old = "        // shared objects too, for samples outside the executable\n"
    assert s.count(old) == 1, "prof write"
    s = s.replace(old, r'''        for (uint32_t i = 0; i < std::min<uint32_t>(g_profThreadCount.load(), kProfThreads); ++i)
            std::fprintf(f, "thread %u %s\n", i, g_profThreadNames[i]);
        // CPU seconds per thread over the whole run
        if (DIR *dir = opendir("/proc/self/task"))
        {
            const double tick = static_cast<double>(sysconf(_SC_CLK_TCK));
            while (dirent *e = readdir(dir))
            {
                if (e->d_name[0] == '.')
                    continue;
                std::ifstream st(std::string("/proc/self/task/") + e->d_name + "/stat");
                std::string text((std::istreambuf_iterator<char>(st)), std::istreambuf_iterator<char>());
                const size_t open = text.find('('), close = text.rfind(')');
                if (open == std::string::npos || close == std::string::npos)
                    continue;
                std::istringstream rest(text.substr(close + 2));
                std::string field;
                unsigned long long utime = 0, stime = 0;
                for (int i = 3; i <= 15 && rest >> field; ++i)
                {
                    if (i == 14) utime = std::strtoull(field.c_str(), nullptr, 10);
                    if (i == 15) stime = std::strtoull(field.c_str(), nullptr, 10);
                }
                std::fprintf(f, "cpu %s %.2f %s\n", e->d_name, (utime + stime) / tick,
                             text.substr(open + 1, close - open - 1).c_str());
            }
            closedir(dir);
        }
        std::fprintf(f, "wall %.2f\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - g_profStartTime).count());
        // shared objects too, for samples outside the executable
''', 1)
    old = "        setitimer(ITIMER_PROF, &tv, nullptr);\n"
    assert s.count(old) == 1, "prof start"
    s = s.replace(old, old + "        g_profStartTime = std::chrono::steady_clock::now();\n", 1)
    old = "    std::atomic<uint64_t> g_profTotal{0};\n"
    assert s.count(old) == 1
    s = s.replace(old, old + "    std::chrono::steady_clock::time_point g_profStartTime = std::chrono::steady_clock::now();\n", 1)
    old = "#include <link.h>\n"
    assert s.count(old) == 1
    s = s.replace(old, old + "#include <sys/prctl.h>\n#include <dirent.h>\n#include <unistd.h>\n#include <chrono>\n#include <fstream>\n#include <iterator>\n#include <algorithm>\n", 1)

    # perf line: EE blocked on GS
    old = '''                    std::fprintf(stderr, "[perf] vu1 native programs/s=%.0f\\n", static_cast<double>(aot - s_lastAot) / elapsed);'''
    assert s.count(old) == 1, "perf line"
    s = s.replace(old, old + '''
                    extern std::atomic<uint64_t> g_ps2xGsWaitNanos;
                    static uint64_t s_lastGsWait = 0u;
                    const uint64_t gsWait = g_ps2xGsWaitNanos.load();
                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n", 100.0 * static_cast<double>(gsWait - s_lastGsWait) / (elapsed * 1e9));
                    s_lastGsWait = gsWait;''', 1)
    rt.write_text(s)
    print("patched", rt)
else:
    print("already patched", rt)

g = gs.read_text()
if "g_ps2xGsWaitNanos" not in g:
    old = '#include "runtime/gs/gs_cpu_backend.h"\n'
    assert g.count(old) == 1
    g = g.replace(old, old + "#include <atomic>\n#include <chrono>\nstd::atomic<uint64_t> g_ps2xGsWaitNanos{0};\n", 1)

    old = "        m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });\n"
    assert g.count(old) == 1, "enqueue wait"
    g = g.replace(old, '''        if (m_queue.size() >= kMaxQueuedCommands)
        {
            const auto waitStart = std::chrono::steady_clock::now();
            m_queueProgress.wait(lock, [this]() { return m_queue.size() < kMaxQueuedCommands; });
            g_ps2xGsWaitNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now() - waitStart).count()), std::memory_order_relaxed);
        }
''', 1)
    old = "    const uint64_t target = m_queueSubmitted;\n    m_queueProgress.wait(lock, [this, target]() { return m_queueCompleted >= target; });\n"
    assert g.count(old) == 1, "drain wait"
    g = g.replace(old, '''    const uint64_t target = m_queueSubmitted;
    if (m_queueCompleted >= target)
        return;
    const auto waitStart = std::chrono::steady_clock::now();
    m_queueProgress.wait(lock, [this, target]() { return m_queueCompleted >= target; });
    g_ps2xGsWaitNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - waitStart).count()), std::memory_order_relaxed);
''', 1)

    old_start = "    std::bitset<512> spanMask(const PageSpan &span)\n"
    old_end = "    bool anyPage(const std::bitset<512> &pages, const PageSpan &span)\n    {\n        return (pages & spanMask(span)).any();\n    }\n"
    a = g.index(old_start)
    b = g.index(old_end) + len(old_end)
    g = g[:a] + r'''    // std::bitset<512> is eight 64-bit words in libstdc++ (bit i in word i/64), so spans are built and
    // tested a word at a time instead of with whole-bitset shifts.
    static_assert(sizeof(std::bitset<512>) == 64, "bitset<512> layout");

    inline void spanWords(const PageSpan &span, uint64_t w[8])
    {
        for (int i = 0; i < 8; ++i)
            w[i] = 0u;
        if (span.count == 0u)
            return;
        if (span.count >= 512u)
        {
            for (int i = 0; i < 8; ++i)
                w[i] = ~0ull;
            return;
        }
        auto fill = [w](uint32_t lo, uint32_t hi) // [lo, hi)
        {
            while (lo < hi)
            {
                const uint32_t word = lo >> 6u, bit = lo & 63u;
                const uint32_t n = std::min<uint32_t>(64u - bit, hi - lo);
                w[word] |= (n == 64u ? ~0ull : ((1ull << n) - 1ull)) << bit;
                lo += n;
            }
        };
        const uint32_t first = span.first & 511u;
        const uint32_t end = first + span.count;
        if (end <= 512u)
        {
            fill(first, end);
        }
        else
        {
            fill(first, 512u);
            fill(0u, end - 512u);
        }
    }

    std::bitset<512> spanMask(const PageSpan &span)
    {
        uint64_t w[8];
        spanWords(span, w);
        std::bitset<512> mask;
        std::memcpy(static_cast<void *>(&mask), w, sizeof(w));
        return mask;
    }

    void markPages(std::bitset<512> &pages, const PageSpan &span)
    {
        uint64_t w[8], p[8];
        spanWords(span, w);
        std::memcpy(p, static_cast<const void *>(&pages), sizeof(p));
        for (int i = 0; i < 8; ++i)
            p[i] |= w[i];
        std::memcpy(static_cast<void *>(&pages), p, sizeof(p));
    }

    bool anyPage(const std::bitset<512> &pages, const PageSpan &span)
    {
        uint64_t w[8], p[8];
        spanWords(span, w);
        std::memcpy(p, static_cast<const void *>(&pages), sizeof(p));
        uint64_t hit = 0u;
        for (int i = 0; i < 8; ++i)
            hit |= p[i] & w[i];
        return hit != 0u;
    }
''' + g[b:]
    gs.write_text(g)
    print("patched", gs)
else:
    print("already patched", gs)
