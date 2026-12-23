// OpenGL GS renderer, phase 1 (shadow mode). See gs_gpu_renderer.h.

#include "glad.h" // raylib's src/external/glad.h (header only; raylib defines the loader)
#define GLFW_INCLUDE_NONE
#include "GLFW/glfw3.h"

#include "runtime/gs/gs_gpu_renderer.h"
#include "ps2x_aspect.h"
#include "raylib.h" // LoadImage / ExportImage for texture dumps and replacements (no GL use from here)
#include <filesystem>
#include <unordered_set>

#include <algorithm>
#include <array>
#include <set>
#include <deque>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <initializer_list>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#if defined(__linux__) && !defined(__ANDROID__)
#include <csignal>
#include <fstream>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

// ---- shared state between the main thread and the GS thread ------------------------------------------

void ps2xSlowPicture(bool fresh);                  // ps2_slowdown.cpp: the slowdown notes
extern std::atomic<uint64_t> g_ps2xCardWaitNanos;  // ps2_slowdown.cpp
extern std::atomic<uint64_t> g_ps2xImageLoadNanos; // ps2_slowdown.cpp

namespace
{
    GLFWwindow *g_sharedWindow = nullptr;
    bool g_interlockArb = false;
    bool g_interlockNv = false;
    std::atomic<bool> g_rendererRunning{false};
    std::atomic<bool> g_authoritative{false};
    std::atomic<bool> g_showGpu{true};

    constexpr int kPresentSlots = 3;
    struct PresentSlot
    {
        GLuint texture = 0;
        int width = 0;
        int height = 0;
        int scale = 1;
        int psWidth = 0, psHeight = 0; // displayed PS2 picture size
        bool exact = false;            // already at the window's size: show 1:1
        GLsync fence = nullptr;
    };
    std::mutex g_presentMutex;
    PresentSlot g_slots[kPresentSlots];
    int g_published = -1;
    int g_inUse = -1;

    bool rendererRequested()
    {
        const char *v = std::getenv("PS2X_RENDERER");
        return v && std::strcmp(v, "gpu") == 0;
    }

    int gpuScale()
    {
        static const int scale = []()
        {
            const char *v = std::getenv("PS2X_GPU_SCALE");
            const int s = v ? std::atoi(v) : 1;
            return std::clamp(s, 1, 12);
        }();
        return scale;
    }

    bool hasExtension(const char *name)
    {
        GLint count = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &count);
        for (GLint i = 0; i < count; ++i)
        {
            const char *ext = reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (ext && std::strcmp(ext, name) == 0)
                return true;
        }
        return false;
    }
}

void ps2xGpuInitMainThread(void *raylibWindow)
{
    if (!rendererRequested() || !raylibWindow)
        return;
#if defined(_WIN32)
    // On Windows raylib's GetWindowHandle() is the HWND, not the GLFW window. This runs on the main thread with
    // raylib's context current, so GLFW can tell us the window.
    GLFWwindow *mainWindow = glfwGetCurrentContext();
    if (!mainWindow)
        return;
#else
    GLFWwindow *mainWindow = static_cast<GLFWwindow *>(raylibWindow);
#endif
    glfwDefaultWindowHints();
    // A shared context must be made the same way as the window it shares with (WGL / GLX / EGL); on Windows
    // raylib's window is not always the default kind, and GLFW then refuses the share.
    glfwWindowHint(GLFW_CONTEXT_CREATION_API, glfwGetWindowAttrib(mainWindow, GLFW_CONTEXT_CREATION_API));
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    if (std::getenv("PS2X_GPU_DEBUG"))
        glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, GLFW_TRUE);
    GLFWwindow *window = glfwCreateWindow(64, 64, "ps2x-gs", nullptr, mainWindow);
    glfwDefaultWindowHints();
    if (!window)
    {
        std::fprintf(stderr, "[gpu] could not create an OpenGL 4.5 context (window context api 0x%x); using the CPU renderer\n",
                     glfwGetWindowAttrib(mainWindow, GLFW_CONTEXT_CREATION_API));
        return;
    }
    glfwMakeContextCurrent(window);
    const int version = gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress));
    g_interlockArb = hasExtension("GL_ARB_fragment_shader_interlock");
    g_interlockNv = hasExtension("GL_NV_fragment_shader_interlock");
    const char *renderer = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
    const char *glVersion = reinterpret_cast<const char *>(glGetString(GL_VERSION));
    std::fprintf(stderr, "[gpu] context %s on %s (glad %d), interlock arb=%d nv=%d, scale %dx\n",
                 glVersion ? glVersion : "?", renderer ? renderer : "?", version, g_interlockArb ? 1 : 0,
                 g_interlockNv ? 1 : 0, gpuScale());
    glfwMakeContextCurrent(mainWindow);
    if (!version || (!g_interlockArb && !g_interlockNv))
    {
        std::fprintf(stderr, "[gpu] fragment shader interlock is required; using the CPU renderer\n");
        glfwDestroyWindow(window);
        return;
    }
    g_sharedWindow = window;
}

bool ps2xGpuAcquireFrame(Ps2xGpuFrame &out)
{
    GLsync fence = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_presentMutex);
        if (g_published < 0)
            return false;
        PresentSlot &slot = g_slots[g_published];
        g_inUse = g_published;
        fence = slot.fence;
        slot.fence = nullptr;
        out.texture = slot.texture;
        out.width = slot.width;
        out.height = slot.height;
        out.scale = slot.scale;
        out.psWidth = slot.psWidth;
        out.psHeight = slot.psHeight;
        out.exact = slot.exact;
    }
    if (fence)
    {
        glWaitSync(fence, 0, GL_TIMEOUT_IGNORED);
        glDeleteSync(fence);
    }
    return out.texture != 0u;
}

bool ps2xGpuShowing()
{
    return g_rendererRunning.load(std::memory_order_relaxed) && g_showGpu.load(std::memory_order_relaxed);
}

void ps2xGpuToggleView()
{
    if (!g_rendererRunning.load())
    {
        std::fprintf(stderr, "[gpu] F3: GPU renderer not running (set PS2X_RENDERER=gpu)\n");
        return;
    }
    if (g_authoritative.load())
    {
        std::fprintf(stderr, "[gpu] F3: the CPU renderer is off (run with PS2X_GPU_SHADOW=1 to compare)\n");
        return;
    }
    const bool show = !g_showGpu.load();
    g_showGpu.store(show);
    std::fprintf(stderr, "[gpu] F3: showing %s renderer\n", show ? "GPU" : "CPU");
}

// ---- GS-thread renderer --------------------------------------------------------------------------------

namespace
{
    const char *kDrawStateBlock = R"(
layout(std140, binding = 0) uniform DrawState {
    vec4 surf;     // surface size (PS2 pixels), scale
    uvec4 fb;      // fpsm, fbmsk, fba, smooth magnified point-sampled textures
    uvec4 zb;      // zpsm, zmsk, ztest method, has depth surface
    uvec4 test;    // ate, atst, aref, afail
    uvec4 date;    // date, datm, pabe, abe
    uvec4 blend;   // a, b, c, d
    uvec4 misc;    // fix, fge, fog colour, sprite fst rounding
    uvec4 tex;     // tme, tfx, tcc, coordinate mode (0 uv, 1 stq, 2 sprite)
    uvec4 texSize; // width, height, source (0 decoded, 1 surface), linear
    uvec4 wrap;    // wms, wmt, minu | maxu << 16, minv | maxv << 16
    uvec4 texa;    // ta0, ta1, aem, source psm
    uvec4 texSurf; // surface scale x, y; replacement texture scale (0/1: none)
};
)";

    const char *kDrawVertex = R"(
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aZ;
layout(location = 2) in vec4 aColor;
layout(location = 3) in vec3 aSTQ;
layout(location = 4) in vec2 aUV;
layout(location = 5) in float aFog;
out vec2 vZ;
out vec4 vColor;
out vec3 vSTQ;
out vec2 vUV;
out float vFog;
void main()
{
    gl_Position = vec4(aPos / surf.xy * 2.0 - 1.0, 0.0, 1.0);
    gl_PointSize = surf.z;
    vZ = aZ;
    vColor = aColor;
    vSTQ = aSTQ;
    vUV = aUV;
    vFog = aFog;
}
)";

    const char *kDrawFragment = R"(
layout(pixel_interlock_ordered) in;
layout(r32ui, binding = 0) coherent uniform uimage2D colorImg;
layout(r32ui, binding = 1) coherent uniform uimage2D depthImg;
layout(r32ui, binding = 2) coherent uniform uimage2D texImg;
layout(binding = 0) uniform usampler2D decodedTex;
in vec2 vZ;
in vec4 vColor;
in vec3 vSTQ;
in vec2 vUV;
in float vFog;

uvec4 unpackC(uint c) { return uvec4(c & 0xFFu, (c >> 8) & 0xFFu, (c >> 16) & 0xFFu, c >> 24); }
uint packC(uvec4 c) { return (c.r & 0xFFu) | ((c.g & 0xFFu) << 8) | ((c.b & 0xFFu) << 16) | ((c.a & 0xFFu) << 24); }
uint from5551(uint c)
{
    return (((c) & 0x1Fu) << 3) | ((((c >> 5) & 0x1Fu) << 3) << 8) | ((((c >> 10) & 0x1Fu) << 3) << 16) |
           (((c >> 15) & 1u) << 31);
}
uint to5551(uint c)
{
    return ((c & 0xFFu) >> 3) | ((((c >> 8) & 0xFFu) >> 3) << 5) | ((((c >> 16) & 0xFFu) >> 3) << 10) |
           (((c >> 31) & 1u) << 15);
}
uvec4 texa24(uvec4 t)
{
    bool zero = t.r == 0u && t.g == 0u && t.b == 0u;
    t.a = (texa.z != 0u && zero) ? 0u : texa.x;
    return t;
}
uvec4 texa16(uvec4 t)
{
    bool zero = t.r == 0u && t.g == 0u && t.b == 0u;
    if ((t.a & 0x80u) != 0u)
        t.a = texa.y;
    else
        t.a = (texa.z != 0u && zero) ? 0u : texa.x;
    return t;
}
int wrapc(int c, int size, uint mode, uint mn, uint mx)
{
    if (mode == 0u) return int(uint(c) & uint(size - 1));
    if (mode == 1u) return clamp(c, 0, size - 1);
    if (mode == 2u) return min(max(c, int(mn)), int(mx));
    return int((uint(c) & mn) | mx);
}
// A replacement texture (textures_hd) has hdScale() x hdScale() texels for every original one.
int hdScale() { return (texSize.z == 0u && texSurf.z > 1u) ? int(texSurf.z) : 1; }
// A replacement 2x, 4x or 8x the original carries smaller copies of itself (each level half the one before,
// down to the original size); hdLod picks the level the fetches below read.
int hdLod = 0;
int wrapH(int c, int size, uint mode, uint mn, uint mx)
{
    int hs = hdScale() >> hdLod;
    if (hs == 1) return wrapc(c, size, mode, mn, mx);
    if (mode == 1u) return clamp(c, 0, size * hs - 1);
    if (mode == 2u) return min(max(c, int(mn) * hs), int(mx) * hs + hs - 1);
    int o = int(floor(float(c) / float(hs)));
    return wrapc(o, size, mode, mn, mx) * hs + (c - o * hs);
}
uvec4 fetchTex(ivec2 c)
{
    if (texSize.z == 0u)
        return texelFetch(decodedTex, clamp(c, ivec2(0), ivec2(texSize.xy) * (hdScale() >> hdLod) - 1), hdLod);
    uint raw = imageLoad(texImg, c * ivec2(texSurf.xy)).r;
    uint psm = texa.w;
    if (psm == 0u || psm == 48u) return unpackC(raw);
    if (psm == 1u || psm == 49u) return texa24(unpackC(raw & 0xFFFFFFu));
    return texa16(unpackC(from5551(raw & 0xFFFFu)));
}
// Smoothly filtered sample of a replacement texture, at a position in its own texels. A texture the game
// samples without filtering (letters, icons) never reads past its own edge, so neither does this: the
// samples stay inside the copy of the texture that holds 'centre', instead of wrapping to the far side.
vec4 bilinH(vec2 uvf, vec2 centre)
{
    int hs = hdScale() >> hdLod;
    int w = int(texSize.x), h = int(texSize.y);
    uint minu = wrap.z & 0xFFFFu, maxu = wrap.z >> 16, minv = wrap.w & 0xFFFFu, maxv = wrap.w >> 16;
    vec2 s = uvf - 0.5;
    ivec2 c0 = ivec2(floor(s));
    vec2 f = s - vec2(c0);
    ivec2 c1 = c0 + 1;
    if (texSize.w == 0u)
    {
        ivec2 size = ivec2(w, h) * hs;
        ivec2 lo = ivec2(floor(centre / vec2(size))) * size;
        c0 = clamp(c0, lo, lo + size - 1);
        c1 = clamp(c1, lo, lo + size - 1);
    }
    int u0 = wrapH(c0.x, w, wrap.x, minu, maxu), u1 = wrapH(c1.x, w, wrap.x, minu, maxu);
    int v0 = wrapH(c0.y, h, wrap.y, minv, maxv), v1 = wrapH(c1.y, h, wrap.y, minv, maxv);
    vec4 t00 = vec4(fetchTex(ivec2(u0, v0))), t10 = vec4(fetchTex(ivec2(u1, v0)));
    vec4 t01 = vec4(fetchTex(ivec2(u0, v1))), t11 = vec4(fetchTex(ivec2(u1, v1)));
    return mix(mix(t00, t10, f.x), mix(t01, t11, f.x), f.y);
}
uvec4 sampleTex(vec2 uvIn)
{
    int hs = hdScale();
    vec2 uvf = uvIn * float(hs); // in the replacement's texels
    int w = int(texSize.x), h = int(texSize.y);
    uint minu = wrap.z & 0xFFFFu, maxu = wrap.z >> 16, minv = wrap.w & 0xFFFFu, maxv = wrap.w >> 16;
    // Point-sampled textures (text, HUD) that are magnified: instead of square texel blocks, follow the
    // half-way contour of the bilinear surface, which turns stair-steps into straight slanted edges, with
    // a one-pixel soft edge. Colours stay the texture's own. (PS2X_GPU_TEXSMOOTH=0 turns it off.)
    vec2 fw = fwidth(uvf);
    bool contour = false;
    // fb.w: bit 0 point-sampled textures, bits 1-2 smoothly filtered ones (0 off, 1 from the 2x2 texels,
    // 2 from 4x4), bits 8-15 largest ramp steepening for those in 1/8 (0 = up to a one-pixel edge)
    bool point = texSize.w == 0u;
    uint linMode = (fb.w >> 1) & 3u;
    if (point)
    {
        contour = (fb.w & 1u) != 0u && texSize.z == 0u && max(fw.x, fw.y) < 0.5;
        if (!contour && hs == 1) // a replacement is filtered smoothly instead: it has the detail to show
            return fetchTex(ivec2(wrapc(int(uvf.x), w, wrap.x, minu, maxu), wrapc(int(uvf.y), h, wrap.y, minv, maxv)));
    }
    else
    {
        // Smoothly filtered textures enlarged 2.5x or more (crowd, floor art, clothing up close): the same
        // contour, so strong edges stay crisp instead of turning into a wide blur.
        contour = linMode != 0u && texSize.z == 0u && max(fw.x, fw.y) < 0.4;
    }
    if (hs > 1)
    {
        // A replacement already has clean edges: plain smooth filtering. Drawn smaller than its own size it is
        // read from its smaller copies, blended between the two nearest sizes (a fighter across the ring or a
        // crowd member covers far fewer pixels than a 4x texture has texels, and reading the full-size copy
        // there both shimmers and costs a lot).
        float m = max(fw.x, fw.y);
        int maxLod = hs == 2 ? 1 : (hs == 4 ? 2 : (hs == 8 ? 3 : 0));
        if (m <= 1.0)
            return uvec4(clamp(floor(bilinH(uvf, uvf) + 0.5), 0.0, 255.0));
        if (maxLod > 0)
        {
            float lf = min(log2(m), float(maxLod));
            int l0 = int(floor(lf));
            float t = lf - float(l0);
            hdLod = l0;
            vec2 p = uvf / exp2(float(l0));
            vec4 a = bilinH(p, p);
            if (t > 0.02 && l0 < maxLod)
            {
                hdLod = l0 + 1;
                a = mix(a, bilinH(p * 0.5, p * 0.5), t);
            }
            hdLod = 0;
            return uvec4(clamp(floor(a + 0.5), 0.0, 255.0));
        }
        vec2 dx = dFdx(uvf) / 3.0, dy = dFdy(uvf) / 3.0;
        vec4 acc = vec4(0.0);
        for (int j = -1; j <= 1; ++j)
            for (int i = -1; i <= 1; ++i)
                acc += bilinH(uvf + dx * float(i) + dy * float(j), uvf);
        return uvec4(clamp(floor(acc / 9.0 + 0.5), 0.0, 255.0));
    }
    vec2 s = uvf - 0.5;
    ivec2 c0 = ivec2(floor(s));
    vec2 f = s - vec2(c0);
    int u0 = wrapH(c0.x, w, wrap.x, minu, maxu), u1 = wrapH(c0.x + 1, w, wrap.x, minu, maxu);
    int v0 = wrapH(c0.y, h, wrap.y, minv, maxv), v1 = wrapH(c0.y + 1, h, wrap.y, minv, maxv);
    vec4 t00 = vec4(fetchTex(ivec2(u0, v0))), t10 = vec4(fetchTex(ivec2(u1, v0)));
    vec4 t01 = vec4(fetchTex(ivec2(u0, v1))), t11 = vec4(fetchTex(ivec2(u1, v1)));
    vec4 top = t00 + (t10 - t00) * f.x;
    vec4 bottom = t01 + (t11 - t01) * f.x;
    vec4 lin = top + (bottom - top) * f.y;
    if (contour)
    {
        // One brightness-plus-opacity value per texel decides where the edge is, and the result blends the
        // darkest and lightest texel colours, so all channels switch at the same place (no colour fringes).
        // Point-sampled textures look at the 4x4 texels around the sample, so an edge the art already
        // softens over two texels still gets one contour.
        const vec4 kS = vec4(0.299, 0.587, 0.114, 2.0);
        vec4 cl = t00, ch = t00;
        float sl = dot(t00, kS), sh = sl;
        float s10 = dot(t10, kS), s01 = dot(t01, kS), s11 = dot(t11, kS);
        if (s10 < sl) { sl = s10; cl = t10; } if (s10 > sh) { sh = s10; ch = t10; }
        if (s01 < sl) { sl = s01; cl = t01; } if (s01 > sh) { sh = s01; ch = t01; }
        if (s11 < sl) { sl = s11; cl = t11; } if (s11 > sh) { sh = s11; ch = t11; }
        float outer[12];
        int outerCount = 0;
        for (int j = -1; j <= 2 && (point || linMode == 2u); ++j)
            for (int i = -1; i <= 2; ++i)
            {
                if ((i == 0 || i == 1) && (j == 0 || j == 1))
                    continue;
                vec4 n = vec4(fetchTex(ivec2(wrapH(c0.x + i, w, wrap.x, minu, maxu), wrapH(c0.y + j, h, wrap.y, minv, maxv))));
                float sn = dot(n, kS);
                outer[outerCount++] = sn;
                if (sn < sl) { sl = sn; cl = n; }
                if (sn > sh) { sh = sn; ch = n; }
            }
        float midExtra = 0.0, totalExtra = float(outerCount);
        for (int q = 0; q < outerCount; ++q)
        {
            float m = (outer[q] - sl) / max(sh - sl, 1.0);
            midExtra += step(0.2, m) * step(m, 0.8);
        }
        float range = sh - sl;
        float safe = max(range, 1.0);
        float t = (dot(lin, kS) - sl) / safe;
        // Shaded art (chrome, portraits) has most of its texels between the two extremes; two-level art
        // (letters, icons, outlines) has few, even when its edges are softened. Only the latter gets the
        // hard edge - forcing two levels onto a gradient turns it into blotches and stair-steps.
        float midCount = 0.0, total = 4.0;
        {
            float m00 = (dot(t00, kS) - sl) / safe, m10 = (s10 - sl) / safe, m01 = (s01 - sl) / safe, m11 = (s11 - sl) / safe;
            midCount = step(0.2, m00) * step(m00, 0.8) + step(0.2, m10) * step(m10, 0.8) + step(0.2, m01) * step(m01, 0.8) +
                       step(0.2, m11) * step(m11, 0.8);
        }
        midCount += midExtra;
        total += totalExtra;
        // how fast t changes per output pixel
        float dx = dot((t10 - t00) + ((t11 - t01) - (t10 - t00)) * f.y, kS);
        float dy = dot(bottom - top, kS);
        float slope = max((abs(dx) * fw.x + abs(dy) * fw.y) / safe, 1.0e-4);
        // strong contrast (letters, outlines, silhouettes): a hard edge, one output pixel wide for
        // point-sampled art. Weak contrast (gradients, skin, portraits): plain bilinear.
        float k = smoothstep(0.25, 0.55, range / 255.0) * (1.0 - smoothstep(0.35, 0.6, midCount / total));
        float hard = max(1.0 / slope, 1.0);
        float cap = float((fb.w >> 8) & 0xFFu) / 8.0;
        if (!point && cap > 0.0)
            hard = min(hard, max(cap, 1.0));
        float gain = mix(1.0, hard, k);
        lin = mix(lin, mix(cl, ch, clamp((t - 0.5) * gain + 0.5, 0.0, 1.0)), k);
    }
    return uvec4(clamp(floor(lin + 0.5), 0.0, 255.0));
}
uint u8(int v) { return uint(clamp(v, 0, 255)); }

