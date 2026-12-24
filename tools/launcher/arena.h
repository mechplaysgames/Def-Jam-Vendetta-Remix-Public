// The launcher's background: an underground ring, rendered from our own 3D scene (art/src/arena.py) as four pictures,
// one per group of lights. arena.frag adds them together, so the lights can change while the launcher runs. Over it go
// the 24 lamps of the rig, one lit for each achievement, and the poster, a banner beside the ring, which shows the
// player's own cover picture (launcher_art/cover.png or .jpg) if there is one.
#pragma once
#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <mmintrin.h>
#endif

// raylib is built without JPEG, so its own copy of stb_image is used for that.
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_THREAD_LOCALS
#include "external/stb_image.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace arena
{
    // OpenGL calls can hand the processor's old x87 unit back with its registers marked as in use (seen under Wine with
    // Mesa's software driver). MinGW's exp, pow and sin work there and then answer "not a number": the arena stayed black.
    inline void cleanFpu()
    {
#if defined(_WIN32)
        _mm_empty();
#endif
    }

    // How far something glides towards its goal in one frame, 0 to 1.
    inline float glideStep(float dt, float speed)
    {
        cleanFpu();
        return 1.0f - std::exp(-dt * speed);
    }

    // A picture file as a texture with mipmaps; id 0 if it can't be read. PNG and JPEG.
    inline Texture2D loadPicture(const std::string &path)
    {
        Texture2D tex{};
        std::string end = path.size() > 5 ? path.substr(path.size() - 5) : path;
        for (char &c : end)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!FileExists(path.c_str()))
            return tex;
        if (end.find(".jpg") != std::string::npos || end.find(".jpeg") != std::string::npos)
        {
            int size = 0, w = 0, h = 0, n = 0;
            unsigned char *file = LoadFileData(path.c_str(), &size);
            unsigned char *px = file ? stbi_load_from_memory(file, size, &w, &h, &n, 3) : nullptr;
            if (px)
                tex = LoadTextureFromImage(Image{px, w, h, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8});
            stbi_image_free(px);
            UnloadFileData(file);
        }
        else
            tex = LoadTexture(path.c_str());
        if (tex.id != 0)
        {
            GenTextureMipmaps(&tex);
            SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
            SetTextureWrap(tex, TEXTURE_WRAP_CLAMP);
        }
        return tex;
    }

    struct Lamp
    {
        Vector2 at, to; // the glass, and the middle of its light on the mat (0 to 1 in the picture)
        float size;     // half the glass, as a part of the picture's width
        float glow = 0.0f;
    };

    // How the lights are set; the scene glides from one mood to the next.
    struct Mood
    {
        float house = 0.8f, ring = 1.0f, red = 0.9f, gold = 1.0f;
        float shade = 0.75f, shadeWidth = 0.42f;
    };

    class Scene
    {
    public:
        bool ok = false;

        void load(const Texture2D &cover)
        {
            std::string dir;
            for (const char *d : {"tools/launcher/art/", "art/"})
                if (FileExists((std::string(d) + "arena.frag").c_str()))
                {
                    dir = d;
                    break;
                }
            if (dir.empty() || !readPlaces(dir + "arena.txt"))
                return;
            const char *names[4] = {"arena-house.jpg", "arena-ring.jpg", "arena-red.jpg", "arena-gold.jpg"};
            bool all = true;
            for (int i = 0; i < 4; ++i)
            {
                pictures_[i] = loadPicture(dir + names[i]);
                all = all && pictures_[i].id != 0;
            }
            poster_ = cover.id != 0 ? cover : loadPicture(dir + "poster.jpg");
            if (!all || poster_.id == 0)
                return;
            shader_ = LoadShader(nullptr, (dir + "arena.frag").c_str());
            if (shader_.id == 0 || shader_.id == rlGetShaderIdDefault())
                return;
            const char *samplers[4] = {"texRing", "texRed", "texGold", "texPoster"};
            for (int i = 0; i < 4; ++i)
                sampler_[i] = GetShaderLocation(shader_, samplers[i]);
            lights_ = GetShaderLocation(shader_, "lights");
            view_ = GetShaderLocation(shader_, "view");
            shade_ = GetShaderLocation(shader_, "shade");
            shadeWidth_ = GetShaderLocation(shader_, "shadeWidth");
            flash_ = GetShaderLocation(shader_, "flash");
            fade_ = GetShaderLocation(shader_, "fade");
            time_ = GetShaderLocation(shader_, "time");
            setPoster();
            // a soft round glow, and a beam that is widest and faintest at its end
            cleanFpu(); // pow below
            const int n = 128;
            Image glow = GenImageColor(n, n, BLANK), beam = GenImageColor(n, n, BLANK);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                {
                    const float dx = (x + 0.5f) / n * 2.0f - 1.0f, dy = (y + 0.5f) / n * 2.0f - 1.0f, along = (y + 0.5f) / n;
                    const float r = std::max(0.0f, 1.0f - std::sqrt(dx * dx + dy * dy));
                    ImageDrawPixel(&glow, x, y, Fade(WHITE, r * r * r));
                    const float across = std::max(0.0f, 1.0f - dx * dx);
                    ImageDrawPixel(&beam, x, y, Fade(WHITE, across * across * std::pow(1.0f - along, 1.4f)));
                }
            glowTex_ = LoadTextureFromImage(glow);
            beamTex_ = LoadTextureFromImage(beam);
            UnloadImage(glow);
            UnloadImage(beam);
            for (Texture2D *t : {&glowTex_, &beamTex_})
            {
                SetTextureFilter(*t, TEXTURE_FILTER_BILINEAR);
                SetTextureWrap(*t, TEXTURE_WRAP_CLAMP);
            }
            ok = true;
        }

        int lampCount() const { return static_cast<int>(lamps_.size()); }

        // One frame. `lit` lamps are on; `blaze` 0 to 1 lights them all and floods the room (Play was pressed).
        // Drawn in units of w x h, inside the launcher's own camera.
        void draw(float w, float h, const Mood &want, int lit, float blaze, float fade, double t, float dt)
        {
            const float k = first_ ? 1.0f : glideStep(dt, 3.5f);
            first_ = false;
            const auto glide = [k](float &v, float to) { v += (to - v) * k; };
            glide(now_.house, want.house);
            glide(now_.ring, want.ring);
            glide(now_.red, want.red);
            glide(now_.gold, want.gold);
            glide(now_.shade, want.shade);
            glide(now_.shadeWidth, want.shadeWidth);

            const float time = static_cast<float>(t);
            const float zoom = 1.016f + 0.004f * std::sin(time * 0.17f); // a slow drift, like a held camera
            view = Rectangle{(1.0f - 1.0f / zoom) * (0.5f + 0.35f * std::sin(time * 0.11f)), (1.0f - 1.0f / zoom) * (0.5f + 0.35f * std::sin(time * 0.143f + 1.0f)),
                             1.0f / zoom, 1.0f / zoom};
            float sum = 0.0f;
            for (size_t i = 0; i < lamps_.size(); ++i)
            {
                const float start = static_cast<float>(i) / lamps_.size() * 0.6f; // with Play they come on one after another
                const float to = static_cast<int>(i) < lit || blaze > start ? 1.0f : 0.0f;
                lamps_[i].glow += (to - lamps_[i].glow) * glideStep(dt, 14.0f);
                sum += lamps_[i].glow;
            }
            const float share = lamps_.empty() ? 0.0f : sum / lamps_.size();
            const float breathe = 0.94f + 0.06f * std::sin(time * 1.3f) * std::sin(time * 0.47f);
            const Vector4 lights{now_.house, now_.ring * (0.985f + 0.015f * std::sin(time * 23.0f)), now_.red * breathe * (1.0f + 0.9f * blaze),
                                 now_.gold * share * 1.25f};
            const Vector4 part{view.x, view.y, view.width, view.height};
            const float flash = blaze > 0.0f ? std::max(0.0f, blaze - 0.45f) * 1.2f : 0.0f;
            SetShaderValue(shader_, lights_, &lights, SHADER_UNIFORM_VEC4);
            SetShaderValue(shader_, view_, &part, SHADER_UNIFORM_VEC4);
            SetShaderValue(shader_, shade_, &now_.shade, SHADER_UNIFORM_FLOAT);
            SetShaderValue(shader_, shadeWidth_, &now_.shadeWidth, SHADER_UNIFORM_FLOAT);
            SetShaderValue(shader_, flash_, &flash, SHADER_UNIFORM_FLOAT);
            SetShaderValue(shader_, fade_, &fade, SHADER_UNIFORM_FLOAT);
            SetShaderValue(shader_, time_, &time, SHADER_UNIFORM_FLOAT);
            BeginShaderMode(shader_);
            for (int i = 0; i < 3; ++i)
                SetShaderValueTexture(shader_, sampler_[i], pictures_[i + 1]);
            SetShaderValueTexture(shader_, sampler_[3], poster_);
            DrawTexturePro(pictures_[0], Rectangle{0, 0, (float)pictures_[0].width, (float)pictures_[0].height}, Rectangle{0, 0, w, h}, Vector2{0, 0}, 0.0f, WHITE);
            EndShaderMode();

            BeginBlendMode(BLEND_ADDITIVE);
            cleanFpu(); // the lamps and the dust below need sin
            for (size_t i = 0; i < lamps_.size(); ++i)
            {
                const Lamp &l = lamps_[i];
                const Vector2 a = place(l.at, w, h), b = place(l.to, w, h);
                const float r = l.size * w / view.width, g = l.glow * fade;
                if (g < 0.01f)
                {
                    DrawCircleV(a, 1.1f, Color{255, 40, 30, (unsigned char)(150 * fade)}); // a standby light
                    continue;
                }
                const float flick = 0.95f + 0.05f * std::sin(time * 7.0f + i * 2.4f);
                beam(a, Vector2Lerp(a, b, 0.92f), r * 0.9f, r * 7.5f, Color{255, 176, 74, (unsigned char)(58 * g * flick)});
                glow(a, r * 7.0f, Color{255, 150, 50, (unsigned char)(120 * g * flick)});
                glow(a, r * 2.2f, Color{255, 232, 180, (unsigned char)(255 * g)});
            }
            // dust in the light
            for (int i = 0; i < 46; ++i)
            {
                const float s = i * 12.9898f;
                const float x = std::fmod(i * 0.61803f + time * (0.0025f + 0.003f * std::sin(s)), 1.0f) * 0.56f + 0.27f;
                const float y = 0.18f + std::fmod(i * 0.7548f + time * (0.006f + 0.004f * std::sin(s * 3.0f)) + 1.0f, 1.0f) * 0.50f;
                const float in = std::max(0.0f, 1.0f - std::fabs(x - 0.575f) / (0.10f + y * 0.35f));
                const Vector2 p = place(Vector2{x + 0.004f * std::sin(time * 0.6f + s), y}, w, h);
                glow(p, 1.6f + 1.6f * std::fabs(std::sin(s * 7.7f)), Color{255, 226, 190, (unsigned char)(150 * in * now_.ring * fade * (0.5f + 0.5f * std::sin(time * 0.9f + s)))});
            }
            EndBlendMode();
            cleanFpu(); // for whatever is drawn over the arena
        }

    private:
        Texture2D pictures_[4]{}, poster_{}, glowTex_{}, beamTex_{};
        Shader shader_{};
        int sampler_[4]{}, lights_ = -1, view_ = -1, shade_ = -1, shadeWidth_ = -1, flash_ = -1, fade_ = -1, time_ = -1;
        Vector2 corner_[4]{}; // of the poster: top left, top right, bottom right, bottom left
        std::vector<Lamp> lamps_;
        Mood now_;
        Rectangle view{0, 0, 1, 1};
        bool first_ = true;

        Vector2 place(Vector2 p, float w, float h) const { return Vector2{(p.x - view.x) / view.width * w, (p.y - view.y) / view.height * h}; }

        bool readPlaces(const std::string &path)
        {
            std::ifstream in(path);
            std::string line;
            bool poster = false;
            while (std::getline(in, line))
            {
                std::istringstream v(line);
                std::string what;
                v >> what;
                if (what == "poster")
                {
                    for (Vector2 &c : corner_)
                        v >> c.x >> c.y;
                    poster = !v.fail();
                }
                else if (what == "lamp")
                {
                    Lamp l{};
                    if (v >> l.at.x >> l.at.y >> l.to.x >> l.to.y >> l.size)
                        lamps_.push_back(l);
                }
            }
            return poster && !lamps_.empty();
        }

        // From a place in the picture to a place on the poster: the inverse of the unit square's projection onto its corners.
        void setPoster()
        {
            const double x0 = corner_[0].x, y0 = corner_[0].y, x1 = corner_[1].x, y1 = corner_[1].y, x2 = corner_[2].x, y2 = corner_[2].y,
                         x3 = corner_[3].x, y3 = corner_[3].y;
            const double dx1 = x1 - x2, dy1 = y1 - y2, dx2 = x3 - x2, dy2 = y3 - y2, sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3;
            const double den = dx1 * dy2 - dx2 * dy1, g = (sx * dy2 - dx2 * sy) / den, k = (dx1 * sy - sx * dy1) / den;
            const double a = x1 - x0 + g * x1, b = x3 - x0 + k * x3, c = x0, d = y1 - y0 + g * y1, e = y3 - y0 + k * y3, f = y0;
            double inv[9] = {e - f * k, c * k - b, b * f - c * e, f * g - d, a - c * g, c * d - a * f, d * k - e * g, b * g - a * k, a * e - b * d};
            // a picture of another shape is cut to the poster's, around its middle
            const double shape = 1.00 / 1.40, own = static_cast<double>(poster_.width) / poster_.height;
            const double sw = own > shape ? shape / own : 1.0, sh = own > shape ? 1.0 : own / shape;
            const char *rows[3] = {"toPoster0", "toPoster1", "toPoster2"};
            for (int r = 0; r < 3; ++r)
            {
                float v[3];
                for (int i = 0; i < 3; ++i)
                    v[i] = static_cast<float>(inv[r * 3 + i]);
                SetShaderValue(shader_, GetShaderLocation(shader_, rows[r]), v, SHADER_UNIFORM_VEC3);
            }
            const float cut[4] = {static_cast<float>((1.0 - sw) / 2), static_cast<float>((1.0 - sh) / 2), static_cast<float>(sw), static_cast<float>(sh)};
            SetShaderValue(shader_, GetShaderLocation(shader_, "posterCut"), cut, SHADER_UNIFORM_VEC4);
        }

        void glow(Vector2 at, float r, Color c) const
        {
            DrawTexturePro(glowTex_, Rectangle{0, 0, (float)glowTex_.width, (float)glowTex_.height}, Rectangle{at.x - r, at.y - r, r * 2, r * 2}, Vector2{0, 0}, 0.0f, c);
        }

        // Light from a (half as wide as wa) to b (half as wide as wb), in strips so its edges stay straight
        void beam(Vector2 a, Vector2 b, float wa, float wb, Color c) const
        {
            const Vector2 d = Vector2Subtract(b, a);
            const float len = std::sqrt(d.x * d.x + d.y * d.y);
            if (len < 1.0f)
                return;
            const Vector2 n{-d.y / len, d.x / len};
            const int strips = 8;
            rlSetTexture(beamTex_.id);
            rlBegin(RL_QUADS);
            rlColor4ub(c.r, c.g, c.b, c.a);
            const auto corner = [&](float u, float f)
            {
                const float half = (wa + (wb - wa) * f) * (u * 2.0f - 1.0f);
                rlTexCoord2f(u, f);
                rlVertex2f(a.x + d.x * f + n.x * half, a.y + d.y * f + n.y * half);
            };
            for (int i = 0; i < strips; ++i)
                for (int j = 0; j < 4; ++j)
                {
                    const float f0 = static_cast<float>(i) / strips, f1 = static_cast<float>(i + 1) / strips;
                    const float u0 = j / 4.0f, u1 = (j + 1) / 4.0f;
                    corner(u0, f0); // raylib leaves out faces seen from behind, so the order matters
                    corner(u1, f0);
                    corner(u1, f1);
                    corner(u0, f1);
                }
            rlEnd();
            rlSetTexture(0);
        }
    };
}
