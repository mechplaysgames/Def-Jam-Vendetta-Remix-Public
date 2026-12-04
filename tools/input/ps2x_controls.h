// Button mapping shared by the launcher and the game (tools/input/ps2x_controls.h).
//
// Each PS2 button can be pressed by up to two keyboard keys and one controller button. The mapping is kept in
// controls.cfg in the game folder; a missing file or line means the default for that button. Key codes are
// raylib's KEY_* values (the same numbers as GLFW's). Controller buttons are named by their position on an
// Xbox-style pad, the way SDL / GLFW gamepad mappings name them, so the same file works for any controller.
//
// The game copies this file into the PS2Recomp tree (tools/scripts/controls_patch.py); run that again after
// editing it. Only standard C++ here: the launcher and the game include it next to raylib.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

namespace ps2x_controls
{
    enum Button { Up, Down, Left, Right, Cross, Circle, Square, Triangle, L1, R1, L2, R2, L3, R3, Start, Select, ButtonCount };

    inline const char *const kButtonId[ButtonCount] = {"up", "down", "left", "right", "cross", "circle", "square", "triangle",
                                                        "l1", "r1", "l2", "r2", "l3", "r3", "start", "select"};
    inline const char *const kButtonLabel[ButtonCount] = {"UP", "DOWN", "LEFT", "RIGHT", "CROSS", "CIRCLE", "SQUARE", "TRIANGLE",
                                                          "L1", "R1", "L2", "R2", "L3", "R3", "START", "SELECT"};
    // Bits of the PS2 pad's button word (the bit is cleared while the button is held).
    inline const uint16_t kButtonMask[ButtonCount] = {0x0010, 0x0040, 0x0080, 0x0020, 0x4000, 0x2000, 0x8000, 0x1000,
                                                      0x0400, 0x0800, 0x0100, 0x0200, 0x0002, 0x0004, 0x0008, 0x0001};

    // Controller inputs: GLFW gamepad buttons 0-14 in GLFW's order, then the two triggers.
    enum PadInput { PadA, PadB, PadX, PadY, PadLB, PadRB, PadBack, PadStart, PadGuide, PadLS, PadRS,
                    PadDUp, PadDRight, PadDDown, PadDLeft, PadLT, PadRT, PadInputCount, PadNone = -1 };
    inline const char *const kPadId[PadInputCount] = {"a", "b", "x", "y", "lb", "rb", "back", "start", "guide", "ls", "rs",
                                                      "dpup", "dpright", "dpdown", "dpleft", "lt", "rt"};
    inline const char *const kPadLabel[PadInputCount] = {"A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Guide", "L-stick click", "R-stick click",
                                                         "D-pad up", "D-pad right", "D-pad down", "D-pad left", "LT", "RT"};

    // Keys that already do something else and cannot be mapped: settings panel, GS capture, debug panel, fullscreen.
    inline bool keyReserved(int key) { return key == 290 || key == 291 || key == 292 || key == 300 || key == 301; } // F1 F2 F3 F11 F12

    struct Binding
    {
        int key[2] = {0, 0}; // 0: none
        int pad = PadNone;
    };

    struct Map
    {
        Binding b[ButtonCount];
        bool operator==(const Map &o) const
        {
            for (int i = 0; i < ButtonCount; ++i)
                if (b[i].key[0] != o.b[i].key[0] || b[i].key[1] != o.b[i].key[1] || b[i].pad != o.b[i].pad)
                    return false;
            return true;
        }
        bool operator!=(const Map &o) const { return !(*this == o); }
    };

