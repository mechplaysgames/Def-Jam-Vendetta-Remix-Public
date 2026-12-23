// The picture shapes the game can be shown in, shared by the launcher, the settings panel and the game itself
// (rebuild_game.sh copies this file into the runtime).
//   PS2X_ASPECT      "<width>:<height>" of the picture on screen, or "native" (square PS2 pixels)
//   PS2X_WIDESCREEN  1: the 3D view is as wide as that shape, rather than a stretched 4:3 view
#pragma once
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace ps2x_aspect
{
    struct Shape
    {
        const char *name;
        const char *env;
        float from, to; // a screen between these is filled exactly: "21:9" screens are 2.33 to 2.40 wide
    };
    // The place in this list is what launcher.cfg stores, so new shapes go at the end; kOrder is the order on screen.
    inline constexpr Shape kShapes[] = {
        {"4:3", "4:3", 0.0f, 0.0f},
        {"16:9 widescreen", "16:9", 0.0f, 0.0f},
        {"Native pixels", "native", 0.0f, 0.0f},
        {"21:9 ultrawide", "64:27", 2.2f, 2.5f},
        {"32:9 super ultrawide", "32:9", 3.4f, 3.7f},
    };
    inline constexpr int kCount = 5;
    inline constexpr int kOrder[kCount] = {0, 1, 3, 4, 2};

    inline int step(int shape, int change) // the shape to the left (-1) or right (1) of this one in a menu
    {
        for (int i = 0; i < kCount; ++i)
            if (kOrder[i] == shape)
                return kOrder[(i + change + kCount) % kCount];
        return 1;
    }
    inline bool wide(int shape) { return shape == 1 || shape >= 3; }

    // "3440:1440" gives 2.39, "native" gives 0, and anything unreadable 4:3
    inline float parse(const char *v)
    {
        float w = 0.0f, h = 0.0f;
        if (v && !std::strcmp(v, "native"))
            return 0.0f;
        if (v && std::sscanf(v, "%f:%f", &w, &h) == 2 && w > 0.0f && h > 0.0f && w / h >= 1.0f && w / h <= 5.0f)
            return w / h;
        return 4.0f / 3.0f;
    }

    // Which shape in the list a PS2X_ASPECT value stands for (a screen's exact size counts as its shape)
    inline int fromEnv(const char *v)
    {
        const float a = parse(v);
        if (a == 0.0f)
            return 2;
        for (int i = 3; i < kCount; ++i)
            if (a >= kShapes[i].from && a <= kShapes[i].to)
                return i;
        return a > 1.7f && a < 1.8f ? 1 : 0;
    }

    // PS2X_ASPECT for a shape on this screen
    inline std::string env(int shape, int screenW, int screenH)
    {
        const Shape &s = kShapes[shape];
        if (s.to > 0.0f && screenW > 0 && screenH > 0)
        {
            const float a = static_cast<float>(screenW) / static_cast<float>(screenH);
            if (a >= s.from && a <= s.to)
                return std::to_string(screenW) + ":" + std::to_string(screenH);
        }
        return s.env;
    }

    // Width over height of the running game's 3D view
    inline float view()
    {
        static const float a = []
        {
            const char *w = std::getenv("PS2X_WIDESCREEN");
            if (!w || w[0] == '\0' || w[0] == '0')
                return 4.0f / 3.0f;
            const float shown = parse(std::getenv("PS2X_ASPECT"));
            return shown > 1.34f ? shown : 16.0f / 9.0f;
        }();
        return a;
    }

    // The game leaves out crowd rows outside this angle to each side of the view (radians), made for 4:3
    inline float cullAngle(float angle)
    {
        return view() > 1.34f ? std::atan(std::tan(angle) * view() * 0.75f) : angle;
    }
}
