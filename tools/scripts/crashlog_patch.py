#!/usr/bin/env python3
"""Write a crash report when the game dies.

On SIGSEGV / SIGBUS / SIGFPE / SIGILL / SIGABRT the runtime appends to crash.log (next to run.log): the time,
the signal and faulting address, the name of the thread, the last guest function called and from where, a
native backtrace (raw addresses plus what the dynamic loader knows), and the executable's lines of
/proc/self/maps so the addresses can be resolved afterwards with addr2line against ps2EntryRunner. Then the
default action runs, so the exit code and any core dump are unchanged.
The runtime already names its threads (GameThread, GSThread), so the report says which one it was.
PS2X_CRASH_TEST=<seconds> raises a deliberate fault after that many seconds, to check the report.

usage: crashlog_patch.py <PS2Recomp root>   (idempotent; after peek_patch.py)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "ps2xCrashHandler" in s:
    print("[crashlog] already patched"); sys.exit(0)
anchor = "std::atomic<bool> g_ps2xCallProfOn{false};\n"
if s.count(anchor) != 1:
    sys.exit("[crashlog] anchor not found")
code = r'''
// ---- crash report (crash.log) ---------------------------------------------------------------------------
#if defined(__linux__)
#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>
extern uint32_t g_ps2xLastCallTarget, g_ps2xLastCallSource;
namespace
{
    void ps2xCrashPut(int fd, const char *text)
    {
        size_t n = 0;
        while (text[n])
            ++n;
        (void)!write(fd, text, n);
    }
    void ps2xCrashHex(int fd, unsigned long long v)
    {
        char buf[19] = "0x";
        for (int i = 0; i < 16; ++i)
            buf[2 + i] = "0123456789abcdef"[(v >> ((15 - i) * 4)) & 15u];
        buf[18] = 0;
        ps2xCrashPut(fd, buf);
    }
    void ps2xCrashHandler(int sig, siginfo_t *info, void *)
    {
        const int fd = open("crash.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0)
        {
            char name[32] = {};
            prctl(PR_GET_NAME, name, 0, 0, 0);
            ps2xCrashPut(fd, "\n==== crash: signal ");
            ps2xCrashHex(fd, static_cast<unsigned long long>(sig));
            ps2xCrashPut(fd, " (11 = bad memory access, 6 = abort, 8 = arithmetic, 4 = illegal instruction, 7 = bus) at address ");
            ps2xCrashHex(fd, reinterpret_cast<unsigned long long>(info ? info->si_addr : nullptr));
            ps2xCrashPut(fd, "\nunix time ");
            ps2xCrashHex(fd, static_cast<unsigned long long>(time(nullptr)));
            ps2xCrashPut(fd, "  thread \"");
            ps2xCrashPut(fd, name);
            ps2xCrashPut(fd, "\"\nlast guest call: target ");
            ps2xCrashHex(fd, g_ps2xLastCallTarget);
            ps2xCrashPut(fd, " from ");
            ps2xCrashHex(fd, g_ps2xLastCallSource);
            ps2xCrashPut(fd, "\nnative backtrace:\n");
            void *frames[64];
            const int count = backtrace(frames, 64);
            backtrace_symbols_fd(frames, count, fd);
            ps2xCrashPut(fd, "executable mappings (/proc/self/maps):\n");
            const int maps = open("/proc/self/maps", O_RDONLY);
            if (maps >= 0)
            {
                // the executable's own mappings come first; 2 KB covers them
                char buf[2048];
                const ssize_t got = read(maps, buf, sizeof(buf));
                if (got > 0)
                    (void)!write(fd, buf, static_cast<size_t>(got));
                close(maps);
            }
            ps2xCrashPut(fd, "\n==== end\n");
            close(fd);
        }
        signal(sig, SIG_DFL);
        raise(sig);
    }
    const bool s_ps2xCrashInit = []()
    {
        static char altStack[1 << 16];
        stack_t ss{};
        ss.ss_sp = altStack;
        ss.ss_size = sizeof(altStack);
        sigaltstack(&ss, nullptr); // (covers the thread that loads the program; others report on their own stack)
        struct sigaction sa{};
        sa.sa_sigaction = ps2xCrashHandler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        for (int sig : {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT})
            sigaction(sig, &sa, nullptr);
        void *warm[2];
        backtrace(warm, 2); // loads libgcc now, not inside the handler
        return true;
    }();
}
void ps2xCrashTestPoll(double now)
{
    static const double s_at = []() { const char *v = std::getenv("PS2X_CRASH_TEST"); return v ? std::atof(v) : 0.0; }();
    if (s_at > 0.0 && now >= s_at)
    {
        volatile int *bad = nullptr;
        *bad = 1;
    }
}
#else
void ps2xCrashTestPoll(double) {}
#endif
'''
s = s.replace(anchor, anchor + code, 1)
old = "        ps2xCallProfPoll();\n"
if s.count(old) != 1:
    sys.exit("[crashlog] poll anchor not found")
s = s.replace(old, old + "        ps2xCrashTestPoll(GetTime());\n", 1)
p.write_text(s)
print("[crashlog] ps2_runtime.cpp patched")