void main()
{
    ivec2 p = ivec2(gl_FragCoord.xy);
    uvec4 vc = uvec4(clamp(ivec4(vColor + 0.001), 0, 255));
    uvec4 c = vc;
    if (tex.x != 0u)
    {
        vec2 uvf;
        if (tex.w == 1u)
        {
            float q = abs(vSTQ.z) > 1.0e-8 ? vSTQ.z : 1.0;
            uvf = vSTQ.xy / q * vec2(texSize.xy);
        }
        else if (tex.w == 0u)
        {
            uvf = floor(vUV) / 16.0;
        }
        else
        {
            uvf = vUV;
            if (misc.w != 0u)
                uvf = floor(uvf * 16.0 + 0.5) / 16.0;
        }
        uvec4 t = sampleTex(uvf);
        bool tcc = tex.z != 0u;
        uint tfx = tex.y;
        if (tfx == 0u)
        {
            c.rgb = uvec3(min((t.rgb * vc.rgb) >> 7, uvec3(255u)));
            c.a = tcc ? min((t.a * vc.a) >> 7, 255u) : vc.a;
        }
        else if (tfx == 1u)
        {
            c.rgb = t.rgb;
            c.a = tcc ? t.a : vc.a;
        }
        else
        {
            c.rgb = min(((t.rgb * vc.rgb) >> 7) + uvec3(vc.a), uvec3(255u));
            if (tfx == 2u)
                c.a = tcc ? min(t.a + vc.a, 255u) : vc.a;
            else
                c.a = tcc ? t.a : vc.a;
        }
    }
    if (misc.y != 0u)
    {
        uint f = u8(int(vFog + 0.001));
        uint inv = 255u - f;
        uvec3 fc = uvec3(misc.z & 0xFFu, (misc.z >> 8) & 0xFFu, (misc.z >> 16) & 0xFFu);
        c.rgb = ((f * c.rgb) >> 8) + ((inv * fc) >> 8);
    }

    bool pass = true;
    if (test.x != 0u)
    {
        uint a = c.a, r = test.z;
        switch (test.y)
        {
        case 0u: pass = false; break;
        case 1u: pass = true; break;
        case 2u: pass = a < r; break;
        case 3u: pass = a <= r; break;
        case 4u: pass = a == r; break;
        case 5u: pass = a >= r; break;
        case 6u: pass = a > r; break;
        default: pass = a != r; break;
        }
    }
    bool wRgb = true, wA = true, wZ = true;
    if (!pass)
    {
        uint af = test.w;
        if (af == 0u) { wRgb = false; wA = false; wZ = false; }
        else if (af == 1u) { wZ = false; }
        else if (af == 2u) { wRgb = false; wA = false; }
        else if (fb.x == 0u) { wA = false; wZ = false; }
        else { wZ = false; }
    }
    bool wFb = wRgb || wA;
    bool anyWrite = wFb || wZ;

    BEGIN_INTERLOCK;
    if (anyWrite)
    {
        uint fpsm = fb.x;
        bool fb16 = fpsm == 2u || fpsm == 10u;
        uint rawFull = imageLoad(colorImg, p).r;
        uint raw = fpsm == 1u ? (rawFull & 0xFFFFFFu) : (fb16 ? (rawFull & 0xFFFFu) : rawFull);
        uint fbrgba = fb16 ? from5551(raw) : raw;
        if (fpsm == 1u)
            fbrgba |= 0x80000000u;
        bool ok = true;
        if (date.x != 0u)
        {
            if (fpsm == 0u) ok = ((raw >> 31) & 1u) == date.y;
            else if (fb16) ok = ((raw >> 15) & 1u) == date.y;
        }
        uint zMaskF = zb.x == 49u ? 0xFFFFFFu : ((zb.x == 50u || zb.x == 58u) ? 0xFFFFu : 0xFFFFFFFFu);
        uint zNew = 0u;
        if (ok)
        {
            double zd = double(vZ.x) * 65536.0lf + double(vZ.y);
            zNew = uint(clamp(zd, 0.0lf, 4294967295.0lf));
            if (zb.z >= 2u)
            {
                uint stored = imageLoad(depthImg, p).r & zMaskF;
                ok = zb.z == 2u ? zNew >= stored : zNew > stored;
            }
        }
        if (ok && wFb)
        {
            uvec4 d = unpackC(fbrgba);
            uvec3 outc = c.rgb;
            if (date.w != 0u && !(date.z != 0u && (c.a & 0x80u) == 0u))
            {
                ivec3 cs = ivec3(c.rgb), cd = ivec3(d.rgb);
                ivec3 A = blend.x == 0u ? cs : (blend.x == 1u ? cd : ivec3(0));
                ivec3 B = blend.y == 0u ? cs : (blend.y == 1u ? cd : ivec3(0));
                ivec3 D = blend.w == 0u ? cs : (blend.w == 1u ? cd : ivec3(0));
                int C = blend.z == 0u ? int(c.a) : (blend.z == 1u ? int(d.a) : int(misc.x));
                outc = uvec3(clamp((((A - B) * C) >> 7) + D, ivec3(0), ivec3(255)));
            }
            uint a = c.a;
            if (wA && fb.z != 0u)
                a |= 0x80u;
            uint pix = packC(uvec4(outc, a));
            if (fb.y != 0u)
                pix = (pix & ~fb.y) | (fbrgba & fb.y);
            if (wRgb && !wA && fpsm == 0u)
                pix = (pix & 0xFFFFFFu) | (fbrgba & 0xFF000000u);
            uint store;
            if (fb16) store = to5551(pix);
            else if (fpsm == 1u) store = (rawFull & 0xFF000000u) | (pix & 0xFFFFFFu);
            else store = pix;
            imageStore(colorImg, p, uvec4(store));
        }
        if (ok && wZ && zb.y == 0u && zb.w != 0u)
        {
            uint zRaw = imageLoad(depthImg, p).r;
            uint st = zb.x == 49u ? ((zRaw & 0xFF000000u) | (zNew & 0xFFFFFFu))
                                  : ((zb.x == 50u || zb.x == 58u) ? (zNew & 0xFFFFu) : zNew);
            imageStore(depthImg, p, uvec4(st));
        }
    }
    END_INTERLOCK;
}
)";

    const char *kScaleCompute = R"(
layout(local_size_x = 8, local_size_y = 8) in;
layout(r32ui, binding = 0) uniform readonly uimage2D srcImg;
layout(r32ui, binding = 1) uniform writeonly uimage2D dstImg;
uniform ivec4 uArgs; // scale x | scale y << 8, destination y (scaled), width (scaled), height (scaled)
void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= uArgs.z || p.y >= uArgs.w)
        return;
    imageStore(dstImg, p + ivec2(0, uArgs.y), uvec4(imageLoad(srcImg, p / ivec2(uArgs.x & 0xFF, uArgs.x >> 8)).r));
}
)";

    const char *kDownCompute = R"(
layout(local_size_x = 8, local_size_y = 8) in;
layout(r32ui, binding = 0) uniform readonly uimage2D srcImg;
layout(r32ui, binding = 1) uniform writeonly uimage2D dstImg;
uniform ivec4 uArgs; // scale x | scale y << 8, source first row (PS2 rows), width, rows
void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= uArgs.z || p.y >= uArgs.w)
        return;
    imageStore(dstImg, p, uvec4(imageLoad(srcImg, ivec2(p.x, p.y + uArgs.y) * ivec2(uArgs.x & 0xFF, uArgs.x >> 8)).r));
}
)";

    const char *kCopyCompute = R"(
layout(local_size_x = 8, local_size_y = 8) in;
layout(r32ui, binding = 0) uniform readonly uimage2D srcImg;
layout(r32ui, binding = 1) uniform writeonly uimage2D dstImg;
uniform ivec4 uArgs; // source first row, destination first row, width, rows (all scaled texels)
void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy);
    if (p.x >= uArgs.z || p.y >= uArgs.w)
        return;
    imageStore(dstImg, ivec2(p.x, p.y + uArgs.y), uvec4(imageLoad(srcImg, ivec2(p.x, p.y + uArgs.x)).r));
}
)";

    const char *kPresentVertex = R"(
void main()
{
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
)";

    const char *kPresentFragment = R"(
layout(r32ui, binding = 0) uniform readonly uimage2D c1Img;
layout(r32ui, binding = 1) uniform readonly uimage2D c2Img;
layout(std140, binding = 1) uniform PresentState {
    uvec4 c1;  // enabled, psm, origin x, origin y
    uvec4 c1b; // width, height
    uvec4 c2;
    uvec4 c2b;
    uvec4 pm;  // mmod, amod, slbg, alp
    uvec4 misc; // bgcolor, scale (x | y << 8 | left black bar << 16), line double, picture filter (circuit bits | strength << 8)
    uvec4 outp; // output width, height (0 = one texel per pixel), shown surface texels x, y
};
out vec4 outColor;
uvec4 decodeDisplay(uint raw, uint psm)
{
    if (psm == 2u || psm == 10u)
    {
        uint c = raw & 0xFFFFu;
        return uvec4((c & 0x1Fu) << 3, ((c >> 5) & 0x1Fu) << 3, ((c >> 10) & 0x1Fu) << 3, ((c >> 15) & 1u) << 7);
    }
    uvec4 v = uvec4(raw & 0xFFu, (raw >> 8) & 0xFFu, (raw >> 16) & 0xFFu, raw >> 24);
    if (psm == 1u)
        v.a = 0x80u;
    return v;
}
vec2 gPos; // centre of the output pixel in PS2 pixels (set by main)
vec3 circuitTexel(int which, ivec2 p, ivec2 n)
{
    uvec4 c = which == 1 ? c1 : c2;
    ivec2 size = which == 1 ? ivec2(c1b.xy) : ivec2(c2b.xy);
    ivec2 at = (ivec2(c.zw) + clamp(p, ivec2(0), size - 1)) * n;
    uint raw = which == 1 ? imageLoad(c1Img, at).r : imageLoad(c2Img, at).r;
    return vec3(decodeDisplay(raw, c.y).rgb);
}
uvec4 readCircuit(int which, ivec2 ps, ivec2 sub, ivec2 n)
{
    uvec4 c = which == 1 ? c1 : c2;
    ivec2 at = (ivec2(c.zw) + ps) * n + sub;
    uint raw = which == 1 ? imageLoad(c1Img, at).r : imageLoad(c2Img, at).r;
    uvec4 v = decodeDisplay(raw, c.y);
    if (((misc.w >> uint(which - 1)) & 1u) == 0u)
        return v;
    // The frame is a picture the game copied in (a movie frame, a still): every PS2 pixel is one flat block.
    // Rebuild it with a Catmull-Rom filter plus sharpening, instead of showing the blocks.
    ivec2 b = ivec2(floor(gPos));
    vec2 f = gPos - vec2(b);
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    float wx[4] = float[4](w0.x, w1.x, w2.x, w3.x);
    float wy[4] = float[4](w0.y, w1.y, w2.y, w3.y);
    vec3 cubic = vec3(0.0), lo = vec3(255.0), hi = vec3(0.0), bil = vec3(0.0), mean = vec3(0.0);
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i)
        {
            vec3 t = circuitTexel(which, b + ivec2(i - 1, j - 1), n);
            cubic += t * (wx[i] * wy[j]);
            mean += t * (1.0 / 16.0);
            lo = min(lo, t);
            hi = max(hi, t);
            if ((i == 1 || i == 2) && (j == 1 || j == 2))
            {
                bil += t * ((i == 1 ? 1.0 - f.x : f.x) * (j == 1 ? 1.0 - f.y : f.y));
            }
        }
    // two sharpening terms: fine detail (against the bilinear value) and local contrast (against the
    // mean of the 4x4 pixels); the result never leaves the range of those 16 pixels, so no halos
    float k = float(misc.w >> 8) / 16.0;
    vec3 sharp = clamp(cubic + (cubic - bil) * k + (cubic - mean) * (k * 0.75), lo, hi);
    return uvec4(uvec3(sharp + 0.5), v.a);
}
uvec3 shade(ivec2 n, int x, int row)
{
    ivec2 ps = ivec2(x / n.x, row / n.y);
    ivec2 sub = ivec2(x - ps.x * n.x, row - ps.y * n.y);
    bool in1 = c1.x != 0u && ps.x < int(c1b.x) && ps.y < int(c1b.y);
    bool in2 = c2.x != 0u && ps.x < int(c2b.x) && ps.y < int(c2b.y);
    uvec3 o = uvec3(0u);
    if (c1.x != 0u && c2.x != 0u)
    {
        o = uvec3(misc.x & 0xFFu, (misc.x >> 8) & 0xFFu, (misc.x >> 16) & 0xFFu);
        if (pm.z == 0u && in2)
            o = readCircuit(2, ps, sub, n).rgb;
        if (in1)
        {
            uvec4 s = readCircuit(1, ps, sub, n);
            uint factor = pm.x != 0u ? pm.w : min(255u, s.a * 2u);
            o = (s.rgb * factor + o * (255u - factor)) / 255u;
        }
    }
    else if (in1)
        o = readCircuit(1, ps, sub, n).rgb;
    else if (in2)
        o = readCircuit(2, ps, sub, n).rgb;
    return o;
}
void main()
{
    // misc.y: scale x | scale y << 8 | left black bar << 16. The output is (width * sx) x (height * sx).
    ivec2 n = ivec2(int(misc.y & 0xFFu), int((misc.y >> 8) & 0xFFu));
    ivec2 fc = ivec2(gl_FragCoord.xy) - ivec2(int(misc.y >> 16), 0);
    int ym = n.y / n.x;
    if (outp.x != 0u)
    {
        // The output is the size of the picture on screen. Each output pixel is the area average of the
        // surface texels it covers, so the picture is resampled once, evenly, instead of being fitted to
        // the window afterwards with a plain bilinear stretch (soft text, uneven rows).
        vec2 scale = vec2(outp.zw) / vec2(outp.xy);
        vec2 p0 = vec2(fc) * scale, p1 = p0 + scale;
        gPos = ((p0 + p1) * 0.5) / vec2(n) - 0.5;
        vec3 acc = vec3(0.0);
        if ((misc.w & 3u) != 0u)
            acc = vec3(shade(n, int((p0.x + p1.x) * 0.5), int((p0.y + p1.y) * 0.5)));
        else
        {
            float wsum = 0.0;
            int x0 = int(floor(p0.x)), y0 = int(floor(p0.y));
            for (int j = 0; j < 5; ++j)
            {
                float wy = min(p1.y, float(y0 + j + 1)) - max(p0.y, float(y0 + j));
                if (wy <= 0.0)
                    break;
                for (int i = 0; i < 5; ++i)
                {
                    float wx = min(p1.x, float(x0 + i + 1)) - max(p0.x, float(x0 + i));
                    if (wx <= 0.0)
                        break;
                    acc += vec3(shade(n, x0 + i, y0 + j)) * (wx * wy);
                    wsum += wx * wy;
                }
            }
            acc /= max(wsum, 1.0e-6);
        }
        outColor = vec4(acc / 255.0, 1.0);
        return;
    }
    gPos = vec2((float(fc.x) + 0.5) / float(n.x), (float(fc.y) + 0.5) / float(misc.z != 0u ? 2 * n.x : n.x)) - 0.5;
    vec3 o;
    if (misc.z != 0u)       // line-doubled half-height frame: every output row has its own surface row when ym == 2
        o = vec3(shade(n, fc.x, (fc.y * ym) / 2));
    else if (ym == 2 && (misc.w & 3u) != 0u) // filtered picture: one sample is the whole pixel
        o = vec3(shade(n, fc.x, fc.y * 2));
    else if (ym == 2)       // full-height frame: average the two sub-rows
        o = (vec3(shade(n, fc.x, fc.y * 2)) + vec3(shade(n, fc.x, fc.y * 2 + 1))) * 0.5;
    else
        o = vec3(shade(n, fc.x, fc.y));
    outColor = vec4(o / 255.0, 1.0);
}
)";

    struct alignas(16) DrawUniforms
    {
        float surf[4];
        uint32_t fb[4];
        uint32_t zb[4];
        uint32_t test[4];
        uint32_t date[4];
        uint32_t blend[4];
        uint32_t misc[4];
        uint32_t tex[4];
        uint32_t texSize[4];
        uint32_t wrap[4];
        uint32_t texa[4];
        uint32_t texSurf[4];
    };
    static_assert(sizeof(DrawUniforms) == 192, "std140 layout");

    struct alignas(16) PresentUniforms
    {
        uint32_t c1[4];
        uint32_t c1b[4];
        uint32_t c2[4];
        uint32_t c2b[4];
        uint32_t pm[4];
        uint32_t misc[4];
        uint32_t outp[4]; // output width, height (0 = one texel per pixel), shown surface texels x, y
    };

    struct Vertex
    {
        float x, y;
        float zHi, zLo;
        float r, g, b, a;
        float s, t, q;
        float u, v;
        float fog;
    };

    int psmFamily(uint32_t psm)
    {
        switch (psm)
        {
        case GS_PSM_CT32:
        case GS_PSM_CT24:
            return 0;
        case GS_PSM_CT16:
            return 1;
        case GS_PSM_CT16S:
            return 2;
        case GS_PSM_Z32:
        case GS_PSM_Z24:
            return 3;
        case GS_PSM_Z16:
            return 4;
        case GS_PSM_Z16S:
            return 5;
        default:
            return -1;
        }
    }

    uint32_t familyPsm(int family)
    {
        static const uint32_t psms[6] = {GS_PSM_CT32, GS_PSM_CT16, GS_PSM_CT16S, GS_PSM_Z32, GS_PSM_Z16, GS_PSM_Z16S};
        return psms[family];
    }

    void pageDims(uint32_t psm, uint32_t &pw, uint32_t &ph)
    {
        switch (psm)
        {
        case GS_PSM_CT16:
        case GS_PSM_CT16S:
        case GS_PSM_Z16:
        case GS_PSM_Z16S:
            pw = 64u;
            ph = 64u;
            return;
        case GS_PSM_T8:
            pw = 128u;
            ph = 64u;
            return;
        case GS_PSM_T4:
            pw = 128u;
            ph = 128u;
            return;
        default: // 32-bit layouts, including T8H/T4HL/T4HH
            pw = 64u;
            ph = 32u;
            return;
        }
    }

    // Calls f(page) for every 8 KB page a rectangle of a buffer touches (approximately for buffers that do
    // not start on a page boundary: the next page of each row is included too).
    template <typename F>
    void forEachPage(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1, F &&f)
    {
        uint32_t pw = 64u, ph = 32u;
        pageDims(psm, pw, ph);
        const uint32_t pagesPerRow = std::max<uint32_t>(1u, (std::max<uint32_t>(bw, 1u) * 64u) / pw);
        const uint32_t basePage = baseBlock / 32u;
        const uint32_t extra = (baseBlock % 32u) != 0u ? 1u : 0u;
        x1 = std::min<uint32_t>(x1, 2047u);
        y1 = std::min<uint32_t>(y1, 2047u);
        const uint32_t px1 = std::min<uint32_t>(x1 / pw + extra, pagesPerRow - 1u + extra);
        for (uint32_t py = y0 / ph; py <= y1 / ph; ++py)
            for (uint32_t px = x0 / pw; px <= px1; ++px)
                f((basePage + py * pagesPerRow + px) & 511u);
    }

    GLuint compileShader(GLenum type, const std::string &source)
    {
        GLuint shader = glCreateShader(type);
        const char *text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log[4096];
            glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[gpu] shader compile failed:\n%s\n", log);
            glDeleteShader(shader);
            return 0;
        }
        return shader;
    }

    GLuint linkProgram(std::initializer_list<GLuint> shaders)
    {
        GLuint program = glCreateProgram();
        for (GLuint s : shaders)
            glAttachShader(program, s);
        glLinkProgram(program);
        for (GLuint s : shaders)
            glDeleteShader(s);
        GLint ok = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &ok);
        if (!ok)
        {
            char log[4096];
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            std::fprintf(stderr, "[gpu] program link failed:\n%s\n", log);
            glDeleteProgram(program);
            return 0;
        }
        return program;
    }

    std::string interlockHeader()
    {
        return g_interlockArb ? "#extension GL_ARB_fragment_shader_interlock : require\n"
                                "#define BEGIN_INTERLOCK beginInvocationInterlockARB()\n"
                                "#define END_INTERLOCK endInvocationInterlockARB()\n"
                              : "#extension GL_NV_fragment_shader_interlock : require\n"
                                "#define BEGIN_INTERLOCK beginInvocationInterlockNV()\n"
                                "#define END_INTERLOCK endInvocationInterlockNV()\n";
    }

    void GLAD_API_PTR debugCallback(GLenum, GLenum type, GLuint, GLenum severity, GLsizei, const GLchar *message, const void *)
    {
        if (severity == GL_DEBUG_SEVERITY_NOTIFICATION)
            return;
        std::fprintf(stderr, "[gpu] GL %s: %s\n", type == GL_DEBUG_TYPE_ERROR ? "error" : "message", message);
    }
}


