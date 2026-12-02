#!/usr/bin/env python3
"""Show the GPU renderer's picture 1:1.

The renderer used to hand over a fixed-size picture (PS2 size x scale) that the window then stretched
with a bilinear filter: soft text and uneven rows whenever the sizes did not match (448 lines never
divide a 2160-line screen). The main thread now tells the renderer how large the picture is on screen
(g_ps2xOutSize); the renderer area-filters straight to that size and the window shows it unscaled.
Also lets claude_ctl screenshots be up to 3840 wide. PS2X_GPU_EXACT=0 restores the old path.

usage: exactpresent_patch.py <PS2Recomp root>   (idempotent; after gpu_patch.py and shots_patch.py)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "g_ps2xOutSize" in s:
    print("[exactpresent] already patched"); sys.exit(0)
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[exactpresent] anchor not found/unique: {old[:70]!r}")
    s = s.replace(old, new)
rep("""        if (useGpuFrame)
        {
            presentWidth = static_cast<uint32_t>(gpuFrame.width / gpuFrame.scale);
            presentHeight = static_cast<uint32_t>(gpuFrame.height / gpuFrame.scale);
        }""", """        if (useGpuFrame)
        {
            presentWidth = static_cast<uint32_t>(gpuFrame.exact ? gpuFrame.psWidth : gpuFrame.width / gpuFrame.scale);
            presentHeight = static_cast<uint32_t>(gpuFrame.exact ? gpuFrame.psHeight : gpuFrame.height / gpuFrame.scale);
        }""")
rep("""        const Rectangle dstRect{
            (screenWidth - dstWidth) * 0.5f,
            (screenHeight - dstHeight) * 0.5f,
            dstWidth,
            dstHeight};""", """        // whole pixels, and the GPU renderer draws its next picture at exactly this size
        dstWidth = std::floor(dstWidth + 0.5f);
        dstHeight = std::floor(dstHeight + 0.5f);
        const Rectangle dstRect{
            std::floor((screenWidth - dstWidth) * 0.5f),
            std::floor((screenHeight - dstHeight) * 0.5f),
            dstWidth,
            dstHeight};
        {
            extern std::atomic<uint32_t> g_ps2xOutSize; // gs_gpu_renderer.cpp
            const uint32_t w = static_cast<uint32_t>(std::min(dstWidth, 16383.0f)), h = static_cast<uint32_t>(std::min(dstHeight, 16383.0f));
            g_ps2xOutSize.store(w | (h << 16), std::memory_order_relaxed);
        }""")
rep("""            const Rectangle gpuSrc{0.0f, 0.0f, srcRect.width * s, srcRect.height * s};""",
    """            const Rectangle gpuSrc = gpuFrame.exact
                                         ? Rectangle{0.0f, 0.0f, static_cast<float>(gpuFrame.width), static_cast<float>(gpuFrame.height)}
                                         : Rectangle{0.0f, 0.0f, srcRect.width * s, srcRect.height * s};""")
rep("""return v ? std::max(64, std::min(1920, std::atoi(v))) : 480; }();
                    ImageResize(&img, s_shotW, img.height * s_shotW / std::max(img.width, 1));""",
    """return v ? std::max(64, std::min(3840, std::atoi(v))) : 480; }();
                    if (s_shotW < img.width) // never enlarge; PS2X_SHOT_W at or above the window width keeps every pixel
                        ImageResize(&img, s_shotW, img.height * s_shotW / std::max(img.width, 1));""")
p.write_text(s); print("[exactpresent] ps2_runtime.cpp patched")
