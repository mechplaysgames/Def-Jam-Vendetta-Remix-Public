#!/usr/bin/env python3
"""Controller rumble: the game's DualShock 2 motor commands reach the first controller.

* Copies tools/input/ps2x_rumble.cpp into ps2xRuntime/src/lib/ and adds it to the build.
* Pad.cpp: scePadSetActAlign remembers which data byte drives which motor (per port); scePadSetActDirect
  passes port 0's small (on/off) and large (0-255) motor values to ps2xRumbleSet with the controller's name.
Run again after editing ps2x_rumble.cpp.  Usage: rumble_patch.py <PS2Recomp root>
"""
import shutil
import sys
from pathlib import Path

root = Path(sys.argv[1])
repo = Path(__file__).resolve().parents[2]
rt = root / "ps2xRuntime"
shutil.copyfile(repo / "tools/input/ps2x_rumble.cpp", rt / "src/lib/ps2_rumble.cpp")

cm = rt / "CMakeLists.txt"
c = cm.read_text()
if "src/lib/ps2_rumble.cpp" not in c:
    anchor = "    src/lib/ps2_audio.cpp\n"
    assert c.count(anchor) == 1
    c = c.replace(anchor, anchor + "    src/lib/ps2_rumble.cpp\n", 1)
    cm.write_text(c)

pad = rt / "src/lib/Kernel/Stubs/Pad.cpp"
s = pad.read_text()
if "ps2xRumbleSet" not in s:
    old_align = '''    void scePadSetActAlign(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2xPadTraceCall("scePadSetActAlign", ctx);
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 1);
    }

    void scePadSetActDirect(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2xPadTraceCall("scePadSetActDirect", ctx);
        (void)rdram;
        (void)runtime;
        setReturnS32(ctx, 1);
    }
'''
    new_align = '''    // Rumble (rumble_patch.py): which data byte of scePadSetActDirect drives which motor, per port
    // (0 = small on/off motor, 1 = large motor, 0xff = none). Until a game sets it: byte 0 small, byte 1 large.
    uint8_t g_ps2xActAlign[2][6] = {{0, 1, 0xff, 0xff, 0xff, 0xff}, {0, 1, 0xff, 0xff, 0xff, 0xff}};

    void scePadSetActAlign(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2xPadTraceCall("scePadSetActAlign", ctx);
        (void)runtime;
        const uint32_t port = getRegU32(ctx, 4);
        if (const uint8_t *align = getMemPtr(rdram, getRegU32(ctx, 6)); align && port < 2u)
            std::memcpy(g_ps2xActAlign[port], align, 6);
        setReturnS32(ctx, 1);
    }

    void scePadSetActDirect(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        ps2xPadTraceCall("scePadSetActDirect", ctx);
        (void)runtime;
        const uint32_t port = getRegU32(ctx, 4);
        const uint8_t *data = getMemPtr(rdram, getRegU32(ctx, 6));
        if (port == 0u && data)
        {
            uint8_t small = 0, large = 0;
            for (int i = 0; i < 6; ++i)
            {
                if (g_ps2xActAlign[0][i] == 0u)
                    small = data[i] != 0u ? 1u : 0u;
                else if (g_ps2xActAlign[0][i] == 1u)
                    large = data[i];
            }
            const char *name = nullptr;
            if (IsWindowReady())
                for (int j = GLFW_JOYSTICK_1; j <= GLFW_JOYSTICK_LAST && !name; ++j)
                    if (glfwJoystickIsGamepad(j))
                        name = glfwGetGamepadName(j);
            ps2xRumbleSet(small, large, name, GetTime());
        }
        setReturnS32(ctx, 1);
    }
'''
    assert s.count(old_align) == 1
    s = s.replace(old_align, new_align, 1)
    decl = ("void ps2xRumbleSet(uint8_t small, uint8_t large, const char *controllerName, double now); // ps2_rumble.cpp\n")
    anchor = "namespace ps2_stubs\n{"
    assert s.count(anchor) == 1
    s = s.replace(anchor, decl + anchor, 1)
    pad.write_text(s)
s = pad.read_text()
if "ps2xRumbleTick" not in s:
    # scePadRead runs every frame while the game is alive. It renews a running motor command (each one lasts only
    # a moment on Linux), so the motors stop by themselves when the game stops reading the pad or closes.
    old_read = """    void scePadRead(uint8_t *rdram, R5900Context *ctx, PS2Runtime *runtime)
    {
        const int port = static_cast<int>(getRegU32(ctx, 4));
"""
    new_read = old_read + """        if (port == 0)
            ps2xRumbleTick(GetTime());
"""
    assert s.count(old_read) == 1
    s = s.replace(old_read, new_read, 1)
    decl = "void ps2xRumbleTick(double now); // ps2_rumble.cpp\n"
    anchor = "namespace ps2_stubs\n{"
    assert s.count(anchor) == 1
    s = s.replace(anchor, decl + anchor, 1)
    pad.write_text(s)
print("rumble_patch: ok")