// ---- movie deblocking -------------------------------------------------------------------------------
// MPEG pictures are coded in 8x8 blocks; at low bitrates the block borders show as small steps. Before a
// movie frame goes to the GPU, find the block grid in the frame and smooth small steps across it. Large
// steps are real edges and stay. (PS2X_GPU_DEBLOCK: 0 off, 1 light, 2 default, 3 strong.)
std::atomic<uint32_t> g_ps2xOutSize{0u}; // size of the picture on screen (width | height << 16), set by the main thread
extern std::atomic<uint64_t> g_ps2xMpegPicturesShown; // Kernel/Stubs/MPEG.cpp
extern std::atomic<int64_t> g_ps2xMovieFrame;         // index of the movie picture last handed to the game
bool ps2xMovieHdKnown();                              // a re-made (movies_hd) version of this movie exists
bool ps2xMovieHdFrame(int64_t want, const uint8_t **rgba, int *w, int *h, uint64_t *serial);

static int ps2xDeblockLevel()
{
    static const int level = []()
    {
        const char *v = std::getenv("PS2X_GPU_DEBLOCK");
        return (v && v[0] != '\0') ? std::clamp(std::atoi(v), 0, 3) : 2;
    }();
    return level;
}

static bool ps2xMovieActive()
{
    using clock = std::chrono::steady_clock;
    static uint64_t s_last = 0;
    static clock::time_point s_changed{};
    const uint64_t now = g_ps2xMpegPicturesShown.load(std::memory_order_relaxed);
    if (now != s_last)
    {
        s_last = now;
        s_changed = clock::now();
        return true;
    }
    return s_changed != clock::time_point{} && clock::now() - s_changed < std::chrono::milliseconds(1500);
}

// Which of the 8 positions holds the block borders along one axis (-1: no visible grid).
static int ps2xBlockPhase(const uint32_t *px, int w, int h, bool vertical)
{
    uint64_t score[8] = {};
    const int n = vertical ? w : h, m = vertical ? h : w;
    for (int t = 2; t < m; t += 3)
        for (int e = 1; e < n; ++e)
        {
            const uint32_t a = vertical ? px[static_cast<size_t>(t) * w + e - 1] : px[static_cast<size_t>(e - 1) * w + t];
            const uint32_t b = vertical ? px[static_cast<size_t>(t) * w + e] : px[static_cast<size_t>(e) * w + t];
            const int d = std::abs(static_cast<int>((a >> 8) & 0xFFu) - static_cast<int>((b >> 8) & 0xFFu));
            if (d < 24)
                score[e & 7] += static_cast<uint64_t>(d);
        }
    int best = 0;
    uint64_t total = 0;
    for (int i = 0; i < 8; ++i)
    {
        total += score[i];
        if (score[i] > score[best])
            best = i;
    }
    const uint64_t others = (total - score[best]) / 7u;
    return (score[best] * 100u > others * 115u) ? best : -1;
}

static void ps2xDeblockAxis(uint32_t *px, int w, int h, bool vertical, int phase, int level)
{
    const int n = vertical ? w : h, m = vertical ? h : w;
    const ptrdiff_t stepN = (vertical ? 1 : w) * 4, stepT = (vertical ? w : 1) * 4;
    const int kFlat = 4 + 2 * level, kEdge = 20 + 12 * level, kSoft = 10 + 6 * level;
    auto *bytes = reinterpret_cast<uint8_t *>(px);
    for (int e = phase; e + 4 <= n; e += 8)
    {
        if (e < 4)
            continue;
        uint8_t *q = bytes + static_cast<ptrdiff_t>(e) * stepN;
        for (int t = 0; t < m; ++t, q += stepT)
            for (int c = 0; c < 3; ++c)
            {
                auto at = [&](int k) -> uint8_t & { return q[k * stepN + c]; };
                const int p0 = at(-1), q0 = at(0), d = q0 - p0, ad = std::abs(d);
                if (ad == 0 || ad >= kEdge)
                    continue;
                const int p1 = at(-2), p2 = at(-3), p3 = at(-4), q1 = at(1), q2 = at(2), q3 = at(3);
                const bool flat = std::abs(p0 - p1) < kFlat && std::abs(p1 - p2) < kFlat && std::abs(p2 - p3) < kFlat &&
                                  std::abs(q0 - q1) < kFlat && std::abs(q1 - q2) < kFlat && std::abs(q2 - q3) < kFlat;
                auto put = [&](int k, int v) { at(k) = static_cast<uint8_t>(std::clamp(v, 0, 255)); };
                if (flat)
                {
                    // both sides are smooth: spread the step over eight pixels
                    put(-1, p0 + d * 7 / 16); put(-2, p1 + d * 5 / 16); put(-3, p2 + d * 3 / 16); put(-4, p3 + d / 16);
                    put(0, q0 - d * 7 / 16);  put(1, q1 - d * 5 / 16);  put(2, q2 - d * 3 / 16);  put(3, q3 - d / 16);
                }
                else if (ad < kSoft)
                {
                    // textured area: soften the border itself
                    put(-1, p0 + d * 3 / 8); put(-2, p1 + d / 8);
                    put(0, q0 - d * 3 / 8);  put(1, q1 - d / 8);
                }
            }
    }
}

static void ps2xDeblockPicture(uint32_t *px, int w, int h)
{
    const int level = ps2xDeblockLevel();
    if (level <= 0 || w < 64 || h < 64)
        return;
    const int px8 = ps2xBlockPhase(px, w, h, true);
    if (px8 >= 0)
        ps2xDeblockAxis(px, w, h, true, px8, level);
    const int py8 = ps2xBlockPhase(px, w, h, false);
    if (py8 >= 0)
        ps2xDeblockAxis(px, w, h, false, py8, level);

    // Colour is stored at half resolution in the movie and comes out as 2x2 squares (stair-stepped colour
    // edges): smooth the colour planes. Brightness gets a small edge-preserving average that removes the
    // low-level noise around edges and what is left of the block pattern, and keeps real edges.
    static std::vector<uint8_t> yp, y2;
    static std::vector<int16_t> cb, cr, tb, tr;
    const size_t count = static_cast<size_t>(w) * h;
    yp.resize(count); y2.resize(count); cb.resize(count); cr.resize(count); tb.resize(count); tr.resize(count);
    for (size_t i = 0; i < count; ++i)
    {
        const int r = px[i] & 0xFF, g = (px[i] >> 8) & 0xFF, b = (px[i] >> 16) & 0xFF;
        yp[i] = static_cast<uint8_t>((77 * r + 150 * g + 29 * b + 128) >> 8);
        cb[i] = static_cast<int16_t>((-43 * r - 85 * g + 128 * b) / 256);
        cr[i] = static_cast<int16_t>((128 * r - 107 * g - 21 * b) / 256);
    }
    for (int y = 0; y < h; ++y)          // colour: [1 2 1] across
    {
        const size_t row = static_cast<size_t>(y) * w;
        for (int x = 0; x < w; ++x)
        {
            const int l = x > 0 ? x - 1 : 0, r = x + 1 < w ? x + 1 : x;
            tb[row + x] = static_cast<int16_t>((cb[row + l] + 2 * cb[row + x] + cb[row + r]) / 4);
            tr[row + x] = static_cast<int16_t>((cr[row + l] + 2 * cr[row + x] + cr[row + r]) / 4);
        }
    }
    for (int y = 0; y < h; ++y)          // colour: [1 2 1] down
    {
        const size_t row = static_cast<size_t>(y) * w;
        const size_t up = y > 0 ? row - w : row, dn = y + 1 < h ? row + w : row;
        for (int x = 0; x < w; ++x)
        {
            cb[row + x] = static_cast<int16_t>((tb[up + x] + 2 * tb[row + x] + tb[dn + x]) / 4);
            cr[row + x] = static_cast<int16_t>((tr[up + x] + 2 * tr[row + x] + tr[dn + x]) / 4);
        }
    }
    const int kNoise = 5 + 3 * level;
    for (int y = 0; y < h; ++y)          // brightness: average with the neighbours that are close in value
    {
        const size_t row = static_cast<size_t>(y) * w;
        const size_t up = y > 0 ? row - w : row, dn = y + 1 < h ? row + w : row;
        for (int x = 0; x < w; ++x)
        {
            const int l = x > 0 ? x - 1 : 0, r = x + 1 < w ? x + 1 : x;
            const int c = yp[row + x];
            int sum = c * 2, n = 2;
            const int nb[8] = {yp[up + l], yp[up + x], yp[up + r], yp[row + l], yp[row + r], yp[dn + l], yp[dn + x], yp[dn + r]};
            for (int v : nb)
                if (std::abs(v - c) < kNoise)
                {
                    sum += v;
                    ++n;
                }
            y2[row + x] = static_cast<uint8_t>((sum + n / 2) / n);
        }
    }
    for (size_t i = 0; i < count; ++i)
    {
        const int yv = y2[i], b = cb[i], r = cr[i];
        const int rr = std::clamp(yv + (359 * r) / 256, 0, 255);
        const int gg = std::clamp(yv - (88 * b + 183 * r) / 256, 0, 255);
        const int bb = std::clamp(yv + (454 * b) / 256, 0, 255);
        px[i] = (px[i] & 0xFF000000u) | static_cast<uint32_t>(rr) | (static_cast<uint32_t>(gg) << 8) | (static_cast<uint32_t>(bb) << 16);
    }
}


// ---- widescreen HUD ----------------------------------------------------------------------------------
// With PS2X_WIDESCREEN the 3D view is 16:9 or wider, but 2D art (HUD, menus, text) is laid out for 4:3 and the
// display stretches it. Such primitives are narrowed about the screen centre by PS2X_HUD_SCALE
// (default 4:3 over the shape shown, 1 = off). "2D" here: drawn without a depth test, not perspective-textured,
// and not spanning the screen (backgrounds and fades stay full width).
// claude_ctl/hud.txt "<scale> <mask>" changes it while running (mask bits: 1 sprites, 2 flat/UV triangles,
// 4 every no-depth-test triangle, 8 also full-width primitives, 16 sprites with a depth test,
// 32 pin HUD pieces to the screen edges, 64 carry menu bars that ran off the picture on to the screen edge,
// 128 attach a box at the left side of the picture, and what is inside it, to the left screen edge). Pinning: in a frame with a 3D scene, a 2D primitive in the lower
// part of the screen is narrowed about the left edge, the centre or the right edge, whichever third its
// middle is in, so the health bars keep their distance from the screen edge. Menus stay centred.
static std::atomic<uint32_t> g_ps2xTexSharp{[]() -> uint32_t
{
    unsigned mode = 2u, cap = 24u;
    if (const char *v = std::getenv("PS2X_GPU_TEXSHARP"))
        std::sscanf(v, "%u %u", &mode, &cap);
    return ((mode & 3u) << 1) | ((cap & 0xFFu) << 8);
}()};
// In-game settings menu: change the sharpening while running.
void ps2xGpuSetTexSharp(uint32_t mode, uint32_t cap)
{
    g_ps2xTexSharp.store(((mode & 3u) << 1) | ((cap & 0xFFu) << 8), std::memory_order_relaxed);
}
static std::atomic<float> g_ps2xHudScale{-1.0f};
// A fight is on screen (a 3D scene with the fight HUD, not a results screen): read by the test player
// (testbot_patch.py), which only presses buttons while this is set. Results screens are only told apart in widescreen
// (the HUD measurements are made there); in 4:3 it is set whenever a 3D scene is shown.
std::atomic<bool> g_ps2xInFight{false};
static std::atomic<uint32_t> g_ps2xHudMask{227u};
extern std::atomic<int> g_ps2xFight[10]; // Pad.cpp: [4] how the fight ended (0 until it's over), [6] fighters in the match

static float ps2xHudScale()
{
    float s = g_ps2xHudScale.load(std::memory_order_relaxed);
    if (s < 0.0f)
    {
        s = 1.0f;
        if (const float view = ps2x_aspect::view(); view > 1.34f)
            s = 4.0f / 3.0f / view;
        const char *v = std::getenv("PS2X_HUD_SCALE");
        if (v && v[0] != '\0')
            s = std::clamp(static_cast<float>(std::atof(v)), 0.25f, 1.0f);
        g_ps2xHudScale.store(s, std::memory_order_relaxed);
    }
    return s;
}

static void ps2xHudPoll()
{
    static uint32_t s_frames = 0;
    if ((++s_frames % 30u) != 0u)
        return;
    if (FILE *f = std::fopen("claude_ctl/tex.txt", "r"))
    {
        unsigned mode = 0u, cap = 0u;
        if (std::fscanf(f, "%u %u", &mode, &cap) >= 1)
            g_ps2xTexSharp.store(((mode & 3u) << 1) | ((cap & 0xFFu) << 8), std::memory_order_relaxed);
        std::fclose(f);
    }
    if (FILE *f = std::fopen("claude_ctl/hud.txt", "r"))
    {
        float s = 0.0f;
        unsigned mask = 227u;
        const int got = std::fscanf(f, "%f %u", &s, &mask);
        std::fclose(f);
        if (got >= 1 && s >= 0.25f && s <= 1.0f)
        {
            g_ps2xHudScale.store(s, std::memory_order_relaxed);
            if (got >= 2)
                g_ps2xHudMask.store(mask, std::memory_order_relaxed);
        }
    }
}

class GSGpuRendererImpl
{
public:
    bool init();
    void onCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command);
    void beforeCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command);
    bool authoritative() const { return m_authoritative; }

private:
    struct Surface
    {
        uint32_t page = 0;
        uint32_t fbw = 0;
        int family = 0;
        uint32_t width = 0;
        uint32_t height = 0;
        uint32_t pagesPerRow = 1;
        uint32_t pageH = 32;
        uint32_t pageCount = 0;
        GLuint texture = 0;
        // Rows whose local memory changed (transfers, clears) and still have to be copied in: refreshed once,
        // when the surface is next drawn to, sampled or shown, however many transfers touched it.
        uint32_t dirtyMin = UINT32_MAX;
        uint32_t dirtyMax = 0;
        uint64_t ownerEpochSeen = 0; // m_ownerEpoch when this surface was last made coherent
        // Rows the game actually uses (drawn, sampled or shown). Surfaces are allocated tall, so without
        // this every surface would seem to alias most of local memory.
        uint32_t usedRows = 0;
        // The rows hold a picture copied in from local memory (movie frame, still) and nothing has been drawn
        // over it: present() can filter it as an image.
        bool cpuImage = false;
        int64_t movieFrame = -1; // movie picture index the copied-in picture belongs to (-1: not a movie)
    };

    struct TexKey
    {
        uint32_t tbp0, tbw, psm, tw, th, texa;
        uint64_t clut;
        bool operator==(const TexKey &o) const
        {
            return tbp0 == o.tbp0 && tbw == o.tbw && psm == o.psm && tw == o.tw && th == o.th && texa == o.texa && clut == o.clut;
        }
    };
    struct TexKeyHash
    {
        size_t operator()(const TexKey &k) const
        {
            uint64_t h = k.clut * 0x9E3779B97F4A7C15ull;
            for (uint32_t v : {k.tbp0, k.tbw, k.psm, k.tw, k.th, k.texa})
                h = (h ^ v) * 0x100000001B3ull;
            return static_cast<size_t>(h ^ (h >> 29));
        }
    };
    struct TexEntry
    {
        GLuint texture = 0;
        uint64_t pageSignature = 0;
        uint64_t lastUse = 0;
        uint32_t hdScale = 1; // a textures_hd replacement: texels per original texel
        bool shared = false;  // 'texture' belongs to the replacement (HdImage::gl), not to this entry
    };

    struct Region
    {
        uint32_t baseBlock, bw, psm, x0, y0, x1, y1;
    };

    struct Batch
    {
        Surface *color = nullptr;
        Surface *depth = nullptr;
        GLuint decoded = 0;
        Surface *texSurface = nullptr;
        GLenum mode = GL_TRIANGLES;
        int scissor[4] = {0, 0, 0, 0};
        DrawUniforms uniforms{};
        std::vector<Vertex> vertices;
        int minY = INT32_MAX;
        int maxY = -1;
        int minX = INT32_MAX;
        int maxX = -1;
    };

    Surface *findSurface(uint32_t page, uint32_t fbw, int family);
    Surface *getSurface(GSCpuBackend &cpu, uint32_t page, uint32_t fbw, int family);
    void refreshRows(GSCpuBackend &cpu, Surface &s, uint32_t y0, uint32_t y1);
    void ensureClean(GSCpuBackend &cpu, Surface *s);
    void ensureCoherent(GSCpuBackend &cpu, Surface *s);
    void prepare(GSCpuBackend &cpu, Surface *s)
    {
        ensureCoherent(cpu, s);
        ensureClean(cpu, s);
    }
    void readbackRows(GSCpuBackend &cpu, Surface &s, uint32_t y0, uint32_t y1);
    // The game starts using rows [usedRows, rows): they may be stale, so they are reloaded on next use.
    void useRows(Surface *s, uint32_t rows)
    {
        if (!s)
            return;
        rows = std::min(rows, s->height);
        if (rows <= s->usedRows)
            return;
        s->dirtyMin = std::min(s->dirtyMin, s->usedRows);
        s->dirtyMax = std::max(s->dirtyMax, rows - 1u);
        s->usedRows = rows;
        s->ownerEpochSeen = 0; // re-check other surfaces' pages over the new rows
    }
    // Same layout, page rows apart: s(x, y) == o(x, y + rowOffset).
    static bool rowAligned(const Surface &s, const Surface &o, int &rowOffset)
    {
        if (s.family != o.family || s.fbw != o.fbw || s.pagesPerRow != o.pagesPerRow)
            return false;
        const int delta = static_cast<int>(s.page) - static_cast<int>(o.page);
        if (delta % static_cast<int>(s.pagesPerRow) != 0)
            return false;
        rowOffset = delta / static_cast<int>(s.pagesPerRow) * static_cast<int>(s.pageH);
        return true;
    }
    void gpuCopyRows(Surface &dst, uint32_t dstY0, Surface &src, int srcY0, uint32_t rows);
    void syncVram(GSCpuBackend &cpu, uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1);
    void syncPages(GSCpuBackend &cpu, const std::vector<uint16_t> &pages);
    void setOwner(uint32_t page, Surface *s)
    {
        if (m_pageOwner[page] != s)
        {
            m_pageOwner[page] = s;
            ++m_ownerEpoch;
        }
    }
    static uint32_t surfacePageRow(const Surface &s, uint32_t page, bool &inside)
    {
        const uint32_t rel = (page + 512u - s.page) & 511u;
        inside = rel < s.pageCount;
        return inside ? rel / s.pagesPerRow : 0u;
    }
    void cpuFlush(GSCpuBackend &cpu);
    void applyPending(GSCpuBackend &cpu);
    uint64_t pageSignature(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t w, uint32_t h);
    GLuint decodedTexture(GSCpuBackend &cpu, const GSDrawState &state, bool twoD, uint32_t *hdScale);
    // textures_hd/<name>_<hash>.png replaces the texture with that content hash; PS2X_TEX_DUMP=1 writes the
    // originals to textures_dump/2d (drawn without a depth test: text, icons, HUD) and textures_dump/3d.
    std::unordered_map<uint64_t, std::string> m_hdFiles;
    // replacements already read from disk (PS2 alpha), by content hash; empty: the file was not usable.
    // The game re-sends text textures all the time (a counting score re-sends every digit), and reading the
    // PNG again each time cost whole frames.
    struct HdImage
    {
        std::vector<uint32_t> px;                // full size, PS2 alpha
        std::vector<std::vector<uint32_t>> mips; // each half the one before, down to the original size
        GLuint gl = 0;                           // uploaded once; the game re-sends its textures all the time, and
                                                 // uploading 16x the data on every re-send cost about 6% of game speed
    };
    std::unordered_map<uint64_t, HdImage> m_hdPixels;
    std::unordered_set<uint64_t> m_dumped;
    bool m_hdScanned = false;
    bool m_texDump = false;
    void submit(GSCpuBackend &cpu, const GSPrimitiveBatch &batch);
    void flush();
    void present(GSCpuBackend &cpu, const GSPresentationRequest &request);
    void traceCapture();

    int m_scale = 1;
    int m_scaleY = 1; // vertical scale (m_scale * PS2X_GPU_YMUL)
    uint32_t m_depthPrimsFrame = 0; // depth-tested primitives since the last present
    uint32_t m_upperSide2dFrame = 0; // textured 2D pieces in the upper part of the picture, left or right third
    uint32_t m_upperLeft2dFrame = 0, m_upperRight2dFrame = 0; // the same, per side
    uint32_t m_resultsFrames = 0;    // frames in a row with both upper sides full of 2D art (a results screen)
    bool m_fightHud = false;        // the last frame had a 3D scene: HUD pieces are pinned to the screen edges
    bool m_panelDrawn = false;      // this frame drew the pause menu's dark panel
    bool m_pinValid = false;        // this frame drew a box attached to the left screen edge (song box)
    float m_pinRect[4] = {0, 0, 0, 0}; // its outline (x0, y0, x1, y1): what is drawn inside moves with it
    bool m_authoritative = false;
    GLuint m_downProgram = 0;
    GLint m_downArgs = -1;
    GLuint m_copyProgram = 0;
    GLint m_copyArgs = -1;
    uint64_t m_gpuCopies = 0;
    GLuint m_readTexture = 0;
    uint32_t m_readW = 0;
    uint32_t m_readH = 0;
    GLuint m_readFbo = 0;
    // Which surface holds the newest contents of each 8 KB page (nullptr: local memory is current).
    std::array<Surface *, 512> m_pageOwner{};
    uint64_t m_ownerEpoch = 1;
    uint64_t m_readbacks = 0;
    // PS2X_GPU_MAXQUEUE (default 2, 0 = off): the GS thread waits when the graphics card is more than this many
    // frames behind, so a card that cannot keep up gives a lower frame rate instead of a pile-up that starves the
    // window's own drawing (seconds at a few frames per second)
    std::deque<GLsync> m_frameFences;
    uint64_t m_queueWaits = 0;
    double m_queueWaitMs = 0.0;
    // PS2X_GPU_TIMING=1: how long the graphics card spends on each shown frame (GL_TIME_ELAPSED from one present
    // to the next), read a few frames later so the game never waits for it; a summary once a second
    std::array<GLuint, 8> m_timeQueries{};
    std::array<bool, 8> m_timePending{};
    unsigned m_timeNext = 0;
    bool m_timeActive = false;
    double m_timeSum = 0.0, m_timeMax = 0.0;
    unsigned m_timeCount = 0, m_timeOver = 0;
    std::chrono::steady_clock::time_point m_timeReport{};
    void gpuTimingFrame();
    // Why surfaces get written back (PS2X_GPU_TRACE): reason + surface -> count, rows.
    const char *m_readbackReason = "other";
    std::string m_readbackDetail;
    std::unordered_map<std::string, std::pair<uint64_t, uint64_t>> m_readbackStats;
    std::unordered_map<std::string, double> m_readbackMs; // GPU wait + download time per readback kind (trace)
    std::unordered_map<std::string, uint64_t> m_clutLoads; // palette loads by kind (trace)
    GLuint m_drawProgram = 0;
    GLuint m_scaleProgram = 0;
    GLint m_scaleArgs = -1;
    GLuint m_presentProgram = 0;
    GLuint m_vao = 0;
    GLuint m_vbo = 0;
    GLuint m_drawUbo = 0;
    GLuint m_presentUbo = 0;
    GLuint m_emptyFbo = 0;
    GLuint m_presentFbo = 0;
    GLuint m_hdTexture = 0, m_hdFbo = 0; // re-made movie frame (movies_hd)
    int m_hdW = 0, m_hdH = 0;
    uint64_t m_hdSerial = 0;
    GLuint m_presentVao = 0;
    GLuint m_dummyImage = 0;
    GLuint m_dummyTexture = 0;
    GLuint m_staging = 0;
    uint32_t m_stagingW = 0;
    uint32_t m_stagingH = 0;

    std::unordered_map<uint32_t, std::unique_ptr<Surface>> m_surfaces;
    std::unordered_map<TexKey, TexEntry, TexKeyHash> m_textures;
    std::array<uint32_t, 512> m_pageGen{};
    std::vector<Region> m_pending;
    Batch m_batch;
    uint64_t m_useCounter = 0;

    uint64_t m_clutGeneration = UINT64_MAX;
    uint32_t m_clutParams = 0;
    uint64_t m_clutHash = 0;
    std::array<uint32_t, 256> m_clut{};

    uint64_t m_draws = 0;
    uint64_t m_prims = 0;
    uint64_t m_frames = 0;
    uint64_t m_captures = 0;
    uint64_t m_noDisplay = 0;
    std::vector<std::array<uint64_t, 5>> m_seenDisplays;
};

