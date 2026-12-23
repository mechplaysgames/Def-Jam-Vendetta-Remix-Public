// Says why when no window can be opened (used by the launcher and the game; rebuild_game.sh copies it into the runtime).
// raylib 5.5 only logs a failed window start and then crashes in its first OpenGL call, so its log is watched while
// InitWindow runs:
//     { ps2x_window::Check check; InitWindow(...); }
#pragma once
#include "raylib.h"
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#if defined(_WIN32) && !defined(_WINDOWS_) // windows.h and raylib.h use the same names
extern "C" __declspec(dllimport) int __stdcall MessageBoxA(void *, const char *, const char *, unsigned);
#endif

extern "C" void (*glfwSetJoystickCallback(void (*callback)(int, int)))(int, int); // GLFW, inside raylib

namespace ps2x_window
{
    inline char g_error[400] = ""; // GLFW's own words

    inline void fail(bool display)
    {
        std::string text = "Def Jam Vendetta could not open a window.\n\n";
#if defined(_WIN32)
        (void)display;
        text += "It needs a graphics card and driver with OpenGL 3.3. Install the newest driver from NVIDIA, AMD or Intel "
                "and try again.";
#else
        text += display ? "It needs a graphics driver with OpenGL 3.3. Update your system and its graphics driver, then try again."
                        : "No screen was found. Start it from your desktop, not from a text console or over SSH.";
#endif
        if (g_error[0])
            text += std::string("\n\nDetails: ") + g_error;
        std::fflush(stdout);
        std::fprintf(stderr, "\n%s\n", text.c_str());
        std::fflush(stderr);
#if defined(_WIN32)
        if (!std::getenv("PS2X_NO_ERROR_BOX"))
            MessageBoxA(nullptr, text.c_str(), "Def Jam Vendetta", 0x10u /* MB_ICONERROR */);
#else
        if (display && !std::getenv("PS2X_NO_ERROR_BOX"))
        {
            setenv("PS2X_ERROR_TEXT", text.c_str(), 1);
            if (std::system("if command -v kdialog >/dev/null 2>&1; then kdialog --title 'Def Jam Vendetta' --error \"$PS2X_ERROR_TEXT\"; "
                            "elif command -v zenity >/dev/null 2>&1; then zenity --error --title='Def Jam Vendetta' --no-markup "
                            "--text=\"$PS2X_ERROR_TEXT\"; fi >/dev/null 2>&1") != 0)
                std::fflush(stderr);
        }
#endif
        std::_Exit(1);
    }

    inline void onLog(int level, const char *format, va_list args)
    {
        char line[1024];
        std::vsnprintf(line, sizeof(line), format, args);
        std::printf("%s: %s\n", level >= LOG_ERROR ? "ERROR" : level == LOG_WARNING ? "WARNING" : "INFO", line);
        if (std::strncmp(line, "GLFW: Error:", 12) == 0)
        {
            std::snprintf(g_error, sizeof(g_error), "%.390s", line + 6);
            // OpenGL missing (65542), its version (65543) or format (65545): no window is coming, and raylib crashes
            // before it says so.
            const int code = std::atoi(line + 12);
            if (code == 65542 || code == 65543 || code == 65545 || (code == 65544 && std::strstr(line, "context")))
                fail(true);
        }
        else if (std::strcmp(line, "GLFW: Failed to initialize GLFW") == 0)
            fail(false);
        else if (std::strcmp(line, "GLFW: Failed to initialize Window") == 0 ||
                 std::strcmp(line, "GLFW: Failed to determine Monitor to center Window") == 0 ||
                 std::strncmp(line, "PLATFORM: Failed to initialize graphic", 38) == 0)
            fail(true);
    }

    struct Check
    {
        Check() { SetTraceLogCallback(onLog); }
        ~Check()
        {
            SetTraceLogCallback(nullptr);
            // raylib 5.5 copies the name of every controller that is switched on into room for 4, but GLFW counts to 16
            // (Steam's virtual controllers too), and it doesn't expect a missing name: both could crash the game. Only
            // GetGamepadName needs those names, so it is not told; glfwGetJoystickName has them.
            glfwSetJoystickCallback(nullptr);
        }
    };
}