    // The layout the game always had: arrows or WASD for the D-pad, X/Space, C/Esc, Z, V, Q, E, the Shift keys,
    // Enter and Tab; controller buttons by position (A = Cross, B = Circle, X = Square, Y = Triangle).
    inline Map defaults()
    {
        Map m;
        const int keys[ButtonCount][2] = {{265, 87}, {264, 83}, {263, 65}, {262, 68}, {88, 32}, {67, 256}, {90, 320}, {86, 321},
                                          {81, 0}, {69, 0}, {340, 0}, {344, 0}, {0, 0}, {0, 0}, {257, 0}, {258, 0}};
        const int pads[ButtonCount] = {PadDUp, PadDDown, PadDLeft, PadDRight, PadA, PadB, PadX, PadY,
                                       PadLB, PadRB, PadLT, PadRT, PadLS, PadRS, PadStart, PadBack};
        for (int i = 0; i < ButtonCount; ++i)
        {
            m.b[i].key[0] = keys[i][0];
            m.b[i].key[1] = keys[i][1];
            m.b[i].pad = pads[i];
        }
        return m;
    }

    inline std::string keyName(int key)
    {
        if (key >= 65 && key <= 90) return std::string(1, static_cast<char>(key));
        if (key >= 48 && key <= 57) return std::string(1, static_cast<char>(key));
        if (key >= 290 && key <= 301) return "F" + std::to_string(key - 289);
        if (key >= 320 && key <= 329) return "Num " + std::to_string(key - 320);
        switch (key)
        {
        case 0: return "-";
        case 32: return "Space";
        case 39: return "'";
        case 44: return ",";
        case 45: return "-";
        case 46: return ".";
        case 47: return "/";
        case 59: return ";";
        case 61: return "=";
        case 91: return "[";
        case 92: return "\\";
        case 93: return "]";
        case 96: return "`";
        case 256: return "Esc";
        case 257: return "Enter";
        case 258: return "Tab";
        case 259: return "Backspace";
        case 260: return "Insert";
        case 261: return "Delete";
        case 262: return "Right";
        case 263: return "Left";
        case 264: return "Down";
        case 265: return "Up";
        case 266: return "Page Up";
        case 267: return "Page Down";
        case 268: return "Home";
        case 269: return "End";
        case 280: return "Caps Lock";
        case 330: return "Num .";
        case 331: return "Num /";
        case 332: return "Num *";
        case 333: return "Num -";
        case 334: return "Num +";
        case 335: return "Num Enter";
        case 340: return "L-Shift";
        case 341: return "L-Ctrl";
        case 342: return "L-Alt";
        case 344: return "R-Shift";
        case 345: return "R-Ctrl";
        case 346: return "R-Alt";
        default: return "Key " + std::to_string(key);
        }
    }

    inline std::string keysText(const Binding &b)
    {
        if (b.key[0] == 0 && b.key[1] == 0) return "-";
        if (b.key[1] == 0) return keyName(b.key[0]);
        if (b.key[0] == 0) return keyName(b.key[1]);
        return keyName(b.key[0]) + ", " + keyName(b.key[1]);
    }

    inline const char *padText(const Binding &b) { return b.pad >= 0 && b.pad < PadInputCount ? kPadLabel[b.pad] : "-"; }

    // Give `button` the key `key` (replacing its keys) and take that key away from every other button.
    inline void bindKey(Map &m, int button, int key)
    {
        for (int i = 0; i < ButtonCount; ++i)
            for (int k = 0; k < 2; ++k)
                if (m.b[i].key[k] == key)
                    m.b[i].key[k] = 0;
        m.b[button].key[0] = key;
        m.b[button].key[1] = 0;
    }

    // Give `button` the controller input `pad` and take it away from every other button.
    inline void bindPad(Map &m, int button, int pad)
    {
        for (int i = 0; i < ButtonCount; ++i)
            if (m.b[i].pad == pad)
                m.b[i].pad = PadNone;
        m.b[button].pad = pad;
    }