bool GSGpuRendererImpl::init()
{
    m_scale = gpuScale();
    {
        // Double height only while the 224 real rows times the scale are fewer than a 4K screen's 2160: from 10x
        // on (2240 and 2688 rows) it only doubled the work, which at 12x was more than the card could keep up with
        // on Grimeyville (frames piled up and the picture fell to a few fps while the game ran on at 60).
        const char *v = std::getenv("PS2X_GPU_YMUL");
        const int mul = (v && v[0] != '\0') ? std::clamp(std::atoi(v), 1, 2) : (m_scale >= 10 ? 1 : 2);
        m_scaleY = m_scale * mul;
    }
    if (std::getenv("PS2X_GPU_DEBUG"))
    {
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(debugCallback, nullptr);
    }
    const std::string interlock = interlockHeader();
    const std::string header = "#version 450\n";
    GLuint vs = compileShader(GL_VERTEX_SHADER, header + kDrawStateBlock + kDrawVertex);
    GLuint fs = compileShader(GL_FRAGMENT_SHADER, header + interlock + kDrawStateBlock + kDrawFragment);
    if (!vs || !fs)
        return false;
    m_drawProgram = linkProgram({vs, fs});
    GLuint cs = compileShader(GL_COMPUTE_SHADER, header + kScaleCompute);
    if (!cs)
        return false;
    m_scaleProgram = linkProgram({cs});
    GLuint pvs = compileShader(GL_VERTEX_SHADER, header + kPresentVertex);
    GLuint pfs = compileShader(GL_FRAGMENT_SHADER, header + kPresentFragment);
    if (!pvs || !pfs)
        return false;
    m_presentProgram = linkProgram({pvs, pfs});
    if (!m_drawProgram || !m_scaleProgram || !m_presentProgram)
        return false;
    m_scaleArgs = glGetUniformLocation(m_scaleProgram, "uArgs");
    GLuint dcs = compileShader(GL_COMPUTE_SHADER, header + kDownCompute);
    if (!dcs)
        return false;
    m_downProgram = linkProgram({dcs});
    if (!m_downProgram)
        return false;
    m_downArgs = glGetUniformLocation(m_downProgram, "uArgs");
    GLuint ccs = compileShader(GL_COMPUTE_SHADER, header + kCopyCompute);
    if (!ccs)
        return false;
    m_copyProgram = linkProgram({ccs});
    if (!m_copyProgram)
        return false;
    m_copyArgs = glGetUniformLocation(m_copyProgram, "uArgs");
    glGenFramebuffers(1, &m_readFbo);
    m_authoritative = std::getenv("PS2X_GPU_SHADOW") == nullptr;

    glGenVertexArrays(1, &m_vao);
    glGenBuffers(1, &m_vbo);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    const GLsizei stride = sizeof(Vertex);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, x)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, zHi)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, r)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, s)));
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, u)));
    glEnableVertexAttribArray(5);
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void *>(offsetof(Vertex, fog)));
    glBindVertexArray(0);
    glGenVertexArrays(1, &m_presentVao);

    glGenBuffers(1, &m_drawUbo);
    glBindBuffer(GL_UNIFORM_BUFFER, m_drawUbo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(DrawUniforms), nullptr, GL_DYNAMIC_DRAW);
    glGenBuffers(1, &m_presentUbo);
    glBindBuffer(GL_UNIFORM_BUFFER, m_presentUbo);
    glBufferData(GL_UNIFORM_BUFFER, sizeof(PresentUniforms), nullptr, GL_DYNAMIC_DRAW);

    glGenFramebuffers(1, &m_emptyFbo);
    glGenFramebuffers(1, &m_presentFbo);

    glGenTextures(1, &m_dummyImage);
    glBindTexture(GL_TEXTURE_2D, m_dummyImage);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, 1, 1);
    glGenTextures(1, &m_dummyTexture);
    glBindTexture(GL_TEXTURE_2D, m_dummyTexture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8UI, 1, 1);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_PROGRAM_POINT_SIZE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    return glGetError() == GL_NO_ERROR;
}

void GSGpuRendererImpl::cpuFlush(GSCpuBackend &cpu)
{
    std::lock_guard<std::mutex> lock(cpu.m_mutex);
    cpu.FlushPendingUnlocked(GSCpuBackend::FlushReason::Readback);
}

GSGpuRendererImpl::Surface *GSGpuRendererImpl::findSurface(uint32_t page, uint32_t fbw, int family)
{
    const uint32_t key = (page & 511u) | ((fbw & 63u) << 9) | (static_cast<uint32_t>(family) << 15);
    auto it = m_surfaces.find(key);
    return it == m_surfaces.end() ? nullptr : it->second.get();
}

GSGpuRendererImpl::Surface *GSGpuRendererImpl::getSurface(GSCpuBackend &cpu, uint32_t page, uint32_t fbw, int family)
{
    fbw = std::max<uint32_t>(fbw, 1u);
    if (Surface *existing = findSurface(page, fbw, family))
        return existing;
    auto surface = std::make_unique<Surface>();
    Surface &s = *surface;
    s.page = page & 511u;
    s.fbw = fbw;
    s.family = family;
    s.width = fbw * 64u;
    uint32_t pw = 64u, ph = 32u;
    pageDims(familyPsm(family), pw, ph);
    s.pageH = ph;
    s.pagesPerRow = std::max<uint32_t>(1u, s.width / pw);
    const uint32_t pageRows = std::max<uint32_t>(1u, (512u - s.page) / s.pagesPerRow);
    s.height = std::clamp<uint32_t>(pageRows * ph, ph, 1024u);
    s.pageCount = ((s.height + ph - 1u) / ph) * s.pagesPerRow;
    glGenTextures(1, &s.texture);
    glBindTexture(GL_TEXTURE_2D, s.texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, static_cast<GLsizei>(s.width * m_scale), static_cast<GLsizei>(s.height * m_scaleY));
    glBindTexture(GL_TEXTURE_2D, 0);
    const uint32_t key = s.page | ((fbw & 63u) << 9) | (static_cast<uint32_t>(family) << 15);
    Surface *result = surface.get();
    m_surfaces[key] = std::move(surface);
    (void)cpu;
    // Rows are filled from local memory as the game starts using them (useRows).
    result->usedRows = 0u;
    if (std::getenv("PS2X_GPU_TRACE"))
        std::fprintf(stderr, "[gpu] surface page=%u fbw=%u family=%d %ux%u\n", result->page, result->fbw, family,
                     result->width, result->height);
    return result;
}

void GSGpuRendererImpl::refreshRows(GSCpuBackend &cpu, Surface &s, uint32_t y0, uint32_t y1)
{
    if (y0 > y1 || y0 >= s.height)
        return;
    y1 = std::min(y1, s.height - 1u);
    cpuFlush(cpu);
    const uint32_t rows = y1 - y0 + 1u;
    std::vector<uint32_t> pixels(static_cast<size_t>(s.width) * rows);
    const uint32_t psm = familyPsm(s.family);
    const uint32_t base = s.page * 32u;
    for (uint32_t y = 0; y < rows; ++y)
        for (uint32_t x = 0; x < s.width; ++x)
            pixels[static_cast<size_t>(y) * s.width + x] = cpu.ReadVramUnlocked(psm, base, s.fbw, x, y0 + y);

    if (m_stagingW < s.width || m_stagingH < rows)
    {
        if (m_staging)
            glDeleteTextures(1, &m_staging);
        m_stagingW = std::max(m_stagingW, s.width);
        m_stagingH = std::max(m_stagingH, rows);
        glGenTextures(1, &m_staging);
        glBindTexture(GL_TEXTURE_2D, m_staging);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, static_cast<GLsizei>(m_stagingW), static_cast<GLsizei>(m_stagingH));
    }
    if (y0 == 0u && rows >= 128u)
        s.cpuImage = true;
    if (y0 == 0u && rows >= 128u)
        s.movieFrame = -1;
    if (y0 == 0u && rows >= 128u && s.family == 0 && ps2xMovieActive())
    {
        s.movieFrame = g_ps2xMovieFrame.load(std::memory_order_relaxed);
        if (!ps2xMovieHdKnown()) // a re-made movie replaces the picture anyway
            ps2xDeblockPicture(pixels.data(), static_cast<int>(s.width), static_cast<int>(rows));
    }
    glBindTexture(GL_TEXTURE_2D, m_staging);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(s.width), static_cast<GLsizei>(rows), GL_RED_INTEGER,
                    GL_UNSIGNED_INT, pixels.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    glMemoryBarrier(GL_TEXTURE_UPDATE_BARRIER_BIT);

    glUseProgram(m_scaleProgram);
    glBindImageTexture(0, m_staging, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindImageTexture(1, s.texture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    const int w = static_cast<int>(s.width) * m_scale;
    const int h = static_cast<int>(rows) * m_scaleY;
    glUniform4i(m_scaleArgs, m_scale | (m_scaleY << 8), static_cast<int>(y0) * m_scaleY, w, h);
    glDispatchCompute(static_cast<GLuint>((w + 7) / 8), static_cast<GLuint>((h + 7) / 8), 1u);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
}

void GSGpuRendererImpl::applyPending(GSCpuBackend &cpu)
{
    if (m_pending.empty())
        return;
    flush();
    std::vector<Region> regions;
    regions.swap(m_pending);
    for (const Region &r : regions)
    {
        std::vector<uint16_t> pages;
        forEachPage(r.baseBlock, r.bw, r.psm, r.x0, r.y0, r.x1, r.y1, [&](uint32_t page)
                    {
                        ++m_pageGen[page];
                        setOwner(page, nullptr);
                        pages.push_back(static_cast<uint16_t>(page)); });
        for (auto &entry : m_surfaces)
        {
            Surface &s = *entry.second;
            uint32_t minRow = UINT32_MAX, maxRow = 0u;
            for (uint16_t page : pages)
            {
                const uint32_t rel = (page + 512u - s.page) & 511u;
                if (rel >= s.pageCount)
                    continue;
                const uint32_t row = rel / s.pagesPerRow;
                minRow = std::min(minRow, row);
                maxRow = std::max(maxRow, row);
            }
            if (minRow != UINT32_MAX && minRow * s.pageH < s.usedRows)
            {
                s.dirtyMin = std::min(s.dirtyMin, minRow * s.pageH);
                s.dirtyMax = std::max(s.dirtyMax, std::min((maxRow + 1u) * s.pageH, s.usedRows) - 1u);
            }
        }
    }
}

void GSGpuRendererImpl::ensureClean(GSCpuBackend &cpu, Surface *s)
{
    if (!s || s->dirtyMin == UINT32_MAX)
        return;
    const uint32_t y0 = s->dirtyMin, y1 = s->dirtyMax;
    s->dirtyMin = UINT32_MAX;
    s->dirtyMax = 0;
    if (m_batch.color == s || m_batch.depth == s || m_batch.texSurface == s)
        flush();
    // Reloading rows from local memory must not lose pixels drawn on the GPU since: write those back first.
    m_readbackReason = "reload";
    syncVram(cpu, s->page * 32u, s->fbw, familyPsm(s->family), 0u, y0, s->width - 1u, std::min(y1, s->height - 1u));
    m_readbackReason = "other";
    refreshRows(cpu, *s, y0, y1);
}

static bool s_gpuTraceOn()
{
    static const bool on = std::getenv("PS2X_GPU_TRACE") != nullptr;
    return on;
}

void GSGpuRendererImpl::readbackRows(GSCpuBackend &cpu, Surface &s, uint32_t y0, uint32_t y1)
{
    if (y0 > y1 || y0 >= s.height)
        return;
    y1 = std::min(y1, s.height - 1u);
    const auto readbackStart = std::chrono::steady_clock::now();
    if (m_batch.color == &s || m_batch.depth == &s)
        flush();
    const uint32_t rows = y1 - y0 + 1u;
    if (m_readW < s.width || m_readH < rows)
    {
        if (m_readTexture)
            glDeleteTextures(1, &m_readTexture);
        m_readW = std::max(m_readW, s.width);
        m_readH = std::max(m_readH, rows);
        glGenTextures(1, &m_readTexture);
        glBindTexture(GL_TEXTURE_2D, m_readTexture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, static_cast<GLsizei>(m_readW), static_cast<GLsizei>(m_readH));
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glUseProgram(m_downProgram);
    glBindImageTexture(0, s.texture, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindImageTexture(1, m_readTexture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    glUniform4i(m_downArgs, m_scale | (m_scaleY << 8), static_cast<int>(y0), static_cast<int>(s.width), static_cast<int>(rows));
    glDispatchCompute((s.width + 7u) / 8u, (rows + 7u) / 8u, 1u);
    glMemoryBarrier(GL_FRAMEBUFFER_BARRIER_BIT | GL_PIXEL_BUFFER_BARRIER_BIT | GL_TEXTURE_UPDATE_BARRIER_BIT);
    std::vector<uint32_t> pixels(static_cast<size_t>(s.width) * rows);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, m_readFbo);
    glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_readTexture, 0);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glReadPixels(0, 0, static_cast<GLsizei>(s.width), static_cast<GLsizei>(rows), GL_RED_INTEGER, GL_UNSIGNED_INT, pixels.data());
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    const auto readbackTime = std::chrono::steady_clock::now() - readbackStart;
    const double readbackMs = std::chrono::duration<double, std::milli>(readbackTime).count();
    g_ps2xCardWaitNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(readbackTime).count()), std::memory_order_relaxed);

    std::lock_guard<std::mutex> lock(cpu.m_mutex);
    cpu.FlushPendingUnlocked(GSCpuBackend::FlushReason::Readback);
    const uint32_t psm = familyPsm(s.family);
    const uint32_t base = s.page * 32u;
    for (uint32_t y = 0; y < rows; ++y)
        for (uint32_t x = 0; x < s.width; ++x)
            cpu.WriteVramUnlocked(psm, base, s.fbw, x, y0 + y, pixels[static_cast<size_t>(y) * s.width + x]);
    ++m_readbacks;
    static const bool s_trace = std::getenv("PS2X_GPU_TRACE") != nullptr;
    if (s_trace)
    {
        char key[200];
        std::snprintf(key, sizeof(key), "%s%s surface(page=%u fbw=%u fam=%d)", m_readbackReason, m_readbackDetail.c_str(),
                      s.page, s.fbw, s.family);
        auto &stat = m_readbackStats[key];
        ++stat.first;
        stat.second += rows;
        m_readbackMs[key] += readbackMs;
    }
}

void GSGpuRendererImpl::syncPages(GSCpuBackend &cpu, const std::vector<uint16_t> &pages)
{
    // Write back, per owning surface, the rows holding these pages; those pages are then current in
    // local memory.
    for (;;)
    {
        Surface *owner = nullptr;
        uint32_t minRow = UINT32_MAX, maxRow = 0u;
        for (uint16_t page : pages)
        {
            Surface *o = m_pageOwner[page];
            if (!o || (owner && o != owner))
                continue;
            bool inside = false;
            const uint32_t row = surfacePageRow(*o, page, inside);
            if (!inside)
            {
                setOwner(page, nullptr);
                continue;
            }
            owner = o;
            minRow = std::min(minRow, row);
            maxRow = std::max(maxRow, row);
        }
        if (!owner)
            return;
        readbackRows(cpu, *owner, minRow * owner->pageH, (maxRow + 1u) * owner->pageH - 1u);
        // Every page in those rows that this surface owned is current now.
        for (uint32_t row = minRow; row <= maxRow; ++row)
            for (uint32_t col = 0; col < owner->pagesPerRow; ++col)
            {
                const uint32_t page = (owner->page + row * owner->pagesPerRow + col) & 511u;
                if (m_pageOwner[page] == owner)
                    setOwner(page, nullptr);
            }
    }
}

void GSGpuRendererImpl::syncVram(GSCpuBackend &cpu, uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t x0, uint32_t y0,
                                 uint32_t x1, uint32_t y1)
{
    if (!m_authoritative)
        return;
    std::vector<uint16_t> pages;
    forEachPage(baseBlock, bw, psm, x0, y0, x1, y1, [&](uint32_t page)
                {
                    if (m_pageOwner[page])
                        pages.push_back(static_cast<uint16_t>(page)); });
    if (!pages.empty())
        syncPages(cpu, pages);
}

