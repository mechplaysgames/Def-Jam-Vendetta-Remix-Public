// Crash report for the Windows build (tools/windows/ps2x_wincrash.cpp, added by tools/scripts/wincrash_patch.py).
//
// The Linux build writes crash.log from a signal handler (crashlog_patch.py). Here an unhandled-exception
// filter does the same: it appends to crash.log the time, the exception and its address, the thread's name,
// the last guest function called and from where, and the native call stack as offsets into the module each
// frame is in (resolve them with addr2line -e ps2EntryRunner.exe against the image base it prints). It also
// writes crash.dmp, a small minidump, when dbghelp.dll is there (it is part of Windows). Then Windows' own
// handling runs, so the exit code is unchanged.
// PS2X_CRASH_TEST=<seconds> raises a deliberate fault after that many seconds, to check the report.
#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

extern uint32_t g_ps2xLastCallTarget, g_ps2xLastCallSource; // ps2_runtime.cpp (crashlog_patch.py)

namespace
{
    const char *exceptionName(DWORD code)
    {
        switch (code)
        {
        case EXCEPTION_ACCESS_VIOLATION: return "bad memory access";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
        case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds";
        case EXCEPTION_IN_PAGE_ERROR: return "page error";
        case 0xC0000409u: return "stack buffer overrun / fail-fast (abort)";
        default: return "other";
        }
    }

    void moduleOf(DWORD64 addr, char *name, size_t size, DWORD64 &base)
    {
        HMODULE mod = nullptr;
        base = 0;
        name[0] = 0;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(addr), &mod) && mod)
        {
            base = reinterpret_cast<DWORD64>(mod);
            char path[MAX_PATH] = "";
            GetModuleFileNameA(mod, path, MAX_PATH);
            const char *slash = path;
            for (const char *p = path; *p; ++p)
                if (*p == '\\' || *p == '/')
                    slash = p + 1;
            std::snprintf(name, size, "%s", slash);
        }
        else
            std::snprintf(name, size, "?");
    }

    void writeMinidump(EXCEPTION_POINTERS *info)
    {
        HMODULE dbghelp = LoadLibraryA("dbghelp.dll");
        if (!dbghelp)
            return;
        using WriteFn = BOOL(WINAPI *)(HANDLE, DWORD, HANDLE, int, void *, void *, void *);
        auto write = reinterpret_cast<WriteFn>(GetProcAddress(dbghelp, "MiniDumpWriteDump"));
        if (!write)
            return;
        HANDLE file = CreateFileA("crash.dmp", GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE)
            return;
        struct
        {
            DWORD threadId;
            EXCEPTION_POINTERS *exception;
            BOOL clientPointers;
        } exInfo{GetCurrentThreadId(), info, FALSE};
        write(GetCurrentProcess(), GetCurrentProcessId(), file, 0 /* MiniDumpNormal */, &exInfo, nullptr, nullptr);
        CloseHandle(file);
    }

    LONG WINAPI crashFilter(EXCEPTION_POINTERS *info)
    {
        static volatile LONG s_inside = 0;
        if (InterlockedExchange(&s_inside, 1) != 0)
            return EXCEPTION_CONTINUE_SEARCH; // a second fault while reporting the first
        FILE *f = std::fopen("crash.log", "a");
        if (f)
        {
            const DWORD code = info->ExceptionRecord->ExceptionCode;
            const DWORD64 addr = reinterpret_cast<DWORD64>(info->ExceptionRecord->ExceptionAddress);
            std::fprintf(f, "\n==== crash: exception 0x%08lx (%s) at 0x%016llx", static_cast<unsigned long>(code),
                         exceptionName(code), static_cast<unsigned long long>(addr));
            if (code == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2)
                std::fprintf(f, ", %s address 0x%016llx", info->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
                             static_cast<unsigned long long>(info->ExceptionRecord->ExceptionInformation[1]));
            char threadName[128] = "?";
            using GetDescFn = HRESULT(WINAPI *)(HANDLE, PWSTR *);
            if (auto getDesc = reinterpret_cast<GetDescFn>(GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription")))
            {
                PWSTR wide = nullptr;
                if (SUCCEEDED(getDesc(GetCurrentThread(), &wide)) && wide)
                {
                    WideCharToMultiByte(CP_UTF8, 0, wide, -1, threadName, sizeof(threadName), nullptr, nullptr);
                    LocalFree(wide);
                }
            }
            std::fprintf(f, "\nunix time %lld  thread \"%s\"\nlast guest call: target 0x%x from 0x%x\n",
                         static_cast<long long>(std::time(nullptr)), threadName, g_ps2xLastCallTarget, g_ps2xLastCallSource);
#if defined(_M_X64) || defined(__x86_64__)
            std::fprintf(f, "native call stack (module + offset; image base of each module in brackets):\n");
            CONTEXT ctx = *info->ContextRecord;
            for (int frame = 0; frame < 48 && ctx.Rip; ++frame)
            {
                char mod[96];
                DWORD64 base = 0;
                moduleOf(ctx.Rip, mod, sizeof(mod), base);
                std::fprintf(f, "  #%02d %s+0x%llx [0x%llx]\n", frame, mod, static_cast<unsigned long long>(ctx.Rip - base),
                             static_cast<unsigned long long>(base));
                DWORD64 imageBase = 0;
                PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &imageBase, nullptr);
                if (!fn)
                {
                    // a leaf function: the return address is on top of the stack
                    ctx.Rip = *reinterpret_cast<DWORD64 *>(ctx.Rsp);
                    ctx.Rsp += 8;
                    continue;
                }
                void *handlerData = nullptr;
                DWORD64 establisher = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, ctx.Rip, fn, &ctx, &handlerData, &establisher, nullptr);
            }
#endif
            writeMinidump(info);
            std::fprintf(f, "%s==== end\n", GetFileAttributesA("crash.dmp") != INVALID_FILE_ATTRIBUTES ? "minidump: crash.dmp\n" : "");
            std::fclose(f);
        }
        return EXCEPTION_CONTINUE_SEARCH;
    }

    // abort() (a failed assertion, std::terminate) is not an exception: report it from the signal.
    void abortHandler(int)
    {
        if (FILE *f = std::fopen("crash.log", "a"))
        {
            std::fprintf(f, "\n==== crash: abort\nunix time %lld\nlast guest call: target 0x%x from 0x%x\n==== end\n",
                         static_cast<long long>(std::time(nullptr)), g_ps2xLastCallTarget, g_ps2xLastCallSource);
            std::fclose(f);
        }
        std::signal(SIGABRT, SIG_DFL);
        std::raise(SIGABRT);
    }

    const bool s_installed = []()
    {
        SetUnhandledExceptionFilter(crashFilter);
        std::signal(SIGABRT, abortHandler);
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
#endif