    inline Map load(const char *path = "controls.cfg")
    {
        Map m = defaults();
        FILE *f = std::fopen(path, "r");
        if (!f)
            return m;
        char line[256];
        while (std::fgets(line, sizeof(line), f))
        {
            if (char *hash = std::strchr(line, '#'))
                *hash = 0;
            char name[32] = "";
            int used = 0;
            if (std::sscanf(line, " %31[a-z0-9] =%n", name, &used) < 1 || used == 0)
                continue;
            int button = -1;
            for (int i = 0; i < ButtonCount; ++i)
                if (std::strcmp(name, kButtonId[i]) == 0)
                    button = i;
            if (button < 0)
                continue;
            Binding b;
            int nkeys = 0;
            const char *p = line + used;
            char tok[32];
            int n = 0;
            while (std::sscanf(p, " %31s%n", tok, &n) == 1)
            {
                p += n;
                if (std::strncmp(tok, "key:", 4) == 0)
                {
                    const int key = std::atoi(tok + 4);
                    if (key > 0 && key < 512 && !keyReserved(key) && nkeys < 2)
                        b.key[nkeys++] = key;
                }
                else if (std::strncmp(tok, "pad:", 4) == 0)
                {
                    for (int i = 0; i < PadInputCount; ++i)
                        if (std::strcmp(tok + 4, kPadId[i]) == 0)
                            b.pad = i;
                }
            }
            m.b[button] = b;
        }
        std::fclose(f);
        return m;
    }

    inline bool save(const Map &m, const char *path = "controls.cfg")
    {
        FILE *f = std::fopen(path, "w");
        if (!f)
            return false;
        std::fprintf(f, "# Button mapping for Def Jam Vendetta, set in the launcher or the in-game settings panel (F1).\n");
        std::fprintf(f, "# <ps2 button> = key:<raylib key code> (up to two) pad:<controller button>. Delete this file for the defaults.\n");
        for (int i = 0; i < ButtonCount; ++i)
        {
            std::fprintf(f, "%s =", kButtonId[i]);
            for (int k = 0; k < 2; ++k)
                if (m.b[i].key[k] > 0)
                    std::fprintf(f, " key:%d", m.b[i].key[k]);
            if (m.b[i].pad >= 0 && m.b[i].pad < PadInputCount)
                std::fprintf(f, " pad:%s", kPadId[m.b[i].pad]);
            std::fprintf(f, "   # %s / %s\n", keysText(m.b[i]).c_str(), padText(m.b[i]));
        }
        std::fclose(f);
        return true;
    }

    // The mapping the game reads its input with. load() once, set() after the settings panel changes it.
    inline std::mutex &liveLock()
    {
        static std::mutex lock;
        return lock;
    }
    inline Map &liveMap()
    {
        static Map map = load();
        return map;
    }
    inline Map current()
    {
        std::lock_guard<std::mutex> g(liveLock());
        return liveMap();
    }
    inline void set(const Map &m)
    {
        std::lock_guard<std::mutex> g(liveLock());
        liveMap() = m;
    }

    // PS2 buttons held, as a mask of kButtonMask bits, from a key-state function and a controller state
    // (GLFW layout: 15 buttons, then the left and right trigger axes, -1 released .. 1 fully pressed).
    template <typename KeyDown>
    uint16_t pressed(const Map &m, KeyDown keyDown, const unsigned char *padButtons, float leftTrigger, float rightTrigger)
    {
        uint16_t mask = 0;
        for (int i = 0; i < ButtonCount; ++i)
        {
            const Binding &b = m.b[i];
            bool on = (b.key[0] > 0 && keyDown(b.key[0])) || (b.key[1] > 0 && keyDown(b.key[1]));
            if (!on && padButtons && b.pad >= 0)
            {
                if (b.pad < 15) on = padButtons[b.pad] != 0;
                else if (b.pad == PadLT) on = leftTrigger > 0.0f;
                else if (b.pad == PadRT) on = rightTrigger > 0.0f;
            }
            if (on)
                mask |= kButtonMask[i];
        }
        return mask;
    }
}