void GSGpuRendererImpl::ensureCoherent(GSCpuBackend &cpu, Surface *s)
{
    if (!m_authoritative || !s || s->ownerEpochSeen == m_ownerEpoch)
        return;
    // Pages of this surface whose newest contents live in another surface (an alias at a different
    // width or format): write those back and reload the rows from local memory.
    std::vector<uint16_t> pages;
    const uint32_t rows = s->usedRows;
    const uint32_t scanPages = std::min(s->pageCount, ((rows + s->pageH - 1u) / s->pageH) * s->pagesPerRow);
    for (uint32_t i = 0; i < scanPages; ++i)
    {
        const uint32_t page = (s->page + i) & 511u;
        Surface *o = m_pageOwner[page];
        if (!o || o == s)
            continue;
        int offset = 0;
        bool inside = false;
        const uint32_t row = surfacePageRow(*s, page, inside);
        if (inside && rowAligned(*s, *o, offset))
        {
            // Same layout: copy the page row straight from the owner on the GPU (keeps upscaled detail).
            const int srcY = static_cast<int>(row * s->pageH) + offset;
            if (srcY >= 0 && srcY + static_cast<int>(s->pageH) <= static_cast<int>(o->height))
            {
                if (m_batch.color == o || m_batch.depth == o)
                    flush();
                gpuCopyRows(*s, row * s->pageH, *o, srcY, s->pageH);
                // Both hold the newest pixels now; the owner (and stale local memory) stay as they are.
                continue;
            }
        }
        pages.push_back(static_cast<uint16_t>(page));
    }
    if (!pages.empty())
    {
        m_readbackReason = "alias";
        {
            char detail[160];
            std::snprintf(detail, sizeof(detail), "(for page=%u fbw=%u fam=%d used=%u%s)", s->page, s->fbw, s->family,
                          s->usedRows, s->dirtyMin == UINT32_MAX ? "" : " +dirty");
            m_readbackDetail = detail;
        }
        syncPages(cpu, pages);
        m_readbackReason = "other";
        m_readbackDetail.clear();
        for (uint16_t page : pages)
        {
            bool inside = false;
            const uint32_t row = surfacePageRow(*s, page, inside);
            if (!inside)
                continue;
            s->dirtyMin = std::min(s->dirtyMin, row * s->pageH);
            s->dirtyMax = std::max(s->dirtyMax, (row + 1u) * s->pageH - 1u);
        }
    }
    s->ownerEpochSeen = m_ownerEpoch;
}

void GSGpuRendererImpl::gpuCopyRows(Surface &dst, uint32_t dstY0, Surface &src, int srcY0, uint32_t rows)
{
    if (dstY0 >= dst.height)
        return;
    rows = std::min(rows, dst.height - dstY0);
    dst.cpuImage = false;
    glUseProgram(m_copyProgram);
    glBindImageTexture(0, src.texture, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindImageTexture(1, dst.texture, 0, GL_FALSE, 0, GL_WRITE_ONLY, GL_R32UI);
    const int w = static_cast<int>(std::min(dst.width, src.width)) * m_scale;
    const int h = static_cast<int>(rows) * m_scaleY;
    glUniform4i(m_copyArgs, srcY0 * m_scaleY, static_cast<int>(dstY0) * m_scaleY, w, h);
    glDispatchCompute(static_cast<GLuint>((w + 7) / 8), static_cast<GLuint>((h + 7) / 8), 1u);
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    ++m_gpuCopies;
}

uint64_t GSGpuRendererImpl::pageSignature(uint32_t baseBlock, uint32_t bw, uint32_t psm, uint32_t w, uint32_t h)
{
    uint64_t sig = 0x84222325ull;
    forEachPage(baseBlock, bw, psm, 0u, 0u, w - 1u, h - 1u, [&](uint32_t page)
                { sig = (sig ^ (static_cast<uint64_t>(m_pageGen[page]) << 9 | page)) * 0x100000001B3ull; });
    return sig;
}

GLuint GSGpuRendererImpl::decodedTexture(GSCpuBackend &cpu, const GSDrawState &state, bool twoD, uint32_t *hdScale)
{
    const GSTex0Reg &tex = state.context.tex0;
    const uint32_t w = std::max<uint32_t>(state.textureWidth, 1u);
    const uint32_t h = std::max<uint32_t>(state.textureHeight, 1u);
    const bool indexed = tex.psm == GS_PSM_T8 || tex.psm == GS_PSM_T4 || tex.psm == GS_PSM_T8H ||
                         tex.psm == GS_PSM_T4HL || tex.psm == GS_PSM_T4HH;
    const uint32_t texaBits = static_cast<uint32_t>(state.texa.ta0) | (static_cast<uint32_t>(state.texa.ta1) << 8) |
                              (state.texa.aem ? 0x10000u : 0u);
    if (indexed)
    {
        const uint32_t params = static_cast<uint32_t>(tex.cpsm) | (static_cast<uint32_t>(tex.csm) << 6) |
                                (static_cast<uint32_t>(tex.csa) << 8) | (static_cast<uint32_t>(tex.psm) << 14);
        const uint64_t gen = cpu.m_clutGeneration;
        if (gen != m_clutGeneration || params != m_clutParams || (m_clutHash >> 40) != texaBits)
        {
            cpu.ExpandClut(state, m_clut.data());
            uint64_t hash = 0xCBF29CE484222325ull;
            for (uint32_t c : m_clut)
                hash = (hash ^ c) * 0x100000001B3ull;
            m_clutGeneration = gen;
            m_clutParams = params;
            m_clutHash = (hash & 0xFFFFFFFFFFull) | (static_cast<uint64_t>(texaBits) << 40);
        }
    }
    const bool usesTexa = !indexed && tex.psm != GS_PSM_CT32 && tex.psm != GS_PSM_Z32;
    TexKey key{tex.tbp0, std::max<uint32_t>(tex.tbw, 1u), tex.psm, w, h, usesTexa ? texaBits : 0u, indexed ? m_clutHash : 0u};
    const uint64_t signature = pageSignature(tex.tbp0, key.tbw, tex.psm, w, h);
    TexEntry &entry = m_textures[key];
    entry.lastUse = ++m_useCounter;
    if (entry.texture && entry.pageSignature == signature)
    {
        *hdScale = entry.hdScale;
        return entry.texture;
    }

    m_readbackReason = "texture";
    {
        char detail[96];
        std::snprintf(detail, sizeof(detail), "(tbp0=%u tbw=%u psm=%u %ux%u)", tex.tbp0, key.tbw, tex.psm, w, h);
        m_readbackDetail = detail;
    }
    syncVram(cpu, tex.tbp0, key.tbw, tex.psm, 0u, 0u, w - 1u, h - 1u);
    m_readbackReason = "other";
    m_readbackDetail.clear();
    cpuFlush(cpu);
    std::vector<uint32_t> rgba(static_cast<size_t>(w) * h);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
        {
            uint32_t raw = cpu.ReadVramUnlocked(tex.psm, tex.tbp0, key.tbw, x, y);
            uint32_t out;
            if (indexed)
            {
                out = m_clut[raw & 0xFFu];
            }
            else
            {
                switch (tex.psm)
                {
                case GS_PSM_CT32:
                case GS_PSM_Z32:
                    out = raw;
                    break;
                case GS_PSM_CT24:
                case GS_PSM_Z24:
                {
                    out = raw & 0x00FFFFFFu;
                    const bool zero = out == 0u;
                    const uint32_t a = (state.texa.aem && zero) ? 0u : state.texa.ta0;
                    out |= a << 24;
                    break;
                }
                default:
                {
                    const uint32_t c = raw & 0xFFFFu;
                    out = ((c & 0x1Fu) << 3) | (((c >> 5) & 0x1Fu) << 11) | (((c >> 10) & 0x1Fu) << 19);
                    uint32_t a;
                    if (c & 0x8000u)
                        a = state.texa.ta1;
                    else
                        a = (state.texa.aem && out == 0u) ? 0u : state.texa.ta0;
                    out |= a << 24;
                    break;
                }
                }
            }
            rgba[static_cast<size_t>(y) * w + x] = out;
        }
    // ---- dumps and replacements, keyed by the decoded content
    if (!m_hdScanned)
    {
        m_hdScanned = true;
        m_texDump = std::getenv("PS2X_TEX_DUMP") != nullptr;
        const char *off = std::getenv("PS2X_TEX_HD");
        std::error_code ec;
        if (!(off && off[0] == '0'))
            for (const auto &file : std::filesystem::directory_iterator("textures_hd", ec))
            {
                const std::string name = file.path().stem().string(); // <anything>_<16 hex digits>
                if (file.path().extension() != ".png" || name.size() < 16u)
                    continue;
                m_hdFiles[std::strtoull(name.substr(name.size() - 16u).c_str(), nullptr, 16)] = file.path().string();
            }
        if (!m_hdFiles.empty())
            std::fprintf(stderr, "[gpu] %zu replacement textures in textures_hd\n", m_hdFiles.size());
        // PS2X_PROMPTS=<style>: button prompts for another controller (tools/prompts/make_prompts.py) take the
        // place of the images with the same content hash, whether or not textures_hd is in use.
        if (const char *style = std::getenv("PS2X_PROMPTS"); style && style[0] != '\0' && std::string(style).find_first_of("./\\") == std::string::npos)
        {
            size_t n = 0;
            for (const auto &file : std::filesystem::directory_iterator(std::string("textures_prompts/") + style, ec))
            {
                const std::string name = file.path().stem().string();
                if (file.path().extension() != ".png" || name.size() < 16u)
                    continue;
                m_hdFiles[std::strtoull(name.substr(name.size() - 16u).c_str(), nullptr, 16)] = file.path().string();
                ++n;
            }
            std::fprintf(stderr, "[gpu] %zu button-prompt images from textures_prompts/%s\n", n, style);
        }
        if (m_texDump)
        {
            std::filesystem::create_directories("textures_dump/2d", ec);
            std::filesystem::create_directories("textures_dump/3d", ec);
        }
    }
    entry.hdScale = 1u;
    HdImage *hdImage = nullptr;
    const uint32_t *upload = rgba.data();
    uint32_t upW = w, upH = h;
    if (m_texDump || !m_hdFiles.empty())
    {
        uint64_t hash = 0xCBF29CE484222325ull ^ (static_cast<uint64_t>(w) << 32 | h);
        bool plainAlpha = true; // PS2 alpha: 0x80 is opaque; larger values are only used for special blends
        for (uint32_t v : rgba)
        {
            hash = (hash ^ v) * 0x100000001B3ull;
            plainAlpha = plainAlpha && (v >> 24) <= 0x80u;
        }
        if (m_texDump && plainAlpha && w >= 8u && h >= 8u && m_dumped.insert(hash).second)
        {
            std::vector<uint32_t> out(rgba.size());
            for (size_t i = 0; i < rgba.size(); ++i) // alpha 0..0x80 -> 0..255 so image tools see it as usual
                out[i] = (rgba[i] & 0x00FFFFFFu) | (std::min<uint32_t>((rgba[i] >> 24) * 2u, 255u) << 24);
            char name[128];
            std::snprintf(name, sizeof(name), "textures_dump/%s/%ux%u_%016llx.png", twoD ? "2d" : "3d", w, h,
                          static_cast<unsigned long long>(hash));
            Image img{out.data(), static_cast<int>(w), static_cast<int>(h), 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
            ExportImage(img, name);
        }
        auto found = m_hdFiles.find(hash);
        if (found != m_hdFiles.end() && plainAlpha)
        {
            auto cached = m_hdPixels.find(hash);
            if (cached == m_hdPixels.end())
            {
                HdImage hd;
                const auto loadStart = std::chrono::steady_clock::now();
                Image img = LoadImage(found->second.c_str());
                if (img.data)
                    ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
                const uint32_t sc = img.data ? static_cast<uint32_t>(img.width) / w : 0u;
                if (img.data && sc >= 2u && sc <= 8u && static_cast<uint32_t>(img.width) == w * sc && static_cast<uint32_t>(img.height) == h * sc)
                {
                    hd.px.resize(static_cast<size_t>(img.width) * img.height);
                    std::memcpy(hd.px.data(), img.data, hd.px.size() * 4u);
                    for (uint32_t &v : hd.px) // back to PS2 alpha
                        v = (v & 0x00FFFFFFu) | ((((v >> 24) + 1u) / 2u) << 24);
                    if (sc == 2u || sc == 4u || sc == 8u)
                    {
                        const std::vector<uint32_t> *src = &hd.px;
                        for (uint32_t s2 = sc / 2u; s2 >= 1u; s2 /= 2u)
                        {
                            const uint32_t mw = w * s2, mh = h * s2;
                            std::vector<uint32_t> level(static_cast<size_t>(mw) * mh);
                            for (uint32_t y = 0; y < mh; ++y)
                                for (uint32_t x = 0; x < mw; ++x)
                                {
                                    const uint32_t *r0 = src->data() + static_cast<size_t>(2u * y) * (2u * mw) + 2u * x;
                                    const uint32_t *r1 = r0 + 2u * mw;
                                    uint32_t out = 0u;
                                    for (uint32_t shift = 0u; shift < 32u; shift += 8u)
                                        out |= ((((r0[0] >> shift) & 0xFFu) + ((r0[1] >> shift) & 0xFFu) + ((r1[0] >> shift) & 0xFFu) +
                                                 ((r1[1] >> shift) & 0xFFu) + 2u) / 4u) << shift;
                                    level[static_cast<size_t>(y) * mw + x] = out;
                                }
                            hd.mips.push_back(std::move(level));
                            src = &hd.mips.back();
                            if (s2 == 1u)
                                break;
                        }
                    }
                }
                else
                    std::fprintf(stderr, "[gpu] replacement %s ignored (must be 2-8x the original %ux%u)\n", found->second.c_str(), w, h);
                if (img.data)
                    UnloadImage(img);
                cached = m_hdPixels.emplace(hash, std::move(hd)).first;
                g_ps2xImageLoadNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                                   std::chrono::steady_clock::now() - loadStart).count()),
                                               std::memory_order_relaxed);
            }
            if (!cached->second.px.empty())
            {
                const uint32_t sc = static_cast<uint32_t>(std::lround(std::sqrt(static_cast<double>(cached->second.px.size()) / (static_cast<double>(w) * h))));
                upload = cached->second.px.data();
                upW = w * sc;
                upH = h * sc;
                entry.hdScale = sc;
                hdImage = &cached->second;
            }
        }
    }
    *hdScale = entry.hdScale;
    if (hdImage)
    {
        if (!hdImage->gl)
        {
            glGenTextures(1, &hdImage->gl);
            glBindTexture(GL_TEXTURE_2D, hdImage->gl);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8UI, static_cast<GLsizei>(upW), static_cast<GLsizei>(upH), 0, GL_RGBA_INTEGER,
                         GL_UNSIGNED_BYTE, upload);
            GLint lastLevel = 0;
            for (const std::vector<uint32_t> &level : hdImage->mips)
            {
                ++lastLevel;
                glTexImage2D(GL_TEXTURE_2D, lastLevel, GL_RGBA8UI, static_cast<GLsizei>(upW >> lastLevel), static_cast<GLsizei>(upH >> lastLevel),
                             0, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, level.data());
            }
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, lastLevel);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        if (entry.texture && !entry.shared)
            glDeleteTextures(1, &entry.texture);
        entry.texture = hdImage->gl;
        entry.shared = true;
    }
    else
    {
        if (entry.shared)
        {
            entry.texture = 0;
            entry.shared = false;
        }
        if (!entry.texture)
            glGenTextures(1, &entry.texture);
        glBindTexture(GL_TEXTURE_2D, entry.texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8UI, static_cast<GLsizei>(upW), static_cast<GLsizei>(upH), 0, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE,
                     upload);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    entry.pageSignature = pageSignature(tex.tbp0, key.tbw, tex.psm, w, h);

    // Keep the cache bounded.
    if (m_textures.size() > 4096u)
    {
        std::vector<std::pair<uint64_t, TexKey>> ages;
        ages.reserve(m_textures.size());
        for (auto &e : m_textures)
            ages.push_back({e.second.lastUse, e.first});
        std::sort(ages.begin(), ages.end(), [](const auto &a, const auto &b)
                  { return a.first < b.first; });
        for (size_t i = 0; i < ages.size() / 2; ++i)
        {
            auto it = m_textures.find(ages[i].second);
            if (it->second.texture == entry.texture)
                continue;
            if (!it->second.shared)
                glDeleteTextures(1, &it->second.texture);
            m_textures.erase(it);
        }
        return m_textures[key].texture;
    }
    return entry.texture;
}

