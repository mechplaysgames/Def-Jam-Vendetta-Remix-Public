#!/usr/bin/env python3
"""Windows port: small shims so the runtime compiles with MinGW-w64 (GCC for Windows).

- ps2_runtime.cpp: setenv / unsetenv / two-argument mkdir mapped to the Windows CRT, and rlgl.h included (on Linux it
  comes in with the crash-report block, which is Linux only).
- ps2_vu1_core.cpp: two-argument mkdir.
windows.h is deliberately not included: its names (CloseWindow, ShowCursor, Rectangle) collide with raylib's.
- main.cpp: without a console, the game writes its messages to run.log.
Nothing changes for the Linux build. Usage: win_patch.py <PS2Recomp root>   (any time after ingamemenu_patch.py)
"""
import sys
from pathlib import Path
root = Path(sys.argv[1])
def rep(text, old, new, what):
    if text.count(old) != 1:
        sys.exit(f"[win] anchor not found/unique: {what}")
    return text.replace(old, new)

p = root / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "windows port shims" not in s:
    a = '#include "runtime/gs/gs_gpu_renderer.h"\n'
    s = rep(s, a, a + """// >>> windows port shims (win_patch.py)
#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#include <stdlib.h>
#include "rlgl.h"
static inline int ps2xSetEnv(const char *name, const char *value, int) { return _putenv_s(name, value); }
static inline int ps2xUnsetEnv(const char *name) { return _putenv_s(name, ""); }
#define setenv ps2xSetEnv
#define unsetenv ps2xUnsetEnv
#define mkdir(path, mode) _mkdir(path)
#endif
// <<< windows port shims
""", "renderer include")
if "ps2xWinTimer" not in s:
    # Windows timers tick every 15.6 ms unless a program asks for 1 ms; the scheduler's short waits need the latter.
    a = "#define mkdir(path, mode) _mkdir(path)\n#endif\n// <<< windows port shims\n"
    s = rep(s, a, """#define mkdir(path, mode) _mkdir(path)
extern "C" __declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int);
namespace
{
    const unsigned int g_ps2xWinTimer = []() -> unsigned int
    {
        const char *v = std::getenv("PS2X_WIN_TIMER"); // PS2X_WIN_TIMER=0 leaves the system timer alone
        return (v && v[0] == '0') ? 0u : timeBeginPeriod(1u);
    }();
}
#endif
// <<< windows port shims
""", "shim end")
if "PS2X_DISPATCH_TLS" not in s:
    # MinGW GCC emulates thread_local with a function call per access. The dispatch history is written on every
    # guest dispatch and only one thread (the EE executor) dispatches, so on Windows it is a plain global.
    a = "    thread_local DispatchHistory g_dispatchHistory;\n"
    s = rep(s, a, "#if defined(_WIN32)\n#define PS2X_DISPATCH_TLS\n#else\n#define PS2X_DISPATCH_TLS thread_local\n#endif\n    PS2X_DISPATCH_TLS DispatchHistory g_dispatchHistory;\n", "dispatch history")
p.write_text(s)

m = root / "ps2xRuntime/src/main.cpp"
u = m.read_text()
if "windows port shims" not in u:
    # Built as a Windows program (no console window), the game has no output unless it was started with its
    # output redirected; then it writes run.log in the game folder itself, like the Linux launcher arranges.
    a = "int main(int argc, char *argv[])\n{\n"
    u = rep(u, a, """#if defined(_WIN32) // windows port shims (win_patch.py)
#include <io.h>
static void ps2xWinLogToFile()
{
    if (_get_osfhandle(1) != -1 && _get_osfhandle(1) != -2)
        return; // output already goes somewhere (a console or a redirected file)
    // Both streams append to one file, so neither overwrites the other's lines.
    if (FILE *f = std::fopen("run.log", "w"))
        std::fclose(f);
    if (std::freopen("run.log", "a", stdout))
        std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (std::freopen("run.log", "a", stderr))
        std::setvbuf(stderr, nullptr, _IONBF, 0);
}
#endif
""" + a + "#if defined(_WIN32)\n    ps2xWinLogToFile();\n#endif\n", "main")
    m.write_text(u)
OLD_LOG = """    if (std::freopen("run.log", "w", stdout))
    {
        _dup2(_fileno(stdout), 2);
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
}"""
if OLD_LOG in u:
    m.write_text(u.replace(OLD_LOG, """    // Both streams append to one file, so neither overwrites the other's lines.
    if (FILE *f = std::fopen("run.log", "w"))
        std::fclose(f);
    if (std::freopen("run.log", "a", stdout))
        std::setvbuf(stdout, nullptr, _IONBF, 0);
    if (std::freopen("run.log", "a", stderr))
        std::setvbuf(stderr, nullptr, _IONBF, 0);
}"""))

q = root / "ps2xRuntime/src/lib/vu/ps2_vu1_core.cpp"
t = q.read_text()
if "windows port shims" not in t:
    a = "#include <sys/stat.h>\n"
    t = rep(t, a, a + "#if defined(_WIN32) // windows port shims (win_patch.py)\n#include <direct.h>\n#define mkdir(path, mode) _mkdir(path)\n#endif\n", "vu1 sys/stat")
    q.write_text(t)
print("[win] ps2_runtime.cpp, ps2_vu1_core.cpp patched")
