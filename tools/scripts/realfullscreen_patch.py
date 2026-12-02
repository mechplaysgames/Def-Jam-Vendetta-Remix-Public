#!/usr/bin/env python3
"""Fullscreen is the window manager's real fullscreen state, not a borderless window.

fullscreen_patch.py used raylib's borderless-windowed mode (an undecorated window the size of the monitor).
KDE's window manager keeps such a window inside the work area, so the panel / taskbar stayed visible below the
game. ps2xToggleFullscreen() resizes the window to the monitor's current mode and enters real fullscreen
(_NET_WM_STATE_FULLSCREEN through GLFW): no mode switch, covers panels, and Alt+Tab still works (raylib turns
GLFW's auto-iconify off). Used at startup (PS2X_FULLSCREEN=1), for F11, for a double click of the left mouse
button, and by the settings panel.
Usage: realfullscreen_patch.py <PS2Recomp root>   (idempotent; after ingamemenu_patch.py)
"""
import sys, re
from pathlib import Path
p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
DOUBLE_CLICK = '''        {
            // double click toggles fullscreen: two left clicks within 0.4 s, close together
            static double s_lastClick = -1.0;
            static Vector2 s_lastPos{};
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
            {
                const double now = GetTime();
                const Vector2 pos = GetMousePosition();
                const float dx = pos.x - s_lastPos.x, dy = pos.y - s_lastPos.y;
                if (s_lastClick >= 0.0 && now - s_lastClick <= 0.4 && dx * dx + dy * dy <= 24.0f * 24.0f)
                {
                    ps2xToggleFullscreen();
                    s_lastClick = -1.0;
                }
                else
                {
                    s_lastClick = now;
                    s_lastPos = pos;
                }
            }
        }
'''
F11 = "        if (IsKeyPressed(KEY_F11))\n        {\n            ps2xToggleFullscreen();\n        }\n"

def add_double_click(text):
    if "double click toggles fullscreen" in text:
        return text
    if text.count(F11) != 1:
        sys.exit("[realfullscreen] F11 block not found")
    return text.replace(F11, F11 + DOUBLE_CLICK)

if "// >>> real fullscreen" in s:
    t = add_double_click(s)
    if t != s:
        p.write_text(t); print("[realfullscreen] double click added")
    else:
        print("[realfullscreen] already patched")
    sys.exit(0)
def rep(text, old, new, what):
    if text.count(old) != 1:
        sys.exit(f"[realfullscreen] anchor not found/unique: {what}")
    return text.replace(old, new)
s = rep(s, "bool ps2xMenuQuitRequested();\n", "bool ps2xMenuQuitRequested();\nvoid ps2xToggleFullscreen();\n", "declarations")
# an earlier attempt kept the borderless window always-on-top while focused: remove it if present
s = re.sub(r"        \{\n            // fullscreen follows focus:.*?\n        \}\n", "", s, count=1, flags=re.S)
start = re.compile(r"            ToggleBorderlessWindowed\(\);\n            ClearWindowState\(FLAG_WINDOW_TOPMOST\);[^\n]*\n")
s, n = start.subn("            ps2xToggleFullscreen();\n", s)
if n != 2:
    sys.exit(f"[realfullscreen] expected the startup and F11 toggles, found {n}")
s = s.rstrip("\n") + '''

// >>> real fullscreen (realfullscreen_patch.py)
void ps2xToggleFullscreen()
{
    static int s_windowW = 0, s_windowH = 0;
    if (!IsWindowFullscreen())
    {
        const int monitor = GetCurrentMonitor();
        s_windowW = GetScreenWidth();
        s_windowH = GetScreenHeight();
        // the monitor's current mode, so entering fullscreen changes no display setting
        SetWindowSize(GetMonitorWidth(monitor), GetMonitorHeight(monitor));
        ToggleFullscreen();
    }
    else
    {
        ToggleFullscreen();
        if (s_windowW > 0 && s_windowH > 0)
            SetWindowSize(s_windowW, s_windowH);
    }
}
// <<< real fullscreen
'''
s = add_double_click(s)
p.write_text(s)
print("[realfullscreen] ps2_runtime.cpp patched")