void GSGpuRendererImpl::submit(GSCpuBackend &cpu, const GSPrimitiveBatch &prim)
{
    applyPending(cpu);
    const GSDrawState &state = prim.state;
    const GSContext &ctx = state.context;
    if (ctx.frame.fbw == 0u)
        return;
    const uint32_t ztest = ((ctx.test >> 16) & 1u) != 0u ? static_cast<uint32_t>((ctx.test >> 17) & 3u) : 1u;
    if (ztest == 0u)
        return;
    const int colorFamily = psmFamily(ctx.frame.psm);
    if (colorFamily < 0 || colorFamily > 2)
        return;

    GLenum mode = GL_TRIANGLES;
    switch (state.prim.type)
    {
    case GS_PRIM_POINT:
        mode = GL_POINTS;
        break;
    case GS_PRIM_LINE:
    case GS_PRIM_LINESTRIP:
        mode = GL_LINES;
        break;
    default:
        break;
    }
    const bool sprite = state.prim.type == GS_PRIM_SPRITE;
    const uint32_t needed = mode == GL_POINTS ? 1u : (mode == GL_LINES || sprite ? 2u : 3u);
    if (prim.vertexCount < needed)
        return;

    Surface *color = getSurface(cpu, ctx.frame.fbp, ctx.frame.fbw, colorFamily);
    const bool zwrite = !ctx.zbuf.zmask;
    Surface *depth = nullptr;
    uint32_t zpsm = ctx.zbuf.psm;
    if (psmFamily(zpsm) < 3)
        zpsm = GS_PSM_Z32 | (zpsm & 0x0Fu);
    if (psmFamily(zpsm) < 3)
        zpsm = GS_PSM_Z32;
    if (ztest >= 2u || zwrite)
        depth = getSurface(cpu, ctx.zbuf.zbp, ctx.frame.fbw, psmFamily(zpsm));
    {
        // Rows this primitive can touch, so they are loaded and coherent before it draws.
        const int ofyRows = ctx.xyoffset.ofy >> 4;
        float maxVy = -1.0e9f;
        for (uint32_t i = 0; i < std::min<uint32_t>(prim.vertexCount, 3u); ++i)
            maxVy = std::max(maxVy, prim.vertices[i].y - static_cast<float>(ofyRows));
        const int bottom = std::min<int>(ctx.scissor.y1, static_cast<int>(std::ceil(maxVy)));
        if (bottom >= 0)
        {
            useRows(color, static_cast<uint32_t>(bottom) + 1u);
            useRows(depth, static_cast<uint32_t>(bottom) + 1u);
        }
    }
    prepare(cpu, color);
    prepare(cpu, depth);

    DrawUniforms u{};
    u.surf[0] = static_cast<float>(color->width);
    u.surf[1] = static_cast<float>(color->height);
    u.surf[2] = static_cast<float>(m_scale);
    u.fb[0] = ctx.frame.psm;
    u.fb[1] = ctx.frame.fbmsk;
    u.fb[2] = ((ctx.fba & 1ull) != 0ull && ctx.frame.psm != GS_PSM_CT24) ? 1u : 0u;
    {
        static const bool s_texSmooth = []()
        {
            const char *v = std::getenv("PS2X_GPU_TEXSMOOTH");
            return !(v && v[0] == '0');
        }();
        // PS2X_GPU_TEXSHARP: "<mode> <cap>" for smoothly filtered textures (default "2 24"; mode 0 off, 1 2x2, 2 4x4;
        // cap = largest steepening in 1/8, 0 = one-pixel edge). claude_ctl/tex.txt changes it while running.
        u.fb[3] = (s_texSmooth ? 1u : 0u) | g_ps2xTexSharp.load(std::memory_order_relaxed);
    }
    u.zb[0] = zpsm;
    u.zb[1] = ctx.zbuf.zmask ? 1u : 0u;
    u.zb[2] = ztest;
    u.zb[3] = depth ? 1u : 0u;
    u.test[0] = static_cast<uint32_t>(ctx.test & 1u);
    u.test[1] = static_cast<uint32_t>((ctx.test >> 1) & 7u);
    u.test[2] = static_cast<uint32_t>((ctx.test >> 4) & 0xFFu);
    u.test[3] = static_cast<uint32_t>((ctx.test >> 12) & 3u);
    u.date[0] = static_cast<uint32_t>((ctx.test >> 14) & 1u);
    u.date[1] = static_cast<uint32_t>((ctx.test >> 15) & 1u);
    u.date[2] = state.pabe ? 1u : 0u;
    u.date[3] = state.prim.abe ? 1u : 0u;
    u.blend[0] = static_cast<uint32_t>(ctx.alpha & 3u);
    u.blend[1] = static_cast<uint32_t>((ctx.alpha >> 2) & 3u);
    u.blend[2] = static_cast<uint32_t>((ctx.alpha >> 4) & 3u);
    u.blend[3] = static_cast<uint32_t>((ctx.alpha >> 6) & 3u);
    u.misc[0] = static_cast<uint32_t>((ctx.alpha >> 32) & 0xFFu);
    u.misc[1] = state.prim.fge ? 1u : 0u;
    u.misc[2] = static_cast<uint32_t>(state.fogR) | (static_cast<uint32_t>(state.fogG) << 8) | (static_cast<uint32_t>(state.fogB) << 16);
    u.misc[3] = (sprite && state.prim.fst) ? 1u : 0u;

    GLuint decoded = 0;
    Surface *texSurface = nullptr;
    if (state.prim.tme)
    {
        const GSTex0Reg &tex = ctx.tex0;
        u.tex[0] = 1u;
        u.tex[1] = tex.tfx;
        u.tex[2] = tex.tcc;
        u.tex[3] = sprite ? 2u : (state.prim.fst ? 0u : 1u);
        u.texSize[0] = std::max<uint32_t>(state.textureWidth, 1u);
        u.texSize[1] = std::max<uint32_t>(state.textureHeight, 1u);
        u.texSize[3] = state.linearFilter ? 1u : 0u;
        u.wrap[0] = static_cast<uint32_t>(ctx.clamp & 3u);
        u.wrap[1] = static_cast<uint32_t>((ctx.clamp >> 2) & 3u);
        u.wrap[2] = static_cast<uint32_t>((ctx.clamp >> 4) & 0x3FFu) | (static_cast<uint32_t>((ctx.clamp >> 14) & 0x3FFu) << 16);
        u.wrap[3] = static_cast<uint32_t>((ctx.clamp >> 24) & 0x3FFu) | (static_cast<uint32_t>((ctx.clamp >> 34) & 0x3FFu) << 16);
        u.texa[0] = state.texa.ta0;
        u.texa[1] = state.texa.ta1;
        u.texa[2] = state.texa.aem ? 1u : 0u;
        u.texa[3] = tex.psm;
        u.texSurf[0] = static_cast<uint32_t>(m_scale);
        u.texSurf[1] = static_cast<uint32_t>(m_scaleY);
        // A texture that is exactly a surface the GPU draws is sampled from the surface itself.
        const int texFamily = psmFamily(tex.psm);
        if (texFamily >= 0 && (tex.tbp0 % 32u) == 0u)
        {
            const int families[2] = {texFamily, texFamily < 3 ? texFamily + 3 : texFamily - 3};
            for (int family : families)
            {
                Surface *s = findSurface(tex.tbp0 / 32u, std::max<uint32_t>(tex.tbw, 1u), family);
                if (s && u.texSize[0] <= s->width && u.texSize[1] <= s->height)
                {
                    texSurface = s;
                    break;
                }
            }
        }
        if (texSurface)
        {
            useRows(texSurface, u.texSize[1]);
            prepare(cpu, texSurface);
            u.texSize[2] = 1u;
        }
        else
        {
            uint32_t hdScale = 1u;
            decoded = decodedTexture(cpu, state, ztest == 1u, &hdScale);
            u.texSurf[2] = hdScale;
        }
    }

    {
        // PS2X_GPU_COPYLOG=1: each new kind of draw that reads a picture the GPU drew (a copy, a blur, a blend of
        // frames), once: where it draws and reads, the filtering, the blend and the first two corners
        static const bool s_copyLog = []() { const char *v = std::getenv("PS2X_GPU_COPYLOG"); return v && v[0] == '1'; }();
        static std::set<std::array<uint64_t, 4>> s_seen;
        {
            // and the screen offset (XYOFFSET, 1/16 pixel) each drawn surface is used with
            static std::set<std::pair<uint32_t, uint32_t>> s_ofs;
            if (s_copyLog && s_ofs.size() < 64u &&
                s_ofs.insert({ctx.frame.fbp, static_cast<uint32_t>(ctx.xyoffset.ofx) | (static_cast<uint32_t>(ctx.xyoffset.ofy) << 16)}).second)
                std::fprintf(stderr, "[copylog] offset fb=%x ofx=%d ofy=%d (1/16 px)\n", ctx.frame.fbp, ctx.xyoffset.ofx, ctx.xyoffset.ofy);
        }
        if (s_copyLog && texSurface && s_seen.size() < 200u)
        {
            const GSTex0Reg &tex = ctx.tex0;
            const std::array<uint64_t, 4> key{ctx.frame.fbp | (static_cast<uint64_t>(tex.tbp0) << 16),
                                              static_cast<uint64_t>(state.linearFilter) | (static_cast<uint64_t>(sprite) << 1) |
                                                  (static_cast<uint64_t>(state.prim.abe) << 2),
                                              ctx.alpha, static_cast<uint64_t>(prim.vertexCount > 0 ? prim.vertices[0].u : 0)};
            if (s_seen.insert(key).second)
            {
                const GSVertex &a = prim.vertices[0];
                const GSVertex &b = prim.vertices[prim.vertexCount > 1 ? 1 : 0];
                std::fprintf(stderr,
                             "[copylog] fb=%x/%u psm=%x <- tex=%x/%u psm=%x %ux%u linear=%d sprite=%d fst=%d abe=%d alpha=%llx fix=%u "
                             "v0=(%.1f,%.1f uv %u,%u) v1=(%.1f,%.1f uv %u,%u) ofs=(%d,%d) n=%u\n",
                             ctx.frame.fbp, ctx.frame.fbw, ctx.frame.psm, tex.tbp0, tex.tbw, tex.psm, state.textureWidth, state.textureHeight,
                             state.linearFilter ? 1 : 0, sprite ? 1 : 0, state.prim.fst ? 1 : 0, state.prim.abe ? 1 : 0,
                             static_cast<unsigned long long>(ctx.alpha & 0xFFull), static_cast<unsigned>((ctx.alpha >> 32) & 0xFFu),
                             a.x, a.y, a.u, a.v, b.x, b.y, b.u, b.v, ctx.xyoffset.ofx >> 4, ctx.xyoffset.ofy >> 4, prim.vertexCount);
            }
        }
    }
    int scissor[4] = {ctx.scissor.x0, ctx.scissor.y0, ctx.scissor.x1, ctx.scissor.y1};
    scissor[2] = std::min<int>(scissor[2], static_cast<int>(color->width) - 1);
    scissor[3] = std::min<int>(scissor[3], static_cast<int>(color->height) - 1);
    if (scissor[2] < scissor[0] || scissor[3] < scissor[1])
        return;

    const bool feedback = texSurface && (texSurface == color || texSurface == depth);
    const bool same = !m_batch.vertices.empty() && m_batch.color == color && m_batch.depth == depth &&
                      m_batch.decoded == decoded && m_batch.texSurface == texSurface && m_batch.mode == mode &&
                      std::memcmp(m_batch.scissor, scissor, sizeof(scissor)) == 0 &&
                      std::memcmp(&m_batch.uniforms, &u, sizeof(u)) == 0;
    if (!same || feedback || (texSurface && !m_batch.vertices.empty() && (texSurface == m_batch.color || texSurface == m_batch.depth)))
        flush();
    m_batch.color = color;
    m_batch.depth = depth;
    m_batch.decoded = decoded;
    m_batch.texSurface = texSurface;
    m_batch.mode = mode;
    std::memcpy(m_batch.scissor, scissor, sizeof(scissor));
    m_batch.uniforms = u;

    const int ofx = ctx.xyoffset.ofx >> 4;
    const int ofy = ctx.xyoffset.ofy >> 4;
    // widescreen: narrow 2D art about the screen centre (see ps2xHudScale)
    float hudK = 1.0f;
    float hudPrimW = 0.0f; // width of this 2D primitive in PS2 pixels
    float hudPrimCy = 1.0e9f; // its centre row on the 448-line picture
    float hudCx = static_cast<float>(color->width) * 0.5f;
    float hudShift = 0.0f; // health bars on a 32:9 screen: how far in from its edge
    if (ztest >= 2u)
        ++m_depthPrimsFrame;
    if (const float k = ps2xHudScale(); k < 1.0f && color->width >= 512u)
    {
        const uint32_t mask = g_ps2xHudMask.load(std::memory_order_relaxed);
        const bool noDepthTest = ztest == 1u;
        bool is2d = false;
        if (sprite)
            is2d = ((mask & 1u) != 0u && noDepthTest) || (mask & 16u) != 0u;
        else if (noDepthTest)
            is2d = (mask & 4u) != 0u || ((mask & 2u) != 0u && (!state.prim.tme || state.prim.fst));
        if (is2d)
        {
            float lo = 1.0e9f, hi = -1.0e9f, ylo = 1.0e9f, yhi = -1.0e9f;
            for (uint32_t i = 0; i < needed; ++i)
            {
                lo = std::min(lo, prim.vertices[i].x - static_cast<float>(ofx));
                hi = std::max(hi, prim.vertices[i].x - static_cast<float>(ofx));
                ylo = std::min(ylo, prim.vertices[i].y - static_cast<float>(ofy));
                yhi = std::max(yhi, prim.vertices[i].y - static_cast<float>(ofy));
            }
            const float w = static_cast<float>(color->width);
            if ((mask & 8u) != 0u || hi - lo < w * 0.95f)
            {
                hudK = k;
                hudPrimW = hi - lo;
                // rows are counted on the full 448-line picture; a half-height frame has half of them
                const float rowScale = ctx.scissor.y1 < 300 ? 0.5f : 1.0f;
                hudPrimCy = (ylo + yhi) * 0.5f / rowScale;
                // A fight keeps the upper left and right of the picture free of 2D art; a results screen over a
                // 3D backdrop fills them with text. Counted so that only the former gets its HUD pinned.
                if (state.prim.tme && (ylo + yhi) * 0.5f < 250.0f * rowScale && ((lo + hi) * 0.5f < w * 0.33f || (lo + hi) * 0.5f > w * 0.67f))
                {
                    ++m_upperSide2dFrame;
                    ++((lo + hi) * 0.5f < w * 0.33f ? m_upperLeft2dFrame : m_upperRight2dFrame);
                }
                // A box that touches the left side of the picture and ends before the middle (the song box)
                // is attached to the left screen edge as it is, and what is drawn inside its outline moves
                // with it. Longer pieces (title bars) stay centred and are carried on to the edge instead.
                // (its drop shadow starts a few pixels in; the lower half of the screen only, so titles are left alone)
                // The pause menu starts with a dark panel; everything after it belongs to the menu, not to the fight
                if (!state.prim.tme && hi - lo >= w * 0.6f && yhi - ylo >= 200.0f * rowScale)
                    m_panelDrawn = true;
                const bool box = (mask & 128u) != 0u && lo <= 16.0f && hi - lo >= 160.0f && hi < w * 0.45f && (ylo + yhi) * 0.5f >= 200.0f * rowScale;
                if (box)
                {
                    if (!m_pinValid)
                    {
                        m_pinRect[0] = lo; m_pinRect[1] = ylo; m_pinRect[2] = hi; m_pinRect[3] = yhi;
                        m_pinValid = true;
                    }
                    else
                    {
                        m_pinRect[0] = std::min(m_pinRect[0], lo); m_pinRect[1] = std::min(m_pinRect[1], ylo);
                        m_pinRect[2] = std::max(m_pinRect[2], hi); m_pinRect[3] = std::max(m_pinRect[3], yhi);
                    }
                }
                if (box || ((mask & 128u) != 0u && m_pinValid && lo >= m_pinRect[0] - 2.0f && hi <= m_pinRect[2] + 2.0f &&
                            ylo >= m_pinRect[1] - 2.0f && yhi <= m_pinRect[3] + 2.0f))
                    hudCx = 0.0f;
                else if ((mask & 32u) != 0u && m_fightHud && !m_panelDrawn &&
                         ((ylo + yhi) * 0.5f >= 280.0f * rowScale ||
                          // the third and fourth fighter's health bars are at the top, their pin and submission meters just below
                          (g_ps2xFight[6].load(std::memory_order_relaxed) > 2 && yhi <= 200.0f * rowScale)))
                {
                    const float mid = (lo + hi) * 0.5f;
                    // The ends of a 32:9 screen are too far out to read while fighting: at most as far apart as at 21:9
                    const float inset = w * 0.5f * std::max(0.0f, 1.0f - 2.4f / ps2x_aspect::view());
                    if (mid < w * 0.4f)
                    {
                        hudCx = 0.0f;
                        hudShift = inset;
                    }
                    else if (mid > w * 0.6f)
                    {
                        hudCx = w;
                        hudShift = -inset;
                    }
                }
            }
        }
    }
    auto hudX = [&](float x) { return hudK == 1.0f ? x : hudCx + hudShift + (x - hudCx) * hudK; };
    // only long pieces (bars, boxes) are carried to the edge; letters, emblems and icons near it are left alone
    // (only the title bars at the top of the picture: lower down, rows of portraits and panels end where they end)
    const bool hudEdge = hudK < 1.0f && !sprite && hudPrimW >= 160.0f && hudPrimCy < 130.0f && hudCx == static_cast<float>(color->width) * 0.5f &&
                         (g_ps2xHudMask.load(std::memory_order_relaxed) & 64u) != 0u;
    auto makeVertex = [&](const GSVertex &v, const GSVertex &colorFrom) -> Vertex
    {
        Vertex out{};
        out.x = hudX(v.x - static_cast<float>(ofx));
        out.y = v.y - static_cast<float>(ofy);
        const double z = std::clamp(v.z, 0.0, 4294967295.0);
        const double hi = std::floor(z / 65536.0);
        out.zHi = static_cast<float>(hi);
        out.zLo = static_cast<float>(z - hi * 65536.0);
        out.r = colorFrom.r;
        out.g = colorFrom.g;
        out.b = colorFrom.b;
        out.a = colorFrom.a;
        out.s = v.s;
        out.t = v.t;
        out.q = v.q;
        out.u = static_cast<float>(v.u);
        out.v = static_cast<float>(v.v);
        out.fog = v.fog;
        return out;
    };

    float minY = 0.0f, maxY = 0.0f, minX = 0.0f, maxX = 0.0f;
    if (sprite)
    {
        const GSVertex &v0 = prim.vertices[0];
        const GSVertex &v1 = prim.vertices[1];
        int x0 = static_cast<int>(v0.x) - ofx, y0 = static_cast<int>(v0.y) - ofy;
        int x1 = static_cast<int>(v1.x) - ofx, y1 = static_cast<int>(v1.y) - ofy;
        if (x0 > x1)
            std::swap(x0, x1);
        if (y0 > y1)
            std::swap(y0, y1);
        const int spanX = std::max(1, x1 - x0), spanY = std::max(1, y1 - y0);
        float u0 = 0.0f, v0f = 0.0f, u1 = 0.0f, v1f = 0.0f;
        if (state.prim.tme)
        {
            const float texW = static_cast<float>(u.texSize[0]), texH = static_cast<float>(u.texSize[1]);
            auto fabsQ = [](float q)
            { return std::fabs(q) > 1.0e-8f ? q : 1.0f; };
            if (state.prim.fst)
            {
                u0 = static_cast<float>(v0.u >> 4);
                v0f = static_cast<float>(v0.v >> 4);
                u1 = static_cast<float>(v1.u >> 4);
                v1f = static_cast<float>(v1.v >> 4);
            }
            else
            {
                u0 = v0.s / fabsQ(v0.q) * texW;
                v0f = v0.t / fabsQ(v0.q) * texH;
                u1 = v1.s / fabsQ(v1.q) * texW;
                v1f = v1.t / fabsQ(v1.q) * texH;
            }
        }
        Vertex base = makeVertex(v1, v1);
        auto corner = [&](int x, int y, float tu, float tv)
        {
            Vertex c = base;
            c.x = hudX(static_cast<float>(x));
            c.y = static_cast<float>(y);
            c.u = tu;
            c.v = tv;
            return c;
        };
        const Vertex tl = corner(x0, y0, u0, v0f), tr = corner(x0 + spanX, y0, u1, v0f);
        const Vertex bl = corner(x0, y0 + spanY, u0, v1f), br = corner(x0 + spanX, y0 + spanY, u1, v1f);
        m_batch.vertices.insert(m_batch.vertices.end(), {tl, tr, bl, tr, br, bl});
        float extMin = 1.0e9f, extMax = -1.0e9f;
        // Narrowed about the centre, a bar that ran off the side of the 4:3 picture would end in mid-air.
        // Its outermost texel column is drawn on to where that edge is now, so it reaches the screen edge.
        if (hudK < 1.0f && hudPrimW >= 160.0f && hudPrimCy < 130.0f && hudCx == static_cast<float>(color->width) * 0.5f &&
            (g_ps2xHudMask.load(std::memory_order_relaxed) & 64u) != 0u)
        {
            const float w = static_cast<float>(color->width);
            const float uStep = (u1 >= u0) ? 0.5f : -0.5f;
            if (static_cast<float>(x0) <= 4.0f)
            {
                Vertex a = tl, b = bl, c = tl, d = bl;
                a.x = b.x = static_cast<float>(x0) * hudK;
                extMin = a.x;
                a.u = b.u = c.u = d.u = u0 + uStep;
                m_batch.vertices.insert(m_batch.vertices.end(), {a, c, b, c, d, b});
            }
            if (static_cast<float>(x0 + spanX) >= w - 26.0f)
            {
                Vertex a = tr, b = br, c = tr, d = br;
                c.x = d.x = w - (w - static_cast<float>(x0 + spanX)) * hudK;
                extMax = c.x;
                a.u = b.u = c.u = d.u = u1 - uStep;
                m_batch.vertices.insert(m_batch.vertices.end(), {a, c, b, c, d, b});
            }
        }
        minY = static_cast<float>(y0);
        maxY = static_cast<float>(y0 + spanY);
        minX = std::min(hudX(static_cast<float>(x0)), extMin);
        maxX = std::max(hudX(static_cast<float>(x0 + spanX)), extMax);
    }
    else
    {
        const uint32_t count = needed;
        const GSVertex &last = prim.vertices[count - 1u];
        minY = 1.0e9f;
        maxY = -1.0e9f;
        minX = 1.0e9f;
        maxX = -1.0e9f;
        for (uint32_t i = 0; i < count; ++i)
        {
            const Vertex v = makeVertex(prim.vertices[i], state.prim.iip ? prim.vertices[i] : last);
            m_batch.vertices.push_back(v);
            minY = std::min(minY, v.y);
            maxY = std::max(maxY, v.y);
            minX = std::min(minX, v.x);
            maxX = std::max(maxX, v.x);
        }
        // Centred 2D art made of triangles: where two corners of a long piece sit on the side of the 4:3
        // picture, that edge is drawn on to where the side is now (its edge texels repeated), so bars that ran
        // off the picture reach the screen edge without stretching anything. A title or emblem whose quad
        // starts at the edge has transparent texels there, so nothing visible is added for it.
        if (hudEdge && count == 3u)
        {
            const float w = static_cast<float>(color->width);
            const size_t base = m_batch.vertices.size() - 3u;
            for (int side = 0; side < 2; ++side)
            {
                int idx[3], n = 0;
                for (uint32_t i = 0; i < 3u; ++i)
                {
                    const float px = prim.vertices[i].x - static_cast<float>(ofx);
                    if (side == 0 ? px <= 4.0f : px >= w - 26.0f)
                        idx[n++] = static_cast<int>(i);
                }
                if (n != 2)
                    continue;
                const Vertex a = m_batch.vertices[base + idx[0]], b = m_batch.vertices[base + idx[1]];
                Vertex a2 = a, b2 = b;
                const float pa = prim.vertices[idx[0]].x - static_cast<float>(ofx), pb = prim.vertices[idx[1]].x - static_cast<float>(ofx);
                a2.x = side == 0 ? pa * hudK : w - (w - pa) * hudK;
                b2.x = side == 0 ? pb * hudK : w - (w - pb) * hudK;
                m_batch.vertices.insert(m_batch.vertices.end(), {a, a2, b, a2, b2, b});
                minX = std::min(minX, std::min(a2.x, b2.x));
                maxX = std::max(maxX, std::max(a2.x, b2.x));
            }
        }
    }
    m_batch.minY = std::min(m_batch.minY, std::max(scissor[1], static_cast<int>(std::floor(minY))));
    m_batch.maxY = std::max(m_batch.maxY, std::min(scissor[3], static_cast<int>(std::ceil(maxY))));
    m_batch.minX = std::min(m_batch.minX, std::max(scissor[0], static_cast<int>(std::floor(minX))));
    m_batch.maxX = std::max(m_batch.maxX, std::min(scissor[2], static_cast<int>(std::ceil(maxX))));
    ++m_prims;
    if (feedback)
        flush();
}

