#!/usr/bin/env python3
"""Present the PS2 picture at 4:3 instead of the framebuffer's pixel shape.

PS2 games often render 512 (or 448/576) pixels wide and let the TV stretch the
picture to 4:3. The runtime kept square pixels, so Def Jam Vendetta's 512x448
frame came out tall and narrow (about 8:7).
PS2X_ASPECT: "4:3" (default), "16:9", or "native" (old square-pixel behaviour).
Usage: aspect_patch.py <PS2Recomp root>
"""
import sys
from pathlib import Path

p = Path(sys.argv[1]) / "ps2xRuntime/src/lib/ps2_runtime.cpp"
s = p.read_text()
if "PS2X_ASPECT" in s:
    print("already patched", p)
    sys.exit(0)
old = ("        const float scale = std::min(screenWidth / srcWidth, screenHeight / srcHeight);\n"
       "        const float dstWidth = srcWidth * scale;\n"
       "        const float dstHeight = srcHeight * scale;\n")
assert s.count(old) == 1, "present scale"
new = ("        static const float s_displayAspect = []\n"
       "        {\n"
       "            const char *v = std::getenv(\"PS2X_ASPECT\");\n"
       "            if (!v || !*v)\n"
       "                return 4.0f / 3.0f;\n"
       "            const std::string a(v);\n"
       "            if (a == \"native\")\n"
       "                return 0.0f;\n"
       "            if (a == \"16:9\")\n"
       "                return 16.0f / 9.0f;\n"
       "            return 4.0f / 3.0f;\n"
       "        }();\n"
       "        // A 512-line display area (the game's movie mode) is overscan on an NTSC set: the picture is the top\n"
       "        // 448 lines, and what lies below is other video memory. The GPU renderer cuts it the same way.\n"
       "        const float srcHeightVisible = (s_displayAspect > 0.0f && srcHeight > 480.0f) ? 448.0f : srcHeight;\n"
       "        {\n"
       "            static uint32_t s_lastW = 0u, s_lastH = 0u;\n"
       "            if (presentWidth != s_lastW || presentHeight != s_lastH)\n"
       "            {\n"
       "                s_lastW = presentWidth;\n"
       "                s_lastH = presentHeight;\n"
       "                std::fprintf(stderr, \"[present] frame %ux%u\\n\", presentWidth, presentHeight);\n"
       "            }\n"
       "        }\n"
       "        float dstWidth = 0.0f;\n"
       "        float dstHeight = 0.0f;\n"
       "        if (s_displayAspect > 0.0f)\n"
       "        {\n"
       "            dstHeight = std::min(screenHeight, screenWidth / s_displayAspect);\n"
       "            dstWidth = dstHeight * s_displayAspect;\n"
       "        }\n"
       "        else\n"
       "        {\n"
       "            const float scale = std::min(screenWidth / srcWidth, screenHeight / srcHeight);\n"
       "            dstWidth = srcWidth * scale;\n"
       "            dstHeight = srcHeight * scale;\n"
       "        }\n")
s = s.replace(old, new, 1)
old = "        const Rectangle srcRect{0.0f, 0.0f, srcWidth, srcHeight};\n"
assert s.count(old) == 1
s = s.replace(old, "        const Rectangle srcRect{0.0f, 0.0f, srcWidth, srcHeightVisible};\n", 1)
p.write_text(s)
print("patched", p)
