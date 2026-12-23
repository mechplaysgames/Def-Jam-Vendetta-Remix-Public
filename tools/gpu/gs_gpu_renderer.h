#pragma once

// OpenGL GS renderer (PS2X_RENDERER=gpu).
//
// By default the GPU draws alone: the CPU backend keeps handling transfers, CLUT loads and readbacks on
// local memory, and pages the GPU drew are written back to local memory only when something reads them.
// PS2X_GPU_SHADOW=1 ("shadow mode") keeps the CPU rasterizer running too, and F3 switches the shown
// picture between the CPU and the GPU result.
//
// Surfaces hold raw GS pixel words (r32ui images, scaled by PS2X_GPU_SCALE) and every fragment runs the
// GS pixel pipeline itself (alpha test, destination alpha test, depth test, blending, FBMSK, formats)
// inside a fragment shader interlock, so results are exact and in primitive order.

#include "runtime/gs/gs_cpu_backend.h"

#include <cstdint>

class GSGpuRendererImpl;

class GSGpuRenderer
{
public:
    // PS2X_RENDERER=gpu, and the main thread managed to create the shared GL context.
    static bool Enabled();
    // Called on the GS thread; returns nullptr when the GL context or shaders are unusable.
    static GSGpuRenderer *Create();
    ~GSGpuRenderer();

    // Called before the CPU backend executes a command: writes GPU-drawn pages it is about to read or
    // partly overwrite back to local memory.
    void BeforeCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command);
    // Mirrors one command the CPU backend has just executed on the GS thread.
    void OnCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command);
    // The GPU draws alone (default); the CPU backend skips rasterizing. PS2X_GPU_SHADOW=1 runs both.
    bool Authoritative() const;

private:
    GSGpuRenderer() = default;
    GSGpuRendererImpl *m_impl = nullptr;
};

// ---- main thread ------------------------------------------------------------------------------------

// First thing in main(), before any window. On Linux with an AMD card whose OpenGL driver has no fragment shader
// interlock (Mesa's radeonsi), makes Mesa use zink (OpenGL on the card's Vulkan driver, which has it) for this run,
// after a test in a separate process has shown that it draws correctly. PS2X_ZINK=0 turns this off, PS2X_ZINK=1 tries
// it on any card. Returns the exit code when this process is that test, otherwise -1.
int ps2xGpuPickDriver(int argc, char **argv);

// After InitWindow: creates the hidden GL 4.5 context the GS thread renders with (shares objects with the
// window's context). raylibWindow is raylib's GetWindowHandle().
void ps2xGpuInitMainThread(void *raylibWindow);

struct Ps2xGpuFrame
{
    unsigned int texture = 0;  // GL texture name, RGBA8, top row first
    int width = 0;             // texels (PS2 width * scale)
    int height = 0;
    int scale = 1;
    int psWidth = 0;           // displayed PS2 picture size
    int psHeight = 0;
    bool exact = false;        // the texture is already the size of the picture on screen: show it 1:1
};

// Latest frame the GPU renderer finished; waits (on the GPU) for its rendering. Valid until the next call.
bool ps2xGpuAcquireFrame(Ps2xGpuFrame &out);
// Whether the GPU picture should be shown (renderer running and not toggled off with F3).
bool ps2xGpuShowing();
void ps2xGpuToggleView();