void GSGpuRendererImpl::flush()
{
    Batch &b = m_batch;
    if (b.vertices.empty())
        return;
    Surface &color = *b.color;
    color.cpuImage = false;
    glBindFramebuffer(GL_FRAMEBUFFER, m_emptyFbo);
    glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_WIDTH, static_cast<GLint>(color.width * m_scale));
    glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_HEIGHT, static_cast<GLint>(color.height * m_scaleY));
    glViewport(0, 0, static_cast<GLsizei>(color.width * m_scale), static_cast<GLsizei>(color.height * m_scaleY));
    glEnable(GL_SCISSOR_TEST);
    glScissor(b.scissor[0] * m_scale, b.scissor[1] * m_scaleY, (b.scissor[2] - b.scissor[0] + 1) * m_scale,
              (b.scissor[3] - b.scissor[1] + 1) * m_scaleY);
    glUseProgram(m_drawProgram);
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, m_drawUbo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(DrawUniforms), &b.uniforms);
    glBindImageTexture(0, color.texture, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
    glBindImageTexture(1, b.depth ? b.depth->texture : m_dummyImage, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
    glBindImageTexture(2, b.texSurface ? b.texSurface->texture : m_dummyImage, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, b.decoded ? b.decoded : m_dummyTexture);
    glBindVertexArray(m_vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(b.vertices.size() * sizeof(Vertex)), b.vertices.data(), GL_STREAM_DRAW);
    if (b.mode == GL_LINES)
        glLineWidth(static_cast<float>(m_scale));
    glDrawArrays(b.mode, 0, static_cast<GLsizei>(b.vertices.size()));
    glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    glBindVertexArray(0);
    glDisable(GL_SCISSOR_TEST);
    ++m_draws;

    // Textures decoded from these pages are out of date now.
    if (b.maxY >= b.minY && b.maxX >= b.minX)
    {
        const uint32_t y0 = static_cast<uint32_t>(std::max(0, b.minY));
        const uint32_t y1 = static_cast<uint32_t>(std::max(0, b.maxY));
        // Only the pages the batch's bounding box touches: palettes and other data often sit in
        // undrawn columns next to a framebuffer, and must not look GPU-owned.
        const uint32_t x0 = static_cast<uint32_t>(std::max(0, b.minX));
        const uint32_t x1 = static_cast<uint32_t>(std::max(0, b.maxX));
        forEachPage(color.page * 32u, color.fbw, familyPsm(color.family), x0, y0, x1, y1, [&](uint32_t page)
                    {
                        ++m_pageGen[page];
                        setOwner(page, &color); });
        if (b.depth && !b.uniforms.zb[1])
            forEachPage(b.depth->page * 32u, b.depth->fbw, familyPsm(b.depth->family), x0, y0, x1, y1,
                        [&](uint32_t page)
                        {
                            ++m_pageGen[page];
                            setOwner(page, b.depth); });
        // Whoever drew last is current, and no surface has to reload pages it just drew itself.
        color.ownerEpochSeen = m_ownerEpoch;
        (void)y1;
    }
    b.vertices.clear();
    b.minY = INT32_MAX;
    b.maxY = -1;
    b.minX = INT32_MAX;
    b.maxX = -1;
}

void GSGpuRendererImpl::present(GSCpuBackend &cpu, const GSPresentationRequest &request)
{
    const uint64_t pmode = request.pmode;
    {
        // for the slowdown notes: a different buffer on screen is a new picture (see [flips] below)
        static uint64_t s_shown = ~0ull;
        const uint64_t fb = (request.dispfb1 & 0x1FFull) | ((request.dispfb2 & 0x1FFull) << 16);
        ps2xSlowPicture(fb != s_shown);
        s_shown = fb;
    }
    static const bool s_traceDisplay = std::getenv("PS2X_GPU_TRACE") != nullptr;
    if (s_traceDisplay && m_seenDisplays.size() < 200u)
    {
        // Every new display setup once: pmode, both DISPFB and DISPLAY registers (double-buffer flips of the
        // same setup show up as two entries).
        const std::array<uint64_t, 5> key{pmode & 0xFFFFull, request.dispfb1, request.dispfb2, request.display1, request.display2};
        if (std::find(m_seenDisplays.begin(), m_seenDisplays.end(), key) == m_seenDisplays.end())
        {
            m_seenDisplays.push_back(key);
            std::fprintf(stderr, "[gpu] display #%zu at capture %llu: pmode=%llx dispfb1=%llx display1=%llx dispfb2=%llx display2=%llx smode2=%llx\n",
                         m_seenDisplays.size(), static_cast<unsigned long long>(m_captures), static_cast<unsigned long long>(key[0]),
                         static_cast<unsigned long long>(request.dispfb1), static_cast<unsigned long long>(request.display1),
                         static_cast<unsigned long long>(request.dispfb2), static_cast<unsigned long long>(request.display2),
                         static_cast<unsigned long long>(request.smode2));
        }
    }
    // PS2X_PERF_LOG: how often the game itself finishes a new picture. A present that shows a different
    // buffer (or, for a single-buffered game, follows new draws) is a new game frame; at 60 vsyncs a game
    // running at 30 shows 30 here, and an uneven mix (some 60, some 30) is the stutter players notice.
    {
        static const bool s_flipLog = std::getenv("PS2X_PERF_LOG") != nullptr;
        if (s_flipLog)
        {
            static uint64_t s_lastFb = ~0ull, s_lastDraws = 0;
            static int s_presents = 0, s_flips = 0, s_newDraws = 0, s_repeatRun = 0, s_longestRepeat = 0, s_repeats2 = 0;
            static auto s_t0 = std::chrono::steady_clock::now();
            const uint64_t fb = (request.dispfb1 & 0x1FFull) | ((request.dispfb2 & 0x1FFull) << 16);
            ++s_presents;
            const bool flipped = fb != s_lastFb, drew = m_draws != s_lastDraws;
            if (flipped)
                ++s_flips;
            if (drew)
                ++s_newDraws;
            if (flipped)
            {
                if (s_repeatRun >= 2)
                    ++s_repeats2;
                s_longestRepeat = std::max(s_longestRepeat, s_repeatRun);
                s_repeatRun = 0;
            }
            else
                ++s_repeatRun;
            s_lastFb = fb;
            s_lastDraws = m_draws;
            const auto now = std::chrono::steady_clock::now();
            if (std::chrono::duration<double>(now - s_t0).count() >= 1.0)
            {
                std::fprintf(stderr, "[flips] presents=%d buffer_flips=%d with_new_draws=%d held_2+=%d longest_hold=%d\n", s_presents,
                             s_flips, s_newDraws, s_repeats2, s_longestRepeat);
                s_presents = s_flips = s_newDraws = s_repeats2 = s_longestRepeat = 0;
                s_t0 = now;
            }
        }
    }
    const bool en1 = (pmode & 1ull) != 0ull, en2 = (pmode & 2ull) != 0ull;
    struct Circuit
    {
        bool valid = false;
        uint32_t fbp = 0, fbw = 0, psm = 0, ox = 0, oy = 0, width = 0, height = 0;
        Surface *surface = nullptr;
    } c[2];
    const uint64_t dispfb[2] = {request.dispfb1, request.dispfb2};
    const uint64_t display[2] = {request.display1, request.display2};
    const bool enabled[2] = {en1, en2};
    for (int i = 0; i < 2; ++i)
    {
        Circuit &k = c[i];
        k.fbp = static_cast<uint32_t>(dispfb[i] & 0x1FFu);
        k.fbw = static_cast<uint32_t>((dispfb[i] >> 9) & 0x3Fu);
        k.psm = static_cast<uint32_t>((dispfb[i] >> 15) & 0x1Fu);
        k.ox = static_cast<uint32_t>((dispfb[i] >> 32) & 0x7FFu);
        k.oy = static_cast<uint32_t>((dispfb[i] >> 43) & 0x7FFu);
        const uint32_t dw = static_cast<uint32_t>((display[i] >> 32) & 0x0FFFu);
        const uint32_t dh = static_cast<uint32_t>((display[i] >> 44) & 0x07FFu);
        const uint32_t magh = static_cast<uint32_t>((display[i] >> 23) & 0x0Fu);
        k.width = (dw + 1u) / (magh + 1u);
        k.height = dh + 1u;
        if (k.width < 64u || k.height < 64u)
        {
            k.width = 640u;
            k.height = 448u;
        }
        k.width = std::min<uint32_t>(k.width, 640u);
        k.height = std::min<uint32_t>(k.height, 512u);
        // A 512-line display area (the game's movie mode) is overscan on an NTSC set: the picture is the top
        // 448 lines, and the rest is never drawn to. Show what a TV showed.
        if (k.height > 480u)
            k.height = 448u;
        const bool setup = k.fbw != 0u || dw != 0u || dh != 0u || magh != 0u;
        const int family = psmFamily(k.psm);
        k.valid = enabled[i] && setup && family >= 0 && family <= 2;
        if (k.valid)
            k.surface = getSurface(cpu, k.fbp, k.fbw, family);
    }
    if (!c[0].valid && !c[1].valid)
    {
        ++m_noDisplay;
        return;
    }

    // Half-height double-buffered frames are line-doubled, as the CPU path does (PS2X_FIELD_DISPLAY).
    static const int s_fieldDisplay = []()
    {
        const char *v = std::getenv("PS2X_FIELD_DISPLAY");
        return (v && v[0] != '\0') ? std::atoi(v) : 0;
    }();
    const Circuit &shown = c[0].valid ? c[0] : c[1];
    bool lineDouble = false;
    if (s_fieldDisplay > 0 && (request.smode2 & 1ull) != 0ull)
    {
        lineDouble = true;
        if (s_fieldDisplay == 1)
        {
            static uint32_t s_current = 0xFFFFFFFFu, s_other = 0xFFFFFFFFu;
            if (shown.fbp != s_current)
            {
                s_other = s_current;
                s_current = shown.fbp;
            }
            if (s_other == 0xFFFFFFFFu)
            {
                lineDouble = false;
            }
            else
            {
                const uint32_t fbw = std::max<uint32_t>(c[0].fbw, 1u);
                const uint32_t delta = shown.fbp > s_other ? shown.fbp - s_other : s_other - shown.fbp;
                const uint64_t linesApart = static_cast<uint64_t>(delta) * 2048u / (static_cast<uint64_t>(fbw) * 64u);
                if (linesApart * 4u >= static_cast<uint64_t>(shown.height) * 3u)
                    lineDouble = false;
            }
        }
    }

    // Only the rows the display reads: a line-doubled display shows a half-height buffer, and counting
    // the full display height made both framebuffers look as if they overlapped the next buffer and the
    // depth buffer, which forced write-backs every frame.
    for (Circuit &k : c)
    {
        if (!k.valid)
            continue;
        const uint32_t rows = lineDouble ? (k.height + 1u) / 2u : k.height;
        useRows(k.surface, k.oy + rows);
        prepare(cpu, k.surface);
    }

    const uint32_t width = (c[0].valid && c[1].valid) ? std::max(c[0].width, c[1].width) : shown.width;
    const uint32_t height = (c[0].valid && c[1].valid) ? std::max(c[0].height, c[1].height) : shown.height;
    // The main thread tells how large the picture is on screen (PS2X_GPU_EXACT=0: old fixed-size output).
    static const bool s_exactOff = []() { const char *v = std::getenv("PS2X_GPU_EXACT"); return v && v[0] == '0'; }();
    const uint32_t outSize = s_exactOff ? 0u : g_ps2xOutSize.load(std::memory_order_relaxed);
    const int outW = static_cast<int>(outSize & 0xFFFFu), outH = static_cast<int>(outSize >> 16);
    const bool exact = outW >= 64 && outH >= 64;
    const int texW = exact ? outW : static_cast<int>(width) * m_scale;
    const int texH = exact ? outH : static_cast<int>(height) * m_scale;
    // Movies and stills are finished 4:3 pictures: on an ultrawide screen they are shown as wide as at 16:9, between
    // black bars, instead of stretched all the way.
    int picX = 0, picW = texW;
    if (exact && (ps2xMovieActive() || (shown.surface && shown.surface->cpuImage)))
        if (const float wide = static_cast<float>(outW) / static_cast<float>(outH) * 9.0f / 16.0f; wide > 1.01f)
        {
            picW = static_cast<int>(static_cast<float>(texW) / wide + 0.5f);
            picX = (texW - picW) / 2;
        }

    int slotIndex = 0;
    {
        std::lock_guard<std::mutex> lock(g_presentMutex);
        for (int i = 0; i < kPresentSlots; ++i)
            if (i != g_published && i != g_inUse)
            {
                slotIndex = i;
                break;
            }
    }
    PresentSlot &slot = g_slots[slotIndex];
    if (slot.fence)
    {
        glDeleteSync(slot.fence);
        slot.fence = nullptr;
    }
    if (!slot.texture || slot.width != texW || slot.height != texH)
    {
        if (slot.texture)
            glDeleteTextures(1, &slot.texture);
        glGenTextures(1, &slot.texture);
        glBindTexture(GL_TEXTURE_2D, slot.texture);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, texW, texH);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);
        slot.width = texW;
        slot.height = texH;
    }
    slot.scale = m_scale;
    slot.psWidth = static_cast<int>(width);
    slot.psHeight = static_cast<int>(height);
    slot.exact = exact;

    PresentUniforms pu{};
    for (int i = 0; i < 2; ++i)
    {
        uint32_t *a = i == 0 ? pu.c1 : pu.c2;
        uint32_t *b = i == 0 ? pu.c1b : pu.c2b;
        a[0] = c[i].valid ? 1u : 0u;
        a[1] = c[i].psm;
        a[2] = c[i].ox;
        a[3] = c[i].oy;
        b[0] = c[i].width;
        b[1] = c[i].height;
    }
    pu.pm[0] = static_cast<uint32_t>((pmode >> 5) & 1ull);
    pu.pm[1] = static_cast<uint32_t>((pmode >> 6) & 1ull);
    pu.pm[2] = static_cast<uint32_t>((pmode >> 7) & 1ull);
    pu.pm[3] = static_cast<uint32_t>((pmode >> 8) & 0xFFull);
    pu.misc[0] = static_cast<uint32_t>(request.bgcolor & 0xFFFFFFull);
    pu.misc[1] = static_cast<uint32_t>(m_scale | (m_scaleY << 8) | (picX << 16));
    pu.misc[2] = lineDouble ? 1u : 0u;
    pu.outp[0] = exact ? static_cast<uint32_t>(picW) : 0u;
    pu.outp[1] = static_cast<uint32_t>(outH);
    pu.outp[2] = width * static_cast<uint32_t>(m_scale);
    pu.outp[3] = lineDouble ? (height * static_cast<uint32_t>(m_scaleY)) / 2u : height * static_cast<uint32_t>(m_scaleY);
    ps2xHudPoll();
    // Pinned from the first fight frame (a 3D scene with the upper sides of the picture free of 2D art) until the
    // 3D scene goes away, so a pause menu drawn over the fight does not make the HUD jump. A results screen
    // starts with its upper sides full of text and never becomes pinned.
    // The results screen after a fight keeps a 3D fighter behind it, so the 3D scene never goes away: it is told
    // apart by 2D art on BOTH upper sides (its title and the fighter's name plate) for half a second. A fight
    // shows a combo message on one side at a time, and only for a moment. The pause menu and four fighters' health
    // bars fill both sides too, so the fight must also be over.
    if (g_ps2xFight[4].load(std::memory_order_relaxed) != 0 && m_upperLeft2dFrame >= 4u && m_upperRight2dFrame >= 4u)
        ++m_resultsFrames;
    else
        m_resultsFrames = 0u;
    if (m_depthPrimsFrame <= 200u)
        m_fightHud = false;
    else if (m_resultsFrames >= 30u)
    {
        if (m_fightHud)
            std::fprintf(stderr, "[hud] 2D art on both upper sides: a results screen, HUD pieces no longer pinned to the edges\n");
        m_fightHud = false;
    }
    else if (m_upperSide2dFrame <= 10u)
        m_fightHud = true;
    g_ps2xInFight.store(m_fightHud, std::memory_order_relaxed);
    m_depthPrimsFrame = 0u;
    m_upperSide2dFrame = 0u;
    m_upperLeft2dFrame = m_upperRight2dFrame = 0u;
    m_pinValid = false;
    m_panelDrawn = false;
    {
        // PS2X_GPU_VIDEOFILTER: 0 off, otherwise sharpening strength in 1/16 (default 8)
        static const uint32_t s_strength = []()
        {
            const char *v = std::getenv("PS2X_GPU_VIDEOFILTER");
            return (v && v[0] != '\0') ? static_cast<uint32_t>(std::clamp(std::atoi(v), 0, 64)) : 8u;
        }();
        uint32_t bits = 0u;
        if (s_strength != 0u || std::getenv("PS2X_GPU_VIDEOFILTER") == nullptr)
            for (int i = 0; i < 2; ++i)
                if (c[i].valid && c[i].surface && c[i].surface->cpuImage)
                    bits |= 1u << i;
        pu.misc[3] = bits | (s_strength << 8);
    }

    if (picX > 0)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_presentFbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot.texture, 0);
        const GLfloat black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        glDisable(GL_SCISSOR_TEST);
        glClearBufferfv(GL_COLOR, 0, black);
    }
    // A re-made movie frame (movies_hd) replaces the copied-in movie picture.
    bool hdShown = false;
    if (shown.surface && shown.surface->cpuImage && shown.surface->movieFrame >= 0 && ps2xMovieActive())
    {
        const uint8_t *rgba = nullptr;
        int hw = 0, hh = 0;
        uint64_t serial = 0;
        if (ps2xMovieHdFrame(shown.surface->movieFrame, &rgba, &hw, &hh, &serial))
        {
            if (!m_hdTexture || hw != m_hdW || hh != m_hdH)
            {
                if (m_hdTexture)
                    glDeleteTextures(1, &m_hdTexture);
                if (!m_hdFbo)
                    glGenFramebuffers(1, &m_hdFbo);
                glGenTextures(1, &m_hdTexture);
                glBindTexture(GL_TEXTURE_2D, m_hdTexture);
                glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, hw, hh);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glBindTexture(GL_TEXTURE_2D, 0);
                m_hdW = hw;
                m_hdH = hh;
                m_hdSerial = ~0ull;
            }
            if (serial != m_hdSerial)
            {
                glBindTexture(GL_TEXTURE_2D, m_hdTexture);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, hw, hh, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
                glBindTexture(GL_TEXTURE_2D, 0);
                m_hdSerial = serial;
            }
            glBindFramebuffer(GL_READ_FRAMEBUFFER, m_hdFbo);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_hdTexture, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_presentFbo);
            glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot.texture, 0);
            glDisable(GL_SCISSOR_TEST);
            glBlitFramebuffer(0, 0, hw, hh, picX, 0, picX + picW, texH, GL_COLOR_BUFFER_BIT, GL_LINEAR);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            hdShown = true;
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, m_presentFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, slot.texture, 0);
    glViewport(picX, 0, picW, texH);
    glUseProgram(m_presentProgram);
    glBindBufferBase(GL_UNIFORM_BUFFER, 1, m_presentUbo);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(PresentUniforms), &pu);
    glBindImageTexture(0, c[0].surface ? c[0].surface->texture : m_dummyImage, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindImageTexture(1, c[1].surface ? c[1].surface->texture : m_dummyImage, 0, GL_FALSE, 0, GL_READ_ONLY, GL_R32UI);
    glBindVertexArray(m_presentVao);
    if (!hdShown)
        glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    {
        static const int s_maxQueue = []
        {
            const char *v = std::getenv("PS2X_GPU_MAXQUEUE");
            return (v && v[0] != '\0') ? std::clamp(std::atoi(v), 0, 8) : 2;
        }();
        if (s_maxQueue > 0)
        {
            m_frameFences.push_back(glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0));
            while (static_cast<int>(m_frameFences.size()) > s_maxQueue)
            {
                GLsync oldest = m_frameFences.front();
                m_frameFences.pop_front();
                if (glClientWaitSync(oldest, 0, 0) == GL_TIMEOUT_EXPIRED)
                {
                    const auto t0 = std::chrono::steady_clock::now();
                    glClientWaitSync(oldest, GL_SYNC_FLUSH_COMMANDS_BIT, 250000000ull); // at most 250 ms
                    const auto waited = std::chrono::steady_clock::now() - t0;
                    m_queueWaitMs += std::chrono::duration<double, std::milli>(waited).count();
                    g_ps2xCardWaitNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(waited).count()), std::memory_order_relaxed);
                    ++m_queueWaits;
                }
                glDeleteSync(oldest);
            }
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_presentMutex);
        slot.fence = fence;
        g_published = slotIndex;
    }

    gpuTimingFrame();
    ++m_frames;
}

void GSGpuRendererImpl::gpuTimingFrame()
{
    static const bool s_on = [] { const char *v = std::getenv("PS2X_GPU_TIMING"); return v && v[0] == '1'; }();
    if (!s_on)
        return;
    if (m_timeQueries[0] == 0)
    {
        glGenQueries(static_cast<GLsizei>(m_timeQueries.size()), m_timeQueries.data());
        m_timeReport = std::chrono::steady_clock::now();
    }
    // collect every finished measurement (never wait for one)
    for (size_t i = 0; i < m_timeQueries.size(); ++i)
    {
        if (!m_timePending[i])
            continue;
        GLint ready = 0;
        glGetQueryObjectiv(m_timeQueries[i], GL_QUERY_RESULT_AVAILABLE, &ready);
        if (!ready)
            continue;
        GLuint64 ns = 0;
        glGetQueryObjectui64v(m_timeQueries[i], GL_QUERY_RESULT, &ns);
        m_timePending[i] = false;
        const double ms = static_cast<double>(ns) / 1e6;
        m_timeSum += ms;
        m_timeMax = std::max(m_timeMax, ms);
        ++m_timeCount;
        if (ms > 16.6)
            ++m_timeOver;
    }
    // close this frame's measurement and open the next one, if a query object is free
    if (m_timeActive)
    {
        glEndQuery(GL_TIME_ELAPSED);
        m_timePending[m_timeNext] = true;
        m_timeNext = (m_timeNext + 1u) % static_cast<unsigned>(m_timeQueries.size());
        m_timeActive = false;
    }
    if (!m_timePending[m_timeNext])
    {
        glBeginQuery(GL_TIME_ELAPSED, m_timeQueries[m_timeNext]);
        m_timeActive = true;
    }
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - m_timeReport).count() >= 1.0)
    {
        m_timeReport = now;
        // NVIDIA's GL_NVX_gpu_memory_info: free graphics memory and how much the driver has had to move out
        static const bool s_nvx = []
        {
            GLint n = 0;
            glGetIntegerv(GL_NUM_EXTENSIONS, &n);
            for (GLint i = 0; i < n; ++i)
                if (const char *e = reinterpret_cast<const char *>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i))))
                    if (std::strcmp(e, "GL_NVX_gpu_memory_info") == 0)
                        return true;
            return false;
        }();
        GLint freeKb = -1, evictions = -1, evictedKb = -1;
        if (s_nvx)
        {
            glGetIntegerv(0x9049, &freeKb);    // GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
            glGetIntegerv(0x904A, &evictions); // GPU_MEMORY_INFO_EVICTION_COUNT_NVX
            glGetIntegerv(0x904B, &evictedKb); // GPU_MEMORY_INFO_EVICTED_MEMORY_NVX
        }
        if (m_timeCount > 0)
            std::fprintf(stderr, "[gputime] frames=%u avg=%.2fms max=%.2fms over16.6ms=%u scale=%d ymul=%d vram_free=%dMB evictions=%d evicted=%dMB textures=%zu queue_waits=%llu queue_wait_ms=%.1f\n",
                         m_timeCount, m_timeSum / m_timeCount, m_timeMax, m_timeOver, static_cast<int>(m_scale), m_scaleY / std::max(m_scale, 1),
                         freeKb / 1024, evictions, evictedKb / 1024, m_textures.size(), static_cast<unsigned long long>(m_queueWaits), m_queueWaitMs);
        m_queueWaits = 0;
        m_queueWaitMs = 0.0;
        m_timeSum = m_timeMax = 0.0;
        m_timeCount = m_timeOver = 0;
    }
}

