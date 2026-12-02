#!/usr/bin/env python3
"""PS2X_PROFILE=1: built-in sampling profiler (no perf needed).

SIGPROF fires every 0.5 ms of process CPU time; the handler records the
interrupted instruction address into a lock-free table. On exit the runtime
writes profile.txt: the executable's load base followed by "address count"
lines, resolved to function names offline with nm.
Usage: profiler_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "PS2X_PROFILE" in s:
    print("already patched", p)
    sys.exit(0)

helper = r'''
#if defined(__linux__)
#include <csignal>
#include <sys/time.h>
#include <ucontext.h>
#include <link.h>
namespace
{
    constexpr uint32_t kProfSlots = 1u << 16;
    std::atomic<uint64_t> g_profAddr[kProfSlots];
    std::atomic<uint32_t> g_profCount[kProfSlots];
    std::atomic<uint64_t> g_profTotal{0};

    void ps2xProfSignal(int, siginfo_t *, void *ucv)
    {
        auto *uc = static_cast<ucontext_t *>(ucv);
#if defined(__x86_64__)
        const uint64_t pc = static_cast<uint64_t>(uc->uc_mcontext.gregs[REG_RIP]);
#else
        const uint64_t pc = 0;
#endif
        g_profTotal.fetch_add(1, std::memory_order_relaxed);
        uint32_t h = static_cast<uint32_t>((pc >> 2) * 0x9E3779B1u) & (kProfSlots - 1u);
        for (uint32_t probe = 0; probe < 64u; ++probe, h = (h + 1u) & (kProfSlots - 1u))
        {
            uint64_t cur = g_profAddr[h].load(std::memory_order_relaxed);
            if (cur == pc || (cur == 0 && g_profAddr[h].compare_exchange_strong(cur, pc)) || cur == pc)
            {
                g_profCount[h].fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
    }

    void ps2xProfStart()
    {
        if (!std::getenv("PS2X_PROFILE"))
            return;
        struct sigaction sa{};
        sa.sa_sigaction = ps2xProfSignal;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&sa.sa_mask);
        sigaction(SIGPROF, &sa, nullptr);
        itimerval tv{};
        tv.it_interval.tv_usec = 500;
        tv.it_value.tv_usec = 500;
        setitimer(ITIMER_PROF, &tv, nullptr);
        std::fprintf(stderr, "[profile] sampling started\n");
    }

    int ps2xProfBaseCb(dl_phdr_info *info, size_t, void *data)
    {
        if (info->dlpi_name == nullptr || info->dlpi_name[0] == '\0')
        {
            *static_cast<uint64_t *>(data) = static_cast<uint64_t>(info->dlpi_addr);
            return 1;
        }
        return 0;
    }

    void ps2xProfWrite()
    {
        if (!std::getenv("PS2X_PROFILE"))
            return;
        itimerval off{};
        setitimer(ITIMER_PROF, &off, nullptr);
        uint64_t base = 0;
        dl_iterate_phdr(ps2xProfBaseCb, &base);
        FILE *f = std::fopen("profile.txt", "w");
        if (!f)
            return;
        std::fprintf(f, "base %llx total %llu\n", static_cast<unsigned long long>(base),
                     static_cast<unsigned long long>(g_profTotal.load()));
        for (uint32_t i = 0; i < kProfSlots; ++i)
        {
            const uint64_t a = g_profAddr[i].load();
            const uint32_t c = g_profCount[i].load();
            if (a && c)
                std::fprintf(f, "%llx %u\n", static_cast<unsigned long long>(a), c);
        }
        // shared objects too, for samples outside the executable
        std::ifstream maps("/proc/self/maps");
        std::string line;
        while (std::getline(maps, line))
            if (line.find(" r-xp ") != std::string::npos)
                std::fprintf(f, "map %s\n", line.c_str());
        std::fclose(f);
        std::fprintf(stderr, "[profile] wrote profile.txt (%llu samples)\n",
                     static_cast<unsigned long long>(g_profTotal.load()));
    }
}
#else
namespace { void ps2xProfStart() {} void ps2xProfWrite() {} }
#endif
'''
last_inc = s.rfind("\n#include")
eol = s.find("\n", last_inc + 1)
s = s[:eol + 1] + helper + s[eol + 1:]
if "#include <fstream>" not in s:
    s = "#include <fstream>\n" + s

old = "bool PS2Runtime::initialize(const char *title)\n{\n"
assert s.count(old) == 1
s = s.replace(old, old + "    ps2xProfStart();\n", 1)

old = "    UnloadTexture(frameTex);\n    CloseWindow();\n"
assert s.count(old) == 1
s = s.replace(old, "    ps2xProfWrite();\n" + old, 1)
p.write_text(s)
print("patched", p)
