#!/usr/bin/env python3
"""PS2X_RENDERER=gpu: OpenGL GS renderer (phase 1, shadow mode).

Copies tools/gpu/gs_gpu_renderer.{h,cpp} into the runtime and wires it in:
  * GSCpuBackend runs the renderer on its GS thread and mirrors every executed command to it;
  * the main thread creates a hidden shared GL 4.5 context after InitWindow and draws the GPU frame
    instead of the CPU frame (F3 toggles);
  * CMake builds the new source with raylib's glad header.
Usage: gpu_patch.py <PS2Recomp root>
"""
import shutil
import sys
from pathlib import Path

root = Path(sys.argv[1])
rt = root / "ps2xRuntime"
repo = Path(__file__).resolve().parents[2]
shutil.copyfile(repo / "tools/gpu/gs_gpu_renderer.h", rt / "include/runtime/gs/gs_gpu_renderer.h")
shutil.copyfile(repo / "tools/gpu/gs_gpu_renderer.cpp", rt / "src/lib/gs/gs_gpu_renderer.cpp")
print("copied renderer sources")


def patch(path, marker, edits):
    s = path.read_text()
    if marker in s:
        print("already patched", path)
        return
    for old, new in edits:
        assert s.count(old) == 1, f"{path.name}: anchor not unique/found: {old[:60]!r}"
        s = s.replace(old, new, 1)
    path.write_text(s)
    print("patched", path)


# --- CPU backend header: friends + renderer pointer
patch(rt / "include/runtime/gs/gs_cpu_backend.h", "GSGpuRendererImpl", [
    ("class GSCpuBackend final : public GSRasterBackend\n{\n",
     "class GSGpuRenderer;\nclass GSGpuRendererImpl;\n\nclass GSCpuBackend final : public GSRasterBackend\n{\n"
     "    friend class GSGpuRenderer;\n    friend class GSGpuRendererImpl;\n\n"),
    ("    mutable std::mutex m_mutex;\n",
     "    mutable std::mutex m_mutex;\n    GSGpuRenderer *m_gpu = nullptr; // PS2X_RENDERER=gpu, lives on the GS thread\n"),
])

# --- CPU backend: create on the GS thread, mirror executed commands
patch(rt / "src/lib/gs/gs_cpu_backend.cpp", "gs_gpu_renderer.h", [
    ('#include "runtime/gs/gs_cpu_backend.h"\n',
     '#include "runtime/gs/gs_cpu_backend.h"\n#include "runtime/gs/gs_gpu_renderer.h"\n'),
    ('    ThreadNaming::SetCurrentThreadName("GSThread");\n',
     '    ThreadNaming::SetCurrentThreadName("GSThread");\n'
     '    if (!m_gpu && GSGpuRenderer::Enabled())\n        m_gpu = GSGpuRenderer::Create();\n'),
    ("    case Command::Kind::CaptureFrame:\n        CaptureFrameNow(command.display);\n        break;\n    }\n}\n",
     "    case Command::Kind::CaptureFrame:\n        CaptureFrameNow(command.display);\n        break;\n    }\n"
     "    if (m_gpu)\n        m_gpu->OnCommand(*this, command);\n}\n"),
])

# --- CPU backend: write back GPU pages before the CPU touches them; GPU-only drawing
patch(rt / "src/lib/gs/gs_cpu_backend.cpp", "m_gpu->BeforeCommand", [
    ("    GSStatTimer timer(category);\n    switch (command.kind)\n    {\n    case Command::Kind::Submit:\n        SubmitNow(command.batch);\n",
     "    GSStatTimer timer(category);\n"
     "    if (m_gpu)\n    {\n"
     "        m_gpu->BeforeCommand(*this, command);\n"
     "        // The GPU draws alone: nothing to rasterize here, and no CPU frame to capture.\n"
     "        if (m_gpu->Authoritative() && (command.kind == Command::Kind::Submit || command.kind == Command::Kind::CaptureFrame))\n"
     "        {\n            m_gpu->OnCommand(*this, command);\n            return;\n        }\n    }\n"
     "    switch (command.kind)\n    {\n    case Command::Kind::Submit:\n        SubmitNow(command.batch);\n"),
])