void GSGpuRendererImpl::traceCapture()
{
    ++m_captures;
    static const bool s_trace = std::getenv("PS2X_GPU_TRACE") != nullptr;
    if (s_trace && (m_captures % 300u) == 0u)
        std::fprintf(stderr, "[gpu] captures=%llu shown=%llu no_display=%llu draws=%llu prims=%llu surfaces=%zu textures=%zu readbacks=%llu gpu_copies=%llu\n",
                     static_cast<unsigned long long>(m_captures), static_cast<unsigned long long>(m_frames),
                     static_cast<unsigned long long>(m_noDisplay), static_cast<unsigned long long>(m_draws),
                     static_cast<unsigned long long>(m_prims), m_surfaces.size(), m_textures.size(),
                     static_cast<unsigned long long>(m_readbacks), static_cast<unsigned long long>(m_gpuCopies));
    if (s_trace && (m_captures % 300u) == 0u && !m_readbackStats.empty())
    {
        for (const auto &e : m_readbackStats)
            std::fprintf(stderr, "[gpu]   readback %s: %llu times, %llu rows, %.1f ms\n", e.first.c_str(),
                         static_cast<unsigned long long>(e.second.first), static_cast<unsigned long long>(e.second.second),
                         m_readbackMs[e.first]);
        m_readbackStats.clear();
        m_readbackMs.clear();
        int shown = 0;
        for (const auto &e : m_clutLoads)
            if (shown++ < 12)
                std::fprintf(stderr, "[gpu]   %s: %llu times\n", e.first.c_str(), static_cast<unsigned long long>(e.second));
        m_clutLoads.clear();
    }
}

void GSGpuRendererImpl::beforeCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command)
{
    // The CPU backend is about to read or partly write local memory: pages the GPU drew must be written
    // back first.
    if (!m_authoritative)
        return;
    using Kind = GSCpuBackend::Command::Kind;
    struct ReasonScope
    {
        const char *&slot;
        ~ReasonScope() { slot = "other"; }
    } scope{m_readbackReason};
    switch (command.kind)
    {
    case Kind::BeginTransfer:
    {
        flush();
        const GSTransferCommand &t = command.transfer;
        m_readbackReason = t.direction == 0u ? "upload" : (t.direction == 1u ? "download" : "copy");
        const uint32_t w = std::max<uint32_t>(t.trxreg.rrw, 1u), h = std::max<uint32_t>(t.trxreg.rrh, 1u);
        if (t.direction == 1u || t.direction == 2u)
            syncVram(cpu, t.bitbltbuf.sbp, t.bitbltbuf.sbw, t.bitbltbuf.spsm, t.trxpos.ssax, t.trxpos.ssay,
                     t.trxpos.ssax + w - 1u, t.trxpos.ssay + h - 1u);
        if (t.direction == 0u || t.direction == 2u)
            syncVram(cpu, t.bitbltbuf.dbp, t.bitbltbuf.dbw, t.bitbltbuf.dpsm, t.trxpos.dsax, t.trxpos.dsay,
                     t.trxpos.dsax + w - 1u, t.trxpos.dsay + h - 1u);
        break;
    }
    case Kind::LoadClut:
        // The GS loads a palette only for an indexed texture (PSMT8/8H/4/4HL/4HH) with CLD 1-5, as the CPU backend
        // checks before reading local memory; TEX0 writes for other textures with CLD set need no sync.
        // PS2X_GPU_CLUTMODE (tests): 1 = sync the old 256 x 16 box, 2 = also for every CLD and format.
    {
        static const int s_clutMode = std::getenv("PS2X_GPU_CLUTMODE") ? std::atoi(std::getenv("PS2X_GPU_CLUTMODE")) : 0;
        if (s_gpuTraceOn() && command.tex0.cld != 0u)
        {
            char key[96];
            std::snprintf(key, sizeof(key), "cbp=%x psm=%x cpsm=%x csm=%u cld=%u owner0=%d owner511=%d", command.tex0.cbp,
                          command.tex0.psm, command.tex0.cpsm, command.tex0.csm, command.tex0.cld, m_pageOwner[0] != nullptr,
                          m_pageOwner[511] != nullptr);
            ++m_clutLoads[std::string("clut load ") + key];
        }
        const bool indexedPsm = command.tex0.psm == 0x13u || command.tex0.psm == 0x1Bu || command.tex0.psm == 0x14u ||
                                command.tex0.psm == 0x24u || command.tex0.psm == 0x2Cu;
        if (command.tex0.cld != 0u && (s_clutMode == 2 || (command.tex0.cld <= 5u && indexedPsm)))
        {
            const bool csm1 = command.tex0.csm != 0u;
            const uint32_t bw = csm1 ? std::max<uint32_t>(command.texclut.cbw, 1u) : 1u;
            const uint32_t x0 = csm1 ? static_cast<uint32_t>(command.texclut.cou) << 4u : 0u;
            const uint32_t y0 = csm1 ? command.texclut.cov : 0u;
            flush();
            m_readbackReason = "clut";
            if (s_gpuTraceOn())
            {
                char detail[64];
                std::snprintf(detail, sizeof(detail), " cbp=%x cpsm=%x csm=%u psm=%x", command.tex0.cbp, command.tex0.cpsm, command.tex0.csm, command.tex0.psm);
                m_readbackDetail = detail;
            }
            const bool fourBit = command.tex0.psm == 0x14u || command.tex0.psm == 0x24u || command.tex0.psm == 0x2Cu;
            if (s_clutMode != 0)
                syncVram(cpu, command.tex0.cbp, bw, command.tex0.cpsm, x0, y0, x0 + 255u, y0 + 15u);
            else if (!csm1)
            {
                // CSM1: the palette is whole blocks from CBP on (64 to 1024 bytes, wrapping at the end of local
                // memory). Only those blocks' pages: a box from a CBP that is not page aligned also took in the next
                // page, which for CBP 0x3fff (Da Bridge) was page 0, the frame buffer, synced every frame.
                const uint32_t bytes = (fourBit ? 16u : 256u) * (command.tex0.cpsm == 0u || command.tex0.cpsm == 1u ? 4u : 2u);
                const uint32_t blocks = (bytes + 255u) / 256u;
                std::vector<uint16_t> pages;
                for (uint32_t i = 0; i < blocks; ++i)
                {
                    const uint32_t page = ((command.tex0.cbp + i) & 0x3FFFu) / 32u;
                    if (m_pageOwner[page] && (pages.empty() || pages.back() != page))
                        pages.push_back(static_cast<uint16_t>(page));
                }
                if (m_authoritative && !pages.empty())
                    syncPages(cpu, pages);
            }
            else // CSM2: one row of 256 16-bit entries at (COU * 16, COV), CBW wide
                syncVram(cpu, command.tex0.cbp, bw, command.tex0.cpsm, x0, y0, x0 + 255u, y0);
            m_readbackDetail.clear();
        }
        break;
    }
    case Kind::ClearFramebuffer:
    {
        flush();
        m_readbackReason = "clear";
        const GSContext &ctx = command.context;
        syncVram(cpu, ctx.frame.fbp * 32u, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.x0, ctx.scissor.y0,
                 std::max<uint32_t>(ctx.scissor.x0, ctx.scissor.x1), std::max<uint32_t>(ctx.scissor.y0, ctx.scissor.y1));
        break;
    }
    case Kind::WriteVram:
        flush();
        m_readbackReason = "writevram";
        syncVram(cpu, command.args[1], command.args[2], command.args[0], command.args[3], command.args[4], command.args[3],
                 command.args[4]);
        break;
    default:
        break;
    }
}

void GSGpuRendererImpl::onCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command)
{
    using Kind = GSCpuBackend::Command::Kind;
    switch (command.kind)
    {
    case Kind::Submit:
        submit(cpu, command.batch);
        break;
    case Kind::BeginTransfer:
    {
        applyPending(cpu);
        flush();
        const GSTransferCommand &t = command.transfer;
        if (t.direction == 0u || t.direction == 2u)
        {
            const uint32_t w = std::max<uint32_t>(t.trxreg.rrw, 1u), h = std::max<uint32_t>(t.trxreg.rrh, 1u);
            m_pending.push_back({t.bitbltbuf.dbp, t.bitbltbuf.dbw, t.bitbltbuf.dpsm, t.trxpos.dsax, t.trxpos.dsay,
                                 t.trxpos.dsax + w - 1u, t.trxpos.dsay + h - 1u});
        }
        break;
    }
    case Kind::ClearFramebuffer:
    {
        flush();
        const GSContext &ctx = command.context;
        m_pending.push_back({ctx.frame.fbp * 32u, ctx.frame.fbw, ctx.frame.psm, ctx.scissor.x0, ctx.scissor.y0,
                             std::max<uint32_t>(ctx.scissor.x0, ctx.scissor.x1), std::max<uint32_t>(ctx.scissor.y0, ctx.scissor.y1)});
        break;
    }
    case Kind::WriteVram:
        flush();
        m_pending.push_back({command.args[1], command.args[2], command.args[0], command.args[3], command.args[4],
                             command.args[3], command.args[4]});
        break;
    case Kind::CaptureFrame:
        applyPending(cpu);
        flush();
        present(cpu, command.display);
        traceCapture();
        break;
    default:
        break;
    }
}

// ---- public wrapper -------------------------------------------------------------------------------------

// ---- which OpenGL driver: zink for AMD on Linux ---------------------------------------------------------

#if defined(__linux__) && !defined(__ANDROID__)
extern char **environ;

namespace
{
    enum ProbeResult : int
    {
        kProbeWorks = 10,
        kProbeNoInterlock = 11,
        kProbeNoContext = 12,
        kProbeWrongPicture = 13,
        kProbeSoftware = 14,
        kProbeNoAnswer = -1, // crashed, or took too long
    };

    // Runs in the test process. "look" only asks for the interlock; "draw" also builds the renderer's own draw program
    // and checks that overlapping triangles reach every pixel one at a time and in order.
    int probeDriver(bool draw)
    {
        if (!glfwInit())
            return kProbeNoContext;
        // the same pair of contexts as in the game: raylib's window and the renderer's, sharing objects
        glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        GLFWwindow *first = glfwCreateWindow(64, 64, "ps2x-probe", nullptr, nullptr);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
        GLFWwindow *window = first ? glfwCreateWindow(64, 64, "ps2x-probe", nullptr, first) : nullptr;
        if (!window)
            return kProbeNoContext;
        glfwMakeContextCurrent(window);
        if (!gladLoadGL(reinterpret_cast<GLADloadfunc>(glfwGetProcAddress)))
            return kProbeNoContext;
        g_interlockArb = hasExtension("GL_ARB_fragment_shader_interlock");
        g_interlockNv = hasExtension("GL_NV_fragment_shader_interlock");
        if (!g_interlockArb && !g_interlockNv)
            return kProbeNoInterlock;
        if (!draw)
            return kProbeWorks;
        const char *name = reinterpret_cast<const char *>(glGetString(GL_RENDERER));
        const char *force = std::getenv("PS2X_ZINK");
        if (name && std::strstr(name, "llvmpipe") && !(force && force[0] == '1'))
            return kProbeSoftware; // no Vulkan driver for the card: zink fell back to the processor

        const std::string header = "#version 450\n";
        const GLuint vs = compileShader(GL_VERTEX_SHADER, header + kDrawStateBlock + kDrawVertex);
        const GLuint fs = compileShader(GL_FRAGMENT_SHADER, header + interlockHeader() + kDrawStateBlock + kDrawFragment);
        if (!vs || !fs || !linkProgram({vs, fs}))
            return kProbeWrongPicture;

        constexpr int kSize = 64;
        constexpr uint32_t kLayers = 64;
        const GLuint tvs = compileShader(GL_VERTEX_SHADER, header +
            "flat out uint layer;\n"
            "void main() {\n"
            "    layer = uint(gl_VertexID / 3);\n"
            "    vec2 p = vec2((gl_VertexID % 3) == 1 ? 3.0 : -1.0, (gl_VertexID % 3) == 2 ? 3.0 : -1.0);\n"
            "    gl_Position = vec4(p, 0.0, 1.0);\n"
            "}\n");
        const GLuint tfs = compileShader(GL_FRAGMENT_SHADER, header + interlockHeader() +
            "layout(pixel_interlock_ordered) in;\n"
            "layout(r32ui, binding = 0) coherent uniform uimage2D img;\n"
            "flat in uint layer;\n"
            "void main() {\n"
            "    ivec2 p = ivec2(gl_FragCoord.xy);\n"
            "    BEGIN_INTERLOCK;\n"
            "    imageStore(img, p, uvec4(imageLoad(img, p).r * 31u + layer + 1u));\n"
            "    END_INTERLOCK;\n"
            "}\n");
        const GLuint program = tvs && tfs ? linkProgram({tvs, tfs}) : 0;
        if (!program)
            return kProbeWrongPicture;
        GLuint image = 0, vao = 0, fbo = 0;
        glGenTextures(1, &image);
        glBindTexture(GL_TEXTURE_2D, image);
        glTexStorage2D(GL_TEXTURE_2D, 1, GL_R32UI, kSize, kSize);
        const GLuint zero = 0;
        glClearTexImage(image, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, &zero);
        glGenVertexArrays(1, &vao);
        glBindVertexArray(vao);
        glGenFramebuffers(1, &fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_WIDTH, kSize);
        glFramebufferParameteri(GL_FRAMEBUFFER, GL_FRAMEBUFFER_DEFAULT_HEIGHT, kSize);
        glViewport(0, 0, kSize, kSize);
        glBindImageTexture(0, image, 0, GL_FALSE, 0, GL_READ_WRITE, GL_R32UI);
        glUseProgram(program);
        glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(kLayers * 3u));
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
        std::vector<uint32_t> pixels(kSize * kSize, 0u);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, pixels.data());
        uint32_t expected = 0;
        for (uint32_t i = 0; i < kLayers; ++i)
            expected = expected * 31u + i + 1u;
        if (glGetError() != GL_NO_ERROR ||
            !std::all_of(pixels.begin(), pixels.end(), [expected](uint32_t v) { return v == expected; }))
            return kProbeWrongPicture;
        return kProbeWorks;
    }

    // Starts this program again as the test and waits for its answer, at most 15 seconds.
    int runProbe(bool zink)
    {
        std::vector<std::string> values;
        for (char **e = environ; *e; ++e)
            if (std::strncmp(*e, "MESA_LOADER_DRIVER_OVERRIDE=", 28) != 0)
                values.emplace_back(*e);
        if (zink)
            values.emplace_back("MESA_LOADER_DRIVER_OVERRIDE=zink");
        std::vector<char *> env;
        for (std::string &v : values)
            env.push_back(v.data());
        env.push_back(nullptr);
        char name[] = "ps2x-gpu-probe", option[] = "--gpu-probe", look[] = "look", full[] = "draw";
        char *args[] = {name, option, zink ? full : look, nullptr};
        pid_t pid = 0;
        if (posix_spawn(&pid, "/proc/self/exe", nullptr, nullptr, args, env.data()) != 0)
            return kProbeNoAnswer;
        for (int waited = 0; waited < 15000; waited += 10)
        {
            int status = 0;
            const pid_t done = waitpid(pid, &status, WNOHANG);
            if (done == pid)
                return WIFEXITED(status) ? WEXITSTATUS(status) : kProbeNoAnswer;
            if (done < 0)
                return kProbeNoAnswer;
            usleep(10000);
        }
        kill(pid, SIGKILL);
        waitpid(pid, nullptr, 0);
        return kProbeNoAnswer;
    }

    bool hasAmdCard()
    {
        std::error_code ec;
        for (std::filesystem::directory_iterator it("/sys/class/drm", ec), end; !ec && it != end; it.increment(ec))
        {
            std::ifstream file(it->path() / "device/vendor");
            std::string vendor;
            if (file >> vendor && vendor == "0x1002")
                return true;
        }
        return false;
    }
}
#endif

int ps2xGpuPickDriver(int argc, char **argv)
{
#if defined(__linux__) && !defined(__ANDROID__)
    if (argc == 3 && std::strcmp(argv[1], "--gpu-probe") == 0)
    {
        const int result = probeDriver(std::strcmp(argv[2], "draw") == 0);
        std::fflush(nullptr);
        std::_Exit(result); // no driver cleanup, which could still crash
    }
    const char *setting = std::getenv("PS2X_ZINK");
    const char *chosen = std::getenv("MESA_LOADER_DRIVER_OVERRIDE");
    if (!rendererRequested() || (setting && setting[0] == '0') || (chosen && chosen[0]))
        return -1;
    if (!(setting && setting[0] == '1') && !hasAmdCard())
        return -1;
    // Only a clear "no interlock" from the normal driver leads any further, so cards that work are left alone.
    if (const int normal = runProbe(false); normal != kProbeNoInterlock)
    {
        if (normal != kProbeWorks)
            std::fprintf(stderr, "[gpu] the test of the normal OpenGL driver failed (%d); zink not tried\n", normal);
        return -1;
    }
    const int result = runProbe(true);
    if (result == kProbeWorks)
    {
        setenv("MESA_LOADER_DRIVER_OVERRIDE", "zink", 1);
        std::fprintf(stderr, "[gpu] this card's OpenGL driver has no fragment shader interlock; using zink (OpenGL on Vulkan), "
                             "which passed the test\n");
    }
    else
        std::fprintf(stderr, "[gpu] zink can't be used here (%s)\n",
                     result == kProbeNoInterlock    ? "no fragment shader interlock: the card or Mesa is too old"
                     : result == kProbeNoContext    ? "it did not start"
                     : result == kProbeWrongPicture ? "it failed the drawing test"
                     : result == kProbeSoftware     ? "no Vulkan driver for this card"
                                                    : "it crashed or did not answer");
#else
    (void)argc;
    (void)argv;
#endif
    return -1;
}

bool GSGpuRenderer::Enabled()
{
    return g_sharedWindow != nullptr;
}

GSGpuRenderer *GSGpuRenderer::Create()
{
    if (!g_sharedWindow)
        return nullptr;
    glfwMakeContextCurrent(g_sharedWindow);
    auto *impl = new GSGpuRendererImpl();
    if (!impl->init())
    {
        std::fprintf(stderr, "[gpu] renderer setup failed; showing the CPU renderer only\n");
        delete impl;
        return nullptr;
    }
    auto *renderer = new GSGpuRenderer();
    renderer->m_impl = impl;
    g_authoritative.store(impl->authoritative());
    g_showGpu.store(true);
    g_rendererRunning.store(true);
    if (impl->authoritative())
        std::fprintf(stderr, "[gpu] GPU renderer running at %dx; the CPU rasterizer is off (PS2X_GPU_SHADOW=1 runs both).\n", gpuScale());
    else
        std::fprintf(stderr, "[gpu] GPU renderer running (shadow mode, %dx). F3 switches CPU/GPU view.\n", gpuScale());
    return renderer;
}

GSGpuRenderer::~GSGpuRenderer()
{
    g_rendererRunning.store(false);
    delete m_impl;
}

std::atomic<uint64_t> g_ps2xGpuNanos{0};

bool GSGpuRenderer::Authoritative() const
{
    return m_impl->authoritative();
}

void GSGpuRenderer::BeforeCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command)
{
    const auto start = std::chrono::steady_clock::now();
    m_impl->beforeCommand(cpu, command);
    g_ps2xGpuNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now() - start).count()),
                             std::memory_order_relaxed);
}

void GSGpuRenderer::OnCommand(GSCpuBackend &cpu, const GSCpuBackend::Command &command)
{
    const auto start = std::chrono::steady_clock::now();
    m_impl->onCommand(cpu, command);
    g_ps2xGpuNanos.fetch_add(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::steady_clock::now() - start).count()),
                             std::memory_order_relaxed);
}