# --- host side: context, F3, draw the GPU frame
patch(rt / "src/lib/ps2_runtime.cpp", "ps2xGpuInitMainThread", [
    ("        SetConfigFlags(FLAG_WINDOW_RESIZABLE);\n        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);\n",
     "        SetConfigFlags(FLAG_WINDOW_RESIZABLE);\n        InitWindow(HOST_WINDOW_WIDTH, HOST_WINDOW_HEIGHT, title);\n"
     "        ps2xGpuInitMainThread(GetWindowHandle());\n"),
    ("        BeginDrawing();\n        ClearBackground(BLACK);\n",
     "        if (IsKeyPressed(KEY_F3))\n            ps2xGpuToggleView();\n"
     "        Ps2xGpuFrame gpuFrame{};\n"
     "        const bool useGpuFrame = ps2xGpuShowing() && ps2xGpuAcquireFrame(gpuFrame);\n"
     "        if (useGpuFrame)\n        {\n"
     "            presentWidth = static_cast<uint32_t>(gpuFrame.width / gpuFrame.scale);\n"
     "            presentHeight = static_cast<uint32_t>(gpuFrame.height / gpuFrame.scale);\n        }\n"
     "        BeginDrawing();\n        ClearBackground(BLACK);\n"),
    ("        DrawTexturePro(frameTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);\n",
     "        if (useGpuFrame)\n        {\n"
     "            const Texture2D gpuTex{gpuFrame.texture, gpuFrame.width, gpuFrame.height, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};\n"
     "            const float s = static_cast<float>(gpuFrame.scale);\n"
     "            const Rectangle gpuSrc{0.0f, 0.0f, srcRect.width * s, srcRect.height * s};\n"
     "            DrawTexturePro(gpuTex, gpuSrc, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);\n        }\n"
     "        else\n"
     "            DrawTexturePro(frameTex, srcRect, dstRect, Vector2{0.0f, 0.0f}, 0.0f, WHITE);\n"),
])
s = (rt / "src/lib/ps2_runtime.cpp").read_text()
if '#include "runtime/gs/gs_gpu_renderer.h"' not in s:
    anchor = "#include <sstream>\n"
    assert s.count(anchor) == 1
    s = s.replace(anchor, anchor + '#include "runtime/gs/gs_gpu_renderer.h"\n', 1)
    (rt / "src/lib/ps2_runtime.cpp").write_text(s)

# --- perf line: GS-thread time spent in the GPU renderer
patch(rt / "src/lib/ps2_runtime.cpp", "g_ps2xGpuNanos", [
    ('                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n", 100.0 * static_cast<double>(gsWait - s_lastGsWait) / (elapsed * 1e9));\n',
     '                    std::fprintf(stderr, "[perf] ee waits on gs=%.1f%%\\n", 100.0 * static_cast<double>(gsWait - s_lastGsWait) / (elapsed * 1e9));\n'
     '                    extern std::atomic<uint64_t> g_ps2xGpuNanos;\n'
     '                    static uint64_t s_lastGpu = 0u;\n'
     '                    const uint64_t gpuNs = g_ps2xGpuNanos.load();\n'
     '                    std::fprintf(stderr, "[perf] gpu renderer (GS thread) time=%.1f%%\\n", 100.0 * static_cast<double>(gpuNs - s_lastGpu) / (elapsed * 1e9));\n'
     '                    s_lastGpu = gpuNs;\n'),
])

# --- CMake
patch(rt / "CMakeLists.txt", "gs_gpu_renderer.cpp", [
    ("    src/lib/gs/gs_cpu_backend.cpp\n",
     "    src/lib/gs/gs_cpu_backend.cpp\n    src/lib/gs/gs_gpu_renderer.cpp\n"),
    ("set_source_files_properties(src/lib/vu/vu1_aot_generated.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)\n",
     "set_source_files_properties(src/lib/vu/vu1_aot_generated.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)\n"
     "# GPU renderer: built alone (it includes raylib's glad header), GL symbols come from raylib\n"
     "FetchContent_GetProperties(raylib)\n"
     "set_source_files_properties(src/lib/gs/gs_gpu_renderer.cpp PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON\n"
     "    INCLUDE_DIRECTORIES \"${raylib_SOURCE_DIR}/src/external\")\n"),
])
