// >>> in-game settings menu (tools/menu/ingame_menu.inc, added by ingamemenu_patch.py)
// F1 or L3+R3 opens a settings panel over the game. Sharpening, the sound-effect filter and fullscreen change at
// once; resolution, aspect and the hi-res image / movie switches are written to launcher.cfg and take effect
// after a restart, which the panel can do itself (it starts the same program again with the new settings).
// While the panel is open the game is paused (pause_patch.py: the EE scheduler stops between guest slices and
// the audio output is silent) and it receives no pad or keyboard input.
// The Controls page edits the button mapping (controls.cfg, tools/input/ps2x_controls.h); changes work at once.
// The Cheats page switches cheats on and off for this session (cheats_patch.py writes them into the game).
// Also here, outside the panel: the FPS counter, F12 screenshots (screenshots/), pausing while the window is in the
// background, and a backup of the memory card folders at every start (saves_backup/, the last 5 kept) and of
// launcher.cfg and controls.cfg (settings_backup/, the last 5 kept).
#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <thread>
#include <map>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstring>
#include "ps2x_controls.h"
extern std::atomic<int> g_ps2xSpu2Gauss;              // iop_spu2.cpp (-1: not read yet)
extern std::atomic<bool> g_ps2xPaused;                // EeScheduler.cpp (pause_patch.py)
void ps2xGpuSetTexSharp(uint32_t mode, uint32_t cap); // gs_gpu_renderer.cpp
void ps2xToggleFullscreen();                          // realfullscreen_patch.py
bool ps2xReadGlfwGamepad(uint16_t &pressedMask, float &lx, float &ly, float &rx, float &ry); // Pad.cpp
bool ps2xReadGlfwGamepadRaw(unsigned char buttons[15], float axes[6], int player);                       // Pad.cpp (controls_patch.py)
void ps2xRumbleEnable(bool on);                                                              // ps2_rumble.cpp (rumble_patch.py)
bool ps2xRumbleEnabled();
void ps2xRumbleSetLevel(int level); // 0 off, 1 low, 2 medium, 3 full
int ps2xRumbleLevel();
extern std::atomic<int> g_ps2xVolMusic; // iop_spu2.cpp (volume_patch.py), percent
extern std::atomic<int> g_ps2xVolSfx;
extern std::atomic<int> g_ps2xCheats; // Pad.cpp (cheats_patch.py), a bit mask: 1 unlock all, 2 health, 4 momentum, 8 story select,
                                      // 16 training numbers, 32 player 2 health
extern std::atomic<float> g_ps2xTraining[8]; // Pad.cpp: player 1 health, maximum, cap, momentum, then player 2's
extern std::atomic<int> g_ps2xFight[10];     // Pad.cpp: player 1 fighter, player 2 fighter, match type (2 Story), player 1 Blazin' state, P1 / P2 pinning (8), fighters in the match, player 3 and 4 fighters (-1 none), player 2 is player 1's partner
extern std::atomic<float> g_ps2xOthers[6];   // Pad.cpp: player 3 health, maximum and cap, then player 4's
void ps2xSlowTick(double t, bool inFight, bool fighting, bool hud, double fightSeconds, const int fight[3], int width, int height); // ps2_slowdown.cpp
extern std::atomic<bool> g_ps2xInFight;      // gs_gpu_renderer.cpp: the fight HUD is on screen (told apart in 16:9)
void ps2xRumbleSet(uint8_t small, uint8_t large, const char *controllerName, double now);

namespace
{
    const char *kPs2xMenuSharpNames[] = {"Off", "Light", "Medium", "Strong", "Max"};
    const char *kPs2xMenuSharpEnv[] = {"0", "1 16", "1 24", "2 24", "2 0"};
    const char *kPs2xMenuPromptNames[] = {"PlayStation", "Xbox", "Switch"};
    const char *kPs2xMenuPromptEnv[] = {"", "xbox", "switch"};
    const int kPs2xMenuScales[] = {1, 2, 3, 4, 5, 6, 8, 10, 12};
    const char *kPs2xMenuRumbleNames[] = {"Off", "Low", "Medium", "Full"};

    // Resolution row: each step named by the screen it fully covers. The game is drawn at 512 x 448 times the
    // scale and then fitted to the window, so 5x (2560 x 2240) holds every pixel of a 2560 x 1440 screen and
    // 8x (4096 x 3584) every pixel of 3840 x 2160; 10x and 12x draw more than a 4K screen shows, which smooths edges.
    const char *ps2xMenuScaleName(int scale)
    {
        switch (scale)
        {
        case 1: return "PS2 original  (512 x 448)";
        case 2: return "1024 x 896";
        case 3: return "720p  (1280 x 720)";
        case 4: return "1080p  (1920 x 1080)";
        case 5: return "2K  (2560 x 1440)";
        case 6: return "3072 x 2688";
        case 8: return "4K  (3840 x 2160)";
        case 10: return "4K + smoother edges";
        case 12: return "4K + smoothest";
        default: return "?";
        }
    }

    enum Ps2xMenuItem { MiResume, MiDisplay, MiSharpen, MiMusicVol, MiSfxVol, MiSfx, MiResolution, MiAspect, MiHdTex, MiHdMovies, MiSmooth, MiPrompts,
                        MiControls, MiCheats, MiAchievements, MiRumble, MiFps, MiRecording, MiFocusPause, MiSkipIntro, MiRestart, MiQuit, MiCount };

    struct Ps2xMenuValues
    {
        int scale = 10, aspect = 1, texhd = 1, moviehd = 1, movie60 = 1, prompts = 0;
        bool operator!=(const Ps2xMenuValues &o) const
        {
            return scale != o.scale || aspect != o.aspect || texhd != o.texhd || moviehd != o.moviehd || movie60 != o.movie60 || prompts != o.prompts;
        }
    };

    struct Ps2xMenuState
    {
        bool loaded = false, open = false, quit = false, gpu = true;
        bool confirm = false; // Restart / Quit need a second press
        int selected = 0;
        int sharp = 3, sfx = 0;
        int musicVol = 100, sfxVol = 100;                    // percent, steps of 10
        bool fps = false, focusPause = true, skipIntro = false;
        bool recording = false; // RECORDING MODE: nothing of ours on screen (FPS counter, pop-ups, notes, mouse)
        bool focusPaused = false;                            // paused because the window is in the background
        Ps2xMenuValues now, started; // `started`: what the running game was started with
        // FPS counter and the screenshot note (drawn whether or not the panel is open)
        int fpsFrames = 0, fpsShown = 0;
        double fpsStart = -1.0;
        std::string note;
        double noteUntil = 0.0;
        double blockUntil = 0.0;
        uint16_t lastPad = 0;
        Font font{};
        bool fontLoaded = false;
        // PS2X_MENU_TEST="<seconds>:<keys>" opens the panel at that time and then feeds one key every 0.4 s
        // (u d l r, a = accept, b = back), for automated checks.
        double testAt = -1.0, testNext = 0.0;
        std::string testKeys;
        size_t testPos = 0;
        // Controls page: one row per PS2 button, then "reset to defaults" and "back".
        bool controls = false;
        int ctlSelected = 0;
        bool waiting = false;   // waiting for the key or controller button to map
        double waitStart = 0.0;
        unsigned char lastRaw[17] = {};
        ps2x_controls::Map map;
        // Cheats page: one row per cheat, then "back"
        bool cheats = false;
        int chtSelected = 0;
    };
    struct Ps2xCheat
    {
        int bit;
        const char *label, *help;
    };
    const Ps2xCheat kPs2xCheats[] = {
        {1, "UNLOCK EVERYTHING", "Every fighter, stage and gallery picture for the profile in use. A profile saved while it is on keeps them."},
        {2, "INFINITE HEALTH", "Player 1 (the left fighter) never runs out of health."},
        {32, "PLAYER 2 INFINITE HEALTH", "The fighter on the right never runs out of health: practise combos and finishers on them."},
        {4, "FULL MOMENTUM", "Player 1's momentum bar stays full, so Blazin' is always ready (right stick)."},
        {16, "TRAINING NUMBERS", "Shows both fighters' health, the cap it recovers to, and momentum at the top of the screen."},
        {8, "STORY SCENE SELECT", "The game's hidden debug Story mode: enter Story to pick the scene, money and language."},
    };
    constexpr int kPs2xCheatCount = 6, kPs2xCheatRows = kPs2xCheatCount + 1;
    constexpr int kPs2xCtlReset = ps2x_controls::ButtonCount, kPs2xCtlBack = ps2x_controls::ButtonCount + 1,
                  kPs2xCtlRows = ps2x_controls::ButtonCount + 2;

    // Raw controller state as 17 inputs (15 buttons, then the triggers), for mapping.
    bool ps2xMenuReadRaw(unsigned char out[17])
    {
        unsigned char b[15] = {};
        float a[6] = {0.f, 0.f, 0.f, 0.f, -1.f, -1.f};
        const bool ok = ps2xReadGlfwGamepadRaw(b, a, 0);
        for (int i = 0; i < 15; ++i)
            out[i] = ok ? b[i] : 0u;
        out[15] = ok && a[4] > 0.5f ? 1u : 0u;
        out[16] = ok && a[5] > 0.5f ? 1u : 0u;
        return ok;
    }
    Ps2xMenuState g_ps2xMenu;
    std::atomic<bool> g_ps2xMenuBlock{false};

    bool ps2xMenuEnvOff(const char *name)
    {
        const char *v = std::getenv(name);
        return v != nullptr && v[0] == '0';
    }

    // Copy the memory card folders (disc/mc0, disc/mc1) to saves_backup/<date and time>/ at every start, unless
    // they are the same as the newest backup, and keep the last 5. A crash while saving cannot then lose a record.
    bool ps2xSameTree(const std::filesystem::path &a, const std::filesystem::path &b)
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<fs::path> fa, fb;
        for (fs::recursive_directory_iterator it(a, ec), end; !ec && it != end; it.increment(ec))
            fa.push_back(fs::relative(it->path(), a, ec));
        for (fs::recursive_directory_iterator it(b, ec), end; !ec && it != end; it.increment(ec))
            fb.push_back(fs::relative(it->path(), b, ec));
        if (ec)
            return false;
        std::sort(fa.begin(), fa.end());
        std::sort(fb.begin(), fb.end());
        if (fa != fb)
            return false;
        for (const fs::path &rel : fa)
        {
            if (!fs::is_regular_file(a / rel, ec))
                continue;
            std::ifstream x(a / rel, std::ios::binary), y(b / rel, std::ios::binary);
            const std::string dx((std::istreambuf_iterator<char>(x)), std::istreambuf_iterator<char>());
            const std::string dy((std::istreambuf_iterator<char>(y)), std::istreambuf_iterator<char>());
            if (dx != dy)
                return false;
        }
        return true;
    }

    void ps2xMenuBackupSaves()
    {
        // not in automated test runs (their own memory card, or a scripted panel): they would push the player's real
        // backups out of the last 5
        if (std::getenv("PS2X_MC_ROOT") || std::getenv("PS2X_MENU_TEST"))
            return;
        namespace fs = std::filesystem;
        std::error_code ec;
        std::error_code q; // questions ("is it there?"): a "no" is not a failure, unlike `ec` for the copying
        const fs::path cards = "disc";
        bool any = false;
        for (const char *card : {"mc0", "mc1"})
            if (fs::is_directory(cards / card, q) && !fs::is_empty(cards / card, q))
                any = true;
        if (!any)
            return;
        const fs::path root = "saves_backup";
        std::vector<fs::path> old;
        for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec))
                old.push_back(it->path());
        std::sort(old.begin(), old.end());
        if (!old.empty())
        {
            bool same = true;
            for (const char *card : {"mc0", "mc1"})
                if (fs::exists(cards / card, q) || fs::exists(old.back() / card, q))
                    same = same && fs::exists(cards / card, q) && fs::exists(old.back() / card, q) &&
                           ps2xSameTree(cards / card, old.back() / card);
            if (same)
                return; // nothing changed since the last backup
        }
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::tm tmNow{};
#if defined(_WIN32)
        localtime_s(&tmNow, &now);
#else
        localtime_r(&now, &tmNow);
#endif
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tmNow);
        const fs::path dest = root / stamp;
        fs::create_directories(dest, ec);
        for (const char *card : {"mc0", "mc1"})
            if (fs::is_directory(cards / card, q) && !ec)
                fs::copy(cards / card, dest / card, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            std::fprintf(stderr, "[saves] backup to %s failed: %s\n", dest.string().c_str(), ec.message().c_str());
            return;
        }
        std::fprintf(stderr, "[saves] memory cards backed up to %s\n", dest.string().c_str());
        old.push_back(dest);
        while (old.size() > 5)
        {
            fs::remove_all(old.front(), ec);
            old.erase(old.begin());
        }
    }

    // The same for the settings: launcher.cfg and controls.cfg to settings_backup/<date and time>/ at every start
    // when either differs from the newest copy, the last 5 kept. Apart from the saves so that changing settings often
    // cannot push older save backups out.
    void ps2xMenuBackupSettings()
    {
        // not in automated test runs (their own memory card, or a scripted panel): they would push the player's real
        // backups out of the last 5
        if (std::getenv("PS2X_MC_ROOT") || std::getenv("PS2X_MENU_TEST"))
            return;
        namespace fs = std::filesystem;
        std::error_code ec;
        static const char *kFiles[] = {"launcher.cfg", "controls.cfg", "achievements.cfg"};
        const auto read = [](const fs::path &p, std::string &out)
        {
            std::ifstream in(p, std::ios::binary);
            if (!in)
                return false;
            out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
            return true;
        };
        bool any = false;
        std::error_code q; // questions ("is it there?"): a "no" is not a failure, unlike `ec` for the copying
        for (const char *f : kFiles)
            any = any || fs::is_regular_file(f, q);
        if (!any)
            return;
        const fs::path root = "settings_backup";
        std::vector<fs::path> old;
        for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_directory(ec))
                old.push_back(it->path());
        std::sort(old.begin(), old.end());
        if (!old.empty())
        {
            bool same = true;
            for (const char *f : kFiles)
            {
                std::string a, b;
                const bool ha = read(f, a), hb = read(old.back() / f, b);
                same = same && ha == hb && a == b;
            }
            if (same)
                return;
        }
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::tm tmNow{};
#if defined(_WIN32)
        localtime_s(&tmNow, &now);
#else
        localtime_r(&now, &tmNow);
#endif
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tmNow);
        const fs::path dest = root / stamp;
        fs::create_directories(dest, ec);
        for (const char *f : kFiles)
            if (fs::is_regular_file(f, q) && !ec)
                fs::copy_file(f, dest / f, fs::copy_options::overwrite_existing, ec);
        if (ec)
        {
            std::fprintf(stderr, "[settings] backup to %s failed: %s\n", dest.string().c_str(), ec.message().c_str());
            return;
        }
        std::fprintf(stderr, "[settings] settings and achievements backed up to %s\n", dest.string().c_str());
        old.push_back(dest);
        while (old.size() > 5)
        {
            fs::remove_all(old.front(), ec);
            old.erase(old.begin());
        }
    }

    void ps2xMenuLoad()
    {
        Ps2xMenuState &m = g_ps2xMenu;
        m.loaded = true;
        const char *r = std::getenv("PS2X_RENDERER");
        m.gpu = r != nullptr && std::string(r) == "gpu";
        if (const char *v = std::getenv("PS2X_GPU_SCALE"))
            m.now.scale = std::max(1, std::min(12, std::atoi(v)));
        m.now.aspect = ps2x_aspect::fromEnv(std::getenv("PS2X_ASPECT"));
        m.sharp = 3;
        if (const char *v = std::getenv("PS2X_GPU_TEXSHARP"))
            for (int i = 0; i < 5; ++i)
                if (std::string(v) == kPs2xMenuSharpEnv[i])
                    m.sharp = i;
        m.now.texhd = ps2xMenuEnvOff("PS2X_TEX_HD") ? 0 : 1;
        m.now.moviehd = ps2xMenuEnvOff("PS2X_MOVIE_HD") ? 0 : 1;
        m.now.movie60 = ps2xMenuEnvOff("PS2X_MOVIE_60") ? 0 : 1;
        if (const char *pr = std::getenv("PS2X_PROMPTS"))
            for (int i = 1; i < 3; ++i)
                if (std::string(pr) == kPs2xMenuPromptEnv[i])
                    m.now.prompts = i;
        const char *g = std::getenv("PS2X_SPU2_INTERP");
        m.sfx = (g != nullptr && (g[0] == 'g' || g[0] == 'G')) ? 1 : 0;
        const auto pct = [](const char *name)
        {
            const char *v = std::getenv(name);
            const int p = v ? std::atoi(v) : 100;
            return (p < 0 ? 0 : (p > 100 ? 100 : p)) / 10 * 10;
        };
        m.musicVol = pct("PS2X_VOL_MUSIC");
        m.sfxVol = pct("PS2X_VOL_SFX");
        g_ps2xVolMusic.store(m.musicVol, std::memory_order_relaxed);
        g_ps2xVolSfx.store(m.sfxVol, std::memory_order_relaxed);
        m.fps = !ps2xMenuEnvOff("PS2X_FPS_COUNTER") && std::getenv("PS2X_FPS_COUNTER") != nullptr;
        m.focusPause = !ps2xMenuEnvOff("PS2X_FOCUS_PAUSE");
        m.recording = std::getenv("PS2X_RECORDING") != nullptr && !ps2xMenuEnvOff("PS2X_RECORDING");
        m.skipIntro = !ps2xMenuEnvOff("PS2X_SKIP_INTRO") && std::getenv("PS2X_SKIP_INTRO") != nullptr;
        ps2xMenuBackupSaves();
        ps2xMenuBackupSettings();
        m.started = m.now;
        if (const char *t = std::getenv("PS2X_MENU_TEST"))
        {
            m.testAt = std::atof(t);
            if (const char *colon = std::strchr(t, ':'))
                m.testKeys = colon + 1;
        }
    }

    bool ps2xMenuFullscreen() { return IsWindowFullscreen(); }

    // launcher.cfg is shared with the launcher: keep its other lines, replace ours.
    void ps2xMenuSave()
    {
        // automated test runs (a menu key feed, or a test memory card) never change the player's settings
        if (std::getenv("PS2X_MENU_TEST") != nullptr || std::getenv("PS2X_MC_ROOT") != nullptr)
            return;
        const Ps2xMenuState &m = g_ps2xMenu;
        std::vector<std::pair<std::string, std::string>> lines;
        {
            std::ifstream in("launcher.cfg");
            std::string line;
            while (std::getline(in, line))
            {
                const size_t eq = line.find('=');
                if (eq != std::string::npos && eq > 0)
                    lines.emplace_back(line.substr(0, eq), line.substr(eq + 1));
            }
        }
        const auto set = [&lines](const char *key, int value)
        {
            for (auto &kv : lines)
                if (kv.first == key)
                {
                    kv.second = std::to_string(value);
                    return;
                }
            lines.emplace_back(key, std::to_string(value));
        };
        set("scale", m.now.scale);
        set("fullscreen", ps2xMenuFullscreen() ? 1 : 0);
        set("aspect", m.now.aspect);
        set("sharp", m.sharp);
        set("texhd", m.now.texhd);
        set("moviehd", m.now.moviehd);
        set("movie60", m.now.movie60);
        set("sfxgauss", m.sfx);
        set("prompts", m.now.prompts);
        set("vibration", ps2xRumbleLevel());
        set("musicvol", m.musicVol);
        set("sfxvol", m.sfxVol);
        set("fps", m.fps ? 1 : 0);
        set("focuspause", m.focusPause ? 1 : 0);
        set("recording", m.recording ? 1 : 0);
        set("skipintro", m.skipIntro ? 1 : 0);
        std::ofstream out("launcher.cfg", std::ios::trunc);
        for (const auto &kv : lines)
            out << kv.first << '=' << kv.second << '\n';
    }

    // Start the same program again with the chosen settings (unsaved game progress is lost).
    [[noreturn]] void ps2xMenuRestart()
    {
        const Ps2xMenuState &m = g_ps2xMenu;
        setenv("PS2X_GPU_SCALE", std::to_string(m.now.scale).c_str(), 1);
        const int screen = GetCurrentMonitor();
        setenv("PS2X_ASPECT", ps2x_aspect::env(m.now.aspect, GetMonitorWidth(screen), GetMonitorHeight(screen)).c_str(), 1);
        if (ps2x_aspect::wide(m.now.aspect)) setenv("PS2X_WIDESCREEN", "1", 1); else unsetenv("PS2X_WIDESCREEN");
        setenv("PS2X_GPU_TEXSHARP", kPs2xMenuSharpEnv[m.sharp], 1);
        if (m.now.texhd) unsetenv("PS2X_TEX_HD"); else setenv("PS2X_TEX_HD", "0", 1);
        if (m.now.moviehd) unsetenv("PS2X_MOVIE_HD"); else setenv("PS2X_MOVIE_HD", "0", 1);
        if (m.now.movie60) unsetenv("PS2X_MOVIE_60"); else setenv("PS2X_MOVIE_60", "0", 1);
        if (m.sfx) setenv("PS2X_SPU2_INTERP", "gauss", 1); else unsetenv("PS2X_SPU2_INTERP");
        if (m.now.prompts) setenv("PS2X_PROMPTS", kPs2xMenuPromptEnv[m.now.prompts], 1); else unsetenv("PS2X_PROMPTS");
        if (ps2xMenuFullscreen()) setenv("PS2X_FULLSCREEN", "1", 1); else unsetenv("PS2X_FULLSCREEN");
        setenv("PS2X_RUMBLE", std::to_string(ps2xRumbleLevel()).c_str(), 1);
        setenv("PS2X_VOL_MUSIC", std::to_string(m.musicVol).c_str(), 1);
        setenv("PS2X_VOL_SFX", std::to_string(m.sfxVol).c_str(), 1);
        setenv("PS2X_FPS_COUNTER", m.fps ? "1" : "0", 1);
        setenv("PS2X_FOCUS_PAUSE", m.focusPause ? "1" : "0", 1);
        setenv("PS2X_RECORDING", m.recording ? "1" : "0", 1);
        setenv("PS2X_SKIP_INTRO", m.skipIntro ? "1" : "0", 1);
        unsetenv("PS2X_MENU_TEST");
        unsetenv("PS2X_TEX_DUMP"); // capture is for one run only
        std::vector<std::string> args;
#if defined(_WIN32)
        // Windows joins the arguments into one command line without quoting them, so quote each one here.
        for (int i = 0; i < __argc; ++i)
            args.push_back(std::string("\"") + __argv[i] + "\"");
#else
        {
            std::ifstream in("/proc/self/cmdline", std::ios::binary);
            std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            size_t at = 0;
            while (at < all.size())
            {
                const size_t end = all.find('\0', at);
                args.push_back(all.substr(at, end == std::string::npos ? std::string::npos : end - at));
                if (end == std::string::npos)
                    break;
                at = end + 1;
            }
        }
#endif
        std::vector<char *> argv;
        for (std::string &a : args)
            argv.push_back(a.data());
        argv.push_back(nullptr);
        std::fprintf(stderr, "[menu] restarting with the new settings\n");
        std::fflush(nullptr);
#if defined(_WIN32)
        char *self = nullptr;
        _get_pgmptr(&self);
        if (!args.empty())
            _execv(self ? self : __argv[0], argv.data());
#else
        if (!args.empty())
            execv("/proc/self/exe", argv.data());
#endif
        std::perror("[menu] restart failed");
        std::_Exit(1);
    }

    void ps2xMenuText(const char *s, float x, float y, float size, Color color)
    {
        DrawTextEx(g_ps2xMenu.font, s, Vector2{x, y}, size, size * 0.04f, color);
    }

    float ps2xMenuTextWidth(const char *s, float size)
    {
        return MeasureTextEx(g_ps2xMenu.font, s, size, size * 0.04f).x;
    }

    void ps2xMenuSlab(float x, float y, float w, float h, float skew, Color top, Color bottom)
    {
        const Vector2 a{x + skew, y}, b{x + w + skew, y}, c{x + w, y + h}, d{x, y + h};
        DrawTriangle(a, d, c, bottom);
        DrawTriangle(a, c, b, top);
    }

    void ps2xMenuLoadFont(int size)
    {
        Ps2xMenuState &m = g_ps2xMenu;
        m.fontLoaded = true;
        m.font = GetFontDefault();
        static const char *kFonts[] = {
            "/usr/share/fonts/google-noto/NotoSans-Black.ttf",
            "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
            "/usr/share/fonts/open-sans/OpenSans-ExtraBold.ttf",
            "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf",
            "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
            "C:/Windows/Fonts/segoeuib.ttf",
            "C:/Windows/Fonts/arialbd.ttf",
            "C:/Windows/Fonts/tahomabd.ttf",
            "C:/Windows/Fonts/verdanab.ttf",
        };
        for (const char *path : kFonts)
            if (FileExists(path))
            {
                Font f = LoadFontEx(path, size, nullptr, 0);
                if (f.texture.id != 0)
                {
                    SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                    m.font = f;
                    return;
                }
            }
    }
}

bool ps2xMenuBlocksInput() { return g_ps2xMenuBlock.load(std::memory_order_relaxed); }
bool ps2xMenuQuitRequested() { return g_ps2xMenu.quit; }

// Main thread, once per displayed frame, before drawing.
// ---- achievements ---------------------------------------------------------------------------------------------
// Judged from the fight numbers Pad.cpp publishes every frame: g_ps2xTraining (player 1 health, maximum, cap,
// momentum, then player 2's) and g_ps2xFight (both fighters, the match type, player 1's Blazin' state), from player
// 1's side. A fight starts when both fighters have health and a recovery cap; it is won when player 2's health and
// cap are both 0 (knocked out or pinned) and lost when player 1's are. A fight with the health or momentum cheats on
// does not count. Kept in achievements.cfg ("wins=N", "<id>=<unix time unlocked>"); automated test runs
// (PS2X_MC_ROOT or PS2X_MENU_TEST set) keep them in memory only.
namespace
{
    struct Ps2xAchievement
    {
        const char *id, *name, *desc;
        int lo, hi; // the fighter IDs it is about (player 2 for the Story wins, player 1 for Blazin'), -1 for none
    };
    // fighter IDs: the game's fighter table at 0x27E100 (a few fighters have more than one entry, for outfits)
    const Ps2xAchievement kPs2xAchievements[] = {
        {"story_drake", "DRAKE DROPPED", "Beat Drake in Story mode.", 14, 14},
        {"story_steel", "STEEL BENT", "Beat Steel in Story mode.", 13, 13},
        {"story_dmob", "D-MOB'S DOWN", "Beat D-Mob in Story mode.", 35, 36},
        {"story_pockets", "PICKED POCKETS", "Beat Pockets in Story mode.", 28, 28},
        {"story_snowman", "MELTED", "Beat Snowman in Story mode.", 29, 29},
        {"story_house", "HOUSE CLEANED", "Beat House in Story mode.", 30, 30},
        {"story_methodman", "METHOD BROKEN", "Beat Method Man in Story mode.", 37, 37},
        {"story_redman", "RED ALERT", "Beat Redman in Story mode.", 38, 38},
        {"story_nore", "N.O.R.E. NO MORE", "Beat N.O.R.E. in Story mode.", 39, 39},
        {"story_ludacris", "LUDICROUS", "Beat Ludacris in Story mode.", 40, 41},
        {"story_dmx", "DOG DAYS", "Beat DMX in Story mode.", 42, 42},
        {"story_keithmurray", "MURRAY'S MOMENT", "Beat Keith Murray in Story mode.", 43, 43},
        {"story_wc", "WEST COAST DOWN", "Beat WC in Story mode.", 44, 44},
        {"story_capone", "CAPONE CAUGHT", "Beat Capone in Story mode.", 45, 45},
        {"story_ghostface", "GHOST BUSTED", "Beat Ghostface Killah in Story mode.", 46, 46},
        {"story_scarface", "FACE OFF", "Beat Scarface in Story mode.", 47, 47},
        {"blazin_briggs", "BRIGGS IS BLAZIN'", "Land a Blazin' move as Briggs.", 0, 2},
        {"blazin_tank", "TANK IS BLAZIN'", "Land a Blazin' move as Tank.", 3, 5},
        {"blazin_proof", "PROOF IS BLAZIN'", "Land a Blazin' move as Proof.", 6, 8},
        {"blazin_spider", "SPIDER IS BLAZIN'", "Land a Blazin' move as Spider.", 9, 11},
        {"danger_win", "NEVER SAY DIE", "Win a fight while you're in danger.", -1, -1},
        {"story_complete", "THE TOP OF THE CARD", "Beat Story mode: take down D-Mob in the Def Jam tournament.", -1, -1},
        {"gf_changed", "NEW GIRL", "In Story, pick the new girl in a girl fight and win.", -1, -1},
        {"gf_loyal", "RIDE OR DIE", "Beat Story mode without changing girlfriends, defending her at least once.", -1, -1},
    };
    constexpr int kPs2xAchievementCount = static_cast<int>(sizeof(kPs2xAchievements) / sizeof(kPs2xAchievements[0]));

    struct Ps2xAchState
    {
        bool loaded = false;
        std::unordered_map<std::string, long long> unlocked; // id -> unix time
        int wins = 0;
        // Stats (fights without the health / momentum cheats, from player 1's side): losses, the current and best
        // winning streaks, wins by pin and by knockout, Blazin' moves landed, seconds fought, and wins per fighter
        // (by the fighter's first ID, see ps2xFighterName)
        int losses = 0, streak = 0, bestStreak = 0, pinWins = 0, koWins = 0, subWins = 0, blazinMoves = 0;
        long long fightTime = 0;
        std::map<int, int> winsWith;
        double outAt = -1.0; // when somebody's health was gone for good (the game writes how a moment later)
        // Story girlfriends, per story fighter (Briggs, Tank, Proof, Spider): the story fighter last seen in a Story
        // fight, each one's girlfriend (Deja to start with), whether they never changed, and how many girl fights
        // they defended her in; reset when their Story is beaten
        int hero = -1;
        int gf[4] = {54, 54, 54, 54};
        bool loyal[4] = {true, true, true, true};
        int defended[4] = {0, 0, 0, 0};
        // the fight being watched
        bool inFight = false;
        std::array<int, 5> match = {}; // who is in it
        bool hit = false;              // somebody has lost health
        double fightSecs = 0.0, lastT = -1.0, outOfFight = 0.0;
        bool cheated = false;
        // Blazin' (player 1): the state seen last frame, and player 2's health over the last 2 s (a sample every 0.25 s)
        int blaze = 0;
        float lastMomentum = 0.0f;
        float p2Hist[8] = {};
        int p2HistN = 0;
        double p2SampleAt = 0.0;
        bool blazeScored = false;
        // pop-ups still to show
        std::vector<int> toasts;
        double toastUntil = 0.0;
        // the F1 panel's ACHIEVEMENTS page
        bool page = false;
    };
    Ps2xAchState g_ps2xAch;

    bool ps2xAchTestRun()
    {
        return std::getenv("PS2X_MC_ROOT") != nullptr || std::getenv("PS2X_MENU_TEST") != nullptr;
    }

    // The game's fighter table (0x27E100): a fighter's name, and the first ID of that fighter (some have two or three
    // entries, for outfits). Kept in step with tools/launcher/launcher.cpp (Stats page).
    const char *ps2xFighterName(int id, int *first = nullptr)
    {
        struct Span { int lo, hi; const char *name; };
        static const Span kNames[] = {
            {0, 2, "Briggs"}, {3, 5, "Tank"}, {6, 8, "Proof"}, {9, 11, "Spider"}, {12, 12, "Cruz"}, {13, 13, "Steel"},
            {14, 14, "Drake"}, {15, 15, "Dan G"}, {16, 16, "Arii"}, {17, 17, "Masa"}, {18, 19, "Peewee"}, {20, 21, "Ruffneck"},
            {22, 22, "Chukklez"}, {23, 23, "Iceberg"}, {24, 24, "Nyne"}, {25, 26, "Sketch"}, {27, 27, "Moses"}, {28, 28, "Pockets"},
            {29, 29, "Snowman"}, {30, 30, "House"}, {31, 31, "Headache"}, {32, 32, "Zaheer"}, {33, 34, "Razor"}, {35, 36, "D-Mob"},
            {37, 37, "Method Man"}, {38, 38, "Redman"}, {39, 39, "N.O.R.E."}, {40, 41, "Ludacris"}, {42, 42, "DMX"},
            {43, 43, "Keith Murray"}, {44, 44, "WC"}, {45, 45, "Capone"}, {46, 46, "Ghostface Killah"}, {47, 47, "Scarface"},
            {48, 48, "Funkmaster Flex"}, {49, 49, "Joe Budden"}, {50, 51, "Manny"}, {52, 52, "Omar"}, {53, 53, "Deebo"},
            {54, 54, "Deja"}, {55, 55, "T'ai"}, {56, 56, "Opal"}, {57, 57, "Penny"}, {58, 58, "Carla"}};
        for (const Span &sp : kNames)
            if (id >= sp.lo && id <= sp.hi)
            {
                if (first)
                    *first = sp.lo;
                return sp.name;
            }
        if (first)
            *first = id;
        return "Unknown";
    }

    void ps2xAchLoad()
    {
        Ps2xAchState &a = g_ps2xAch;
        a.loaded = true;
        std::ifstream in("achievements.cfg");
        std::string line;
        while (std::getline(in, line))
        {
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = line.substr(0, eq);
            const long long value = std::atoll(line.c_str() + eq + 1);
            if (key == "wins")
                a.wins = static_cast<int>(value);
            else if (key == "st_losses") a.losses = static_cast<int>(value);
            else if (key == "st_streak") a.streak = static_cast<int>(value);
            else if (key == "st_best") a.bestStreak = static_cast<int>(value);
            else if (key == "st_pins") a.pinWins = static_cast<int>(value);
            else if (key == "st_kos") a.koWins = static_cast<int>(value);
            else if (key == "st_subs") a.subWins = static_cast<int>(value);
            else if (key == "st_blazin") a.blazinMoves = static_cast<int>(value);
            else if (key == "st_time") a.fightTime = value;
            else if (key.compare(0, 3, "wb_") == 0) a.winsWith[std::atoi(key.c_str() + 3)] = static_cast<int>(value);
            else if (key == "hero")
                a.hero = static_cast<int>(value) >= 0 && value < 4 ? static_cast<int>(value) : -1;
            else if (key.size() == 4 && (key.compare(0, 3, "gf_") == 0 || key.compare(0, 3, "ly_") == 0 || key.compare(0, 3, "df_") == 0) &&
                     key[3] >= '0' && key[3] <= '3')
            {
                const int h = key[3] - '0';
                if (key[0] == 'g')
                    a.gf[h] = static_cast<int>(value);
                else if (key[0] == 'l')
                    a.loyal[h] = value != 0;
                else
                    a.defended[h] = static_cast<int>(value);
            }
            else
                for (const Ps2xAchievement &ach : kPs2xAchievements)
                    if (key == ach.id)
                        a.unlocked[key] = value;
        }
    }

    void ps2xAchSave()
    {
        const Ps2xAchState &a = g_ps2xAch;
        if (ps2xAchTestRun())
            return;
        std::ofstream out("achievements.cfg.tmp", std::ios::trunc);
        if (!out)
            return;
        out << "wins=" << a.wins << "\n";
        out << "st_losses=" << a.losses << "\nst_streak=" << a.streak << "\nst_best=" << a.bestStreak << "\nst_pins=" << a.pinWins
            << "\nst_kos=" << a.koWins << "\nst_subs=" << a.subWins << "\nst_blazin=" << a.blazinMoves << "\nst_time=" << a.fightTime << "\n";
        for (const auto &w : a.winsWith)
            out << "wb_" << w.first << "=" << w.second << "\n";
        out << "hero=" << a.hero << "\n";
        for (int h = 0; h < 4; ++h)
            out << "gf_" << h << "=" << a.gf[h] << "\nly_" << h << "=" << (a.loyal[h] ? 1 : 0) << "\ndf_" << h << "=" << a.defended[h] << "\n";
        for (const Ps2xAchievement &ach : kPs2xAchievements)
        {
            const auto it = a.unlocked.find(ach.id);
            if (it != a.unlocked.end())
                out << ach.id << "=" << it->second << "\n";
        }
        out.close();
        std::error_code ec;
        std::filesystem::rename("achievements.cfg.tmp", "achievements.cfg", ec);
    }

    void ps2xAchUnlock(const char *id)
    {
        Ps2xAchState &a = g_ps2xAch;
        if (a.unlocked.count(id))
            return;
        a.unlocked[id] = static_cast<long long>(std::time(nullptr));
        for (int i = 0; i < kPs2xAchievementCount; ++i)
            if (std::strcmp(kPs2xAchievements[i].id, id) == 0)
            {
                if (!ps2xMenuEnvOff("PS2X_ACH_TOASTS") && !g_ps2xMenu.recording) // "Achievement pop-ups" / recording mode
                    a.toasts.push_back(i);
                std::fprintf(stderr, "[achievements] unlocked: %s\n", kPs2xAchievements[i].name);
            }
        ps2xAchSave();
    }

    // the achievement whose ID begins with `prefix` and covers fighter `id`, or nullptr
    const char *ps2xAchFor(const char *prefix, int id)
    {
        for (const Ps2xAchievement &ach : kPs2xAchievements)
            if (std::strncmp(ach.id, prefix, std::strlen(prefix)) == 0 && id >= ach.lo && id <= ach.hi)
                return ach.id;
        return nullptr;
    }

    // Player 1's Blazin' (state 2 while "BLAZIN'!!" shows). Running out unused ends it with the bar at 60; a Blazin'
    // move uses the whole bar and either knocks out an opponent who is in danger or does massive damage. So a move
    // counts when Blazin' ends with the bar well under 60, or when player 2 is knocked out or loses over a third of
    // their health within 2 s while Blazin' is on.
    void ps2xAchBlazin(Ps2xAchState &a, const float *v, double t, bool cheats)
    {
        const int state = g_ps2xFight[3].load(std::memory_order_relaxed);
        const int fighter = g_ps2xFight[0].load(std::memory_order_relaxed);
        const bool on = state == 2;
        if (on && a.blaze != 2)
        {
            a.blazeScored = false;
            a.p2HistN = 0;
            a.p2SampleAt = 0.0;
        }
        bool landed = false;
        const char *why = "";
        if (on)
        {
            if (t >= a.p2SampleAt)
            {
                a.p2SampleAt = t + 0.25;
                for (int i = 7; i > 0; --i)
                    a.p2Hist[i] = a.p2Hist[i - 1];
                a.p2Hist[0] = v[4];
                a.p2HistN = std::min(a.p2HistN + 1, 8);
            }
            float high = v[4];
            for (int i = 0; i < a.p2HistN; ++i)
                high = std::max(high, a.p2Hist[i]);
            if (v[4] <= 0.5f && v[6] <= 0.5f)
                landed = true, why = "opponent knocked out";
            else if (v[5] > 0.0f && high - v[4] > v[5] / 3.0f)
                landed = true, why = "massive damage";
        }
        else if (a.blaze == 2)
        {
            std::fprintf(stderr, "[achievements] Blazin' ended (momentum %.0f -> %.0f, fighter %d)\n", a.lastMomentum, v[3], fighter);
            if (a.lastMomentum < 45.0f || v[3] < 45.0f)
                landed = true, why = "bar used up";
        }
        if (landed && !a.blazeScored)
        {
            a.blazeScored = true;
            std::fprintf(stderr, "[achievements] Blazin' move (%s, fighter %d%s)\n", why, fighter, cheats ? ", cheats on: not counted" : "");
            if (!cheats)
            {
                ++a.blazinMoves;
                if (const char *id = ps2xAchFor("blazin_", fighter))
                    ps2xAchUnlock(id);
            }
        }
        a.blaze = state;
        a.lastMomentum = v[3];
    }

    // A Story fight's result: the story fighter (fighter IDs 0-11, three outfits each), the girl fights and the end.
    // Girl fights (both sides one of the girls, IDs 54 Deja, 55 T'ai, 56 Opal, 57 Penny, 58 Carla) let you play as
    // your girlfriend or the new girl: winning as the new girl makes her your girlfriend. Beating D-Mob (35, 36) in
    // Story is the end of the story.
    void ps2xAchStory(Ps2xAchState &a, int p1, int p2, bool won)
    {
        const auto girl = [](int id) { return id >= 54 && id <= 58; };
        if (p1 >= 0 && p1 <= 11)
        {
            if (a.hero != p1 / 3)
                std::fprintf(stderr, "[achievements] story fighter %d\n", p1 / 3);
            a.hero = p1 / 3;
        }
        if (a.hero < 0)
            return;
        const int h = a.hero;
        if (p1 >= 0 && p1 <= 11 && (p2 == 18 || p2 == 19))
        {
            // everyone's Story opens with Peewee (the team tournament, where he returns, is Manny's): a new run, so forget what
            // happened to the girlfriend in a run that was dropped
            a.gf[h] = 54;
            a.loyal[h] = true;
            a.defended[h] = 0;
            ps2xAchSave();
            return;
        }
        if (girl(p1) && girl(p2))
        {
            const bool asGirlfriend = p1 == a.gf[h];
            std::fprintf(stderr, "[achievements] girl fight %s as %s (%d vs %d, girlfriend %d)\n", won ? "won" : "lost",
                         asGirlfriend ? "the girlfriend" : "the new girl", p1, p2, a.gf[h]);
            if (won && asGirlfriend)
                ++a.defended[h];
            else if (won)
            {
                a.gf[h] = p1;
                a.loyal[h] = false;
                ps2xAchUnlock("gf_changed");
            }
            else if (asGirlfriend)
            {
                // she lost the fight for you: the new girl takes her place (not by your choice, so no New Girl,
                // but it is a change of girlfriend for Ride or Die)
                a.gf[h] = p2;
                a.loyal[h] = false;
            }
            ps2xAchSave();
            return;
        }
        if (won && (p2 == 35 || p2 == 36))
        {
            std::fprintf(stderr, "[achievements] Story beaten (story fighter %d, %s, girl fights defended %d)\n", h,
                         a.loyal[h] ? "never changed girlfriends" : "changed girlfriends", a.defended[h]);
            ps2xAchUnlock("story_complete");
            if (a.loyal[h] && a.defended[h] > 0)
                ps2xAchUnlock("gf_loyal");
            a.gf[h] = 54; // the next run of this fighter's Story starts over
            a.loyal[h] = true;
            a.defended[h] = 0;
            ps2xAchSave();
        }
    }

    // once a frame, from ps2xMenuUpdate; `paused` while the panel is open or the game is paused in the background
    void ps2xAchUpdate(double t, bool paused)
    {
        Ps2xAchState &a = g_ps2xAch;
        if (!a.loaded)
            ps2xAchLoad();
        const double dt = a.lastT < 0.0 ? 0.0 : std::min(0.25, t - a.lastT);
        a.lastT = t;
        float v[8];
        for (int i = 0; i < 8; ++i)
            v[i] = g_ps2xTraining[i].load(std::memory_order_relaxed);
        const bool valid = v[1] >= 50.0f && v[1] <= 1000.0f && v[5] >= 50.0f && v[5] <= 1000.0f;
        static const bool s_wide = [] { const char *w = std::getenv("PS2X_WIDESCREEN"); return w && w[0] == '1'; }();
        const bool hud = !s_wide || g_ps2xInFight.load(std::memory_order_relaxed);
        const int cheats = g_ps2xCheats.load(std::memory_order_relaxed);
        const bool fightCheats = (cheats & (2 | 4 | 32)) != 0;

        // The fighters of all four slots and the match type. The numbers also look like a fight in the menus, so when
        // these change it is the next fight, which starts over below
        const std::array<int, 5> match = {g_ps2xFight[0].load(std::memory_order_relaxed), g_ps2xFight[1].load(std::memory_order_relaxed),
                                          g_ps2xFight[2].load(std::memory_order_relaxed), g_ps2xFight[7].load(std::memory_order_relaxed),
                                          g_ps2xFight[8].load(std::memory_order_relaxed)};
        if (a.inFight && match != a.match)
            a.inFight = false;
        if (!a.inFight)
        {
            bool others = true; // players 3 and 4 too, when there are any (their slots keep the last team fight's numbers)
            for (int i = 0; i < 2; ++i)
                others = others && (g_ps2xFight[7 + i].load(std::memory_order_relaxed) < 0 ||
                                    (g_ps2xOthers[i * 3].load(std::memory_order_relaxed) > 0.5f &&
                                     g_ps2xOthers[i * 3 + 1].load(std::memory_order_relaxed) >= 50.0f));
            if (valid && hud && others && v[0] > 0.5f && v[2] > 0.5f && v[4] > 0.5f && v[6] > 0.5f)
            {
                a.inFight = true;
                a.match = match;
                a.hit = false;
                a.outAt = -1.0;
                a.fightSecs = 0.0;
                a.outOfFight = 0.0;
                a.cheated = fightCheats;
                a.blaze = 0;
                a.blazeScored = false;
            }
            return;
        }
        if (!valid)
        {
            a.inFight = false; // left the fight (quit, restart)
            return;
        }
        if (!hud)
        {
            // widescreen tells the fight HUD apart: away from it for long means the fight was left
            a.outOfFight += dt;
            if (a.outOfFight > 5.0)
                a.inFight = false;
            return;
        }
        a.outOfFight = 0.0;
        a.hit = a.hit || v[0] < v[1] - 0.5f || v[4] < v[5] - 0.5f; // the time runs from the first hit, not in the menus
        if (!paused && a.hit)
            a.fightSecs += dt;
        a.cheated = a.cheated || fightCheats;
        ps2xAchBlazin(a, v, t, a.cheated);
        // Each fighter's slot: 0 is player 1, and player 2 is a partner in the Story team fights
        const int fighters = g_ps2xFight[6].load(std::memory_order_relaxed);
        const bool partner = fighters > 2 && g_ps2xFight[9].load(std::memory_order_relaxed) == 1;
        bool out[4] = {v[0] <= 0.5f && v[2] <= 0.5f, v[4] <= 0.5f && v[6] <= 0.5f, false, false};
        for (int i = 0; i < 2; ++i)
            out[2 + i] = g_ps2xFight[7 + i].load(std::memory_order_relaxed) >= 0 &&
                         g_ps2xOthers[i * 3].load(std::memory_order_relaxed) <= 0.5f &&
                         g_ps2xOthers[i * 3 + 1].load(std::memory_order_relaxed) >= 50.0f && // (0: not set up yet)
                         g_ps2xOthers[i * 3 + 2].load(std::memory_order_relaxed) <= 0.5f;
        const bool p1Out = out[0] || (partner && out[1]);
        const bool p2Out = (!partner && out[1]) || out[2] || out[3];
        if (!p2Out && !p1Out)
        {
            a.outAt = -1.0;
            return;
        }
        const int how = g_ps2xFight[4].load(std::memory_order_relaxed);
        if (a.outAt < 0.0)
            a.outAt = t;
        if (how == 0 && t - a.outAt < 2.0)
            return;
        a.inFight = false;
        const int p1 = g_ps2xFight[0].load(std::memory_order_relaxed), p2 = g_ps2xFight[1].load(std::memory_order_relaxed);
        const bool story = g_ps2xFight[2].load(std::memory_order_relaxed) == 2;
        // with 3 or 4 fighters player 2 may be a team mate, or down while the fight goes on: only one-on-one counts
        if (!story && fighters > 2)
        {
            std::fprintf(stderr, "[achievements] a match with %d fighters: not counted\n", fighters);
            return;
        }
        const bool danger = v[0] <= 0.5f && v[2] > 0.5f; // player 1's health gone, the cap not: in danger
        std::fprintf(stderr, "[achievements] fight %s after %.0f s (%s, fighters %d vs %d%s%s)\n", p2Out && !p1Out ? "won" : "lost",
                     a.fightSecs, story ? "Story" : "not Story", p1, p2, danger ? ", in danger" : "", a.cheated ? ", cheats on: not counted" : "");
        const bool won = p2Out && !p1Out;
        if (story && !a.cheated)
            ps2xAchStory(a, p1, p2, won);
        if (a.cheated)
            return;
        a.fightTime += static_cast<long long>(a.fightSecs);
        if (!won)
        {
            ++a.losses;
            a.streak = 0;
            ps2xAchSave();
            return;
        }
        ++a.wins;
        a.bestStreak = std::max(a.bestStreak, ++a.streak);
        ++((how & 0x10) ? a.pinWins : (how & 0x08) ? a.subWins : a.koWins);
        {
            int first = p1;
            ps2xFighterName(p1, &first);
            ++a.winsWith[first];
        }
        std::fprintf(stderr, "[achievements] won by %s (streak %d)\n", (how & 0x10) ? "pin" : (how & 0x08) ? "submission" : "knockout", a.streak);
        if (danger)
            ps2xAchUnlock("danger_win");
        if (story)
            for (int i = partner ? 2 : 1; i < fighters; ++i) // everyone on the other side
            {
                const int foe = i == 1 ? p2 : g_ps2xFight[5 + i].load(std::memory_order_relaxed);
                if (const char *id = ps2xAchFor("story_", foe))
                    ps2xAchUnlock(id);
            }
        ps2xAchSave();
    }

    // a pop-up at the top for each new achievement, 5 seconds each
    void ps2xAchDrawToast(float sw, float u, double t)
    {
        Ps2xAchState &a = g_ps2xAch;
        if (a.toasts.empty())
            return;
        if (a.toastUntil <= 0.0)
            a.toastUntil = t + 5.0;
        if (t >= a.toastUntil)
        {
            a.toasts.erase(a.toasts.begin());
            a.toastUntil = 0.0;
            return;
        }
        const Ps2xAchievement &ach = kPs2xAchievements[a.toasts.front()];
        const float s1 = 22.0f * u, s2 = 34.0f * u, s3 = 20.0f * u;
        const float w = std::max({ps2xMenuTextWidth("ACHIEVEMENT UNLOCKED", s1), ps2xMenuTextWidth(ach.name, s2), ps2xMenuTextWidth(ach.desc, s3)}) + 60.0f * u;
        const float h = s1 + s2 + s3 + 46.0f * u;
        const float x = (sw - w) * 0.5f, y = 70.0f * u;
        const float fade = static_cast<float>(std::min(1.0, std::min(t - (a.toastUntil - 5.0), a.toastUntil - t) / 0.3));
        const unsigned char alpha = static_cast<unsigned char>(235.0f * std::clamp(fade, 0.0f, 1.0f));
        DrawRectangleRounded(Rectangle{x, y, w, h}, 0.18f, 8, Color{16, 14, 10, alpha});
        DrawRectangleRoundedLines(Rectangle{x, y, w, h}, 0.18f, 8, Color{240, 200, 60, alpha});
        ps2xMenuText("ACHIEVEMENT UNLOCKED", (sw - ps2xMenuTextWidth("ACHIEVEMENT UNLOCKED", s1)) * 0.5f, y + 12.0f * u, s1, Color{240, 200, 60, alpha});
        ps2xMenuText(ach.name, (sw - ps2xMenuTextWidth(ach.name, s2)) * 0.5f, y + 18.0f * u + s1, s2, Color{255, 255, 255, alpha});
        ps2xMenuText(ach.desc, (sw - ps2xMenuTextWidth(ach.desc, s3)) * 0.5f, y + 26.0f * u + s1 + s2, s3, Color{220, 220, 225, alpha});
    }

    void ps2xAchDrawPage(float sw, float sh, float uPanel)
    {
        const float u = std::min(uPanel, sw / 1820.0f); // the two columns fit small windows too
        const Ps2xAchState &a = g_ps2xAch;
        // two columns
        const int perCol = (kPs2xAchievementCount + 1) / 2;
        const float colW = 860.0f * u, gap = 30.0f * u, rowH = 56.0f * u;
        const float x0 = (sw - (2.0f * colW + gap)) * 0.5f;
        const float top = (sh - (perCol * rowH + 190.0f * u)) * 0.5f;
        const char *title = "ACHIEVEMENTS";
        ps2xMenuText(title, (sw - ps2xMenuTextWidth(title, 64.0f * u)) * 0.5f, top, 64.0f * u, Color{240, 200, 60, 255});
        char sub[160];
        std::snprintf(sub, sizeof(sub), "%d of %d unlocked     won %d, lost %d     best streak %d     pins %d, knockouts %d, submissions %d",
                      static_cast<int>(a.unlocked.size()), kPs2xAchievementCount, a.wins, a.losses, a.bestStreak, a.pinWins, a.koWins, a.subWins);
        ps2xMenuText(sub, (sw - ps2xMenuTextWidth(sub, 24.0f * u)) * 0.5f, top + 74.0f * u, 24.0f * u, Color{215, 215, 220, 255});
        const float y0 = top + 116.0f * u;
        for (int i = 0; i < kPs2xAchievementCount; ++i)
        {
            const Ps2xAchievement &ach = kPs2xAchievements[i];
            const bool got = a.unlocked.count(ach.id) != 0;
            const float x = x0 + (i / perCol) * (colW + gap), y = y0 + (i % perCol) * rowH;
            ps2xMenuSlab(x, y, colW, rowH - 8.0f * u, 12.0f * u, got ? Color{60, 48, 14, 230} : Color{30, 30, 34, 215}, Color{12, 12, 14, 230});
            ps2xMenuText(ach.name, x + 24.0f * u, y + 5.0f * u, 24.0f * u, got ? Color{255, 225, 120, 255} : Color{170, 170, 175, 255});
            ps2xMenuText(ach.desc, x + 24.0f * u, y + 29.0f * u, 16.0f * u, got ? Color{235, 230, 215, 255} : Color{150, 150, 155, 255});
            const char *state = got ? "UNLOCKED" : "LOCKED";
            ps2xMenuText(state, x + colW - 26.0f * u - ps2xMenuTextWidth(state, 20.0f * u), y + 14.0f * u, 20.0f * u,
                         got ? Color{120, 230, 120, 255} : Color{130, 130, 135, 255});
        }
        const char *help = "Counted from player 1's side; fights with the health or momentum cheats on do not count.     Circle / Backspace: back";
        ps2xMenuText(help, (sw - ps2xMenuTextWidth(help, 19.0f * u)) * 0.5f, y0 + perCol * rowH + 10.0f * u, 19.0f * u, Color{230, 220, 190, 220});
    }
}

void ps2xMenuUpdate()
{
    Ps2xMenuState &m = g_ps2xMenu;
    if (!m.loaded)
        ps2xMenuLoad();
    const double t = GetTime();
    {
        // PS2X_PERF_LOG: frame pacing, once a second: how many frames came late (over 20 ms and over 33 ms after the
        // one before, i.e. a refresh or two missed) and the longest gap. The averages in [perf] hide these hitches.
        static const bool s_pace = std::getenv("PS2X_PERF_LOG") != nullptr;
        static double s_last = -1.0, s_since = 0.0, s_max = 0.0;
        static int s_frames = 0, s_late = 0, s_veryLate = 0;
        if (s_pace)
        {
            if (s_last >= 0.0)
            {
                const double gap = t - s_last;
                ++s_frames;
                s_late += gap > 0.020 ? 1 : 0;
                s_veryLate += gap > 0.0335 ? 1 : 0;
                s_max = std::max(s_max, gap);
            }
            else
                s_since = t;
            s_last = t;
            if (t - s_since >= 1.0)
            {
                std::fprintf(stderr, "[pace] frames=%d late(>20ms)=%d very_late(>33ms)=%d longest=%.1fms\n", s_frames, s_late, s_veryLate, s_max * 1000.0);
                s_since = t;
                s_frames = s_late = s_veryLate = 0;
                s_max = 0.0;
            }
        }
    }
    ps2xAchUpdate(t, m.open || m.focusPaused);
    {
        // slowdown notes (tools/perf/ps2x_slowdown.cpp): from the first hit until somebody has won
        const Ps2xAchState &a = g_ps2xAch;
        const int fight[3] = {g_ps2xFight[2].load(std::memory_order_relaxed), g_ps2xFight[6].load(std::memory_order_relaxed),
                              g_ps2xFight[3].load(std::memory_order_relaxed)};
        const bool on = a.inFight && g_ps2xFight[4].load(std::memory_order_relaxed) == 0;
        ps2xSlowTick(t, on, on && a.hit && a.outAt < 0.0 && !m.open && !m.focusPaused, a.outOfFight == 0.0, a.fightSecs, fight,
                     GetRenderWidth(), GetRenderHeight());
    }
    {
        // PS2X_HIDE_CURSOR (on unless "0"): no mouse pointer over the game in full screen; moving the mouse shows
        // it again for 2 s
        static const bool s_hide = !ps2xMenuEnvOff("PS2X_HIDE_CURSOR");
        static double s_moved = -10.0;
        static bool s_hidden = false;
        const Vector2 d = GetMouseDelta();
        if (d.x != 0.0f || d.y != 0.0f)
            s_moved = t;
        // recording mode: hidden in a window too, and moving the mouse does not bring it back (except in the panel)
        const bool want = m.recording ? !m.open : (s_hide && ps2xMenuFullscreen() && t - s_moved > 2.0);
        if (want != s_hidden)
        {
            if (want)
                HideCursor();
            else
                ShowCursor();
            s_hidden = want;
        }
    }

    uint16_t pad = 0;
    float lx = 0.f, ly = 0.f, rx = 0.f, ry = 0.f;
    if (!ps2xReadGlfwGamepad(pad, lx, ly, rx, ry))
        pad = 0;
    const uint16_t pressed = static_cast<uint16_t>(pad & ~m.lastPad);
    m.lastPad = pad;

    char testKey = 0;
    bool toggle = IsKeyPressed(KEY_F1) || ((pad & 0x0006u) == 0x0006u && (pressed & 0x0006u) != 0u); // L3 + R3
    if (m.testAt >= 0.0 && t >= m.testAt)
    {
        if (!m.open && m.testPos == 0 && m.testNext == 0.0)
        {
            toggle = true;
            m.testNext = t + 0.4;
        }
        else if (m.open && m.testPos < m.testKeys.size() && t >= m.testNext)
        {
            testKey = m.testKeys[m.testPos++];
            m.testNext = t + 0.4;
        }
    }

    if (toggle && m.open && m.controls && m.waiting)
        toggle = false; // F1 is reserved; L3+R3 while waiting is being mapped
    if (toggle)
    {
        m.open = !m.open;
        m.confirm = false;
        m.controls = false;
        m.cheats = false;
        g_ps2xAch.page = false;
        m.waiting = false;
        if (m.open)
            ps2xRumbleSet(0, 0, nullptr, t); // the game is paused and will not stop the motors itself
        if (m.open)
            m.selected = 0;
        else
            m.blockUntil = t + 0.35; // the press that closed the panel must not reach the game
    }
    else if (m.open && m.controls)
    {
        unsigned char raw[17];
        ps2xMenuReadRaw(raw);
        if (m.waiting)
        {
            // The next key or controller button pressed becomes the mapping; nothing for 5 s cancels.
            int key = 0, padIn = -1;
            while (const int k = GetKeyPressed())
                if (key == 0 && !ps2x_controls::keyReserved(k))
                    key = k;
            for (int i = 0; i < 17; ++i)
                if (raw[i] && !m.lastRaw[i] && padIn < 0)
                    padIn = i;
            if (t - m.waitStart < 0.15)
                key = 0, padIn = -1; // the press that started waiting
            if (testKey == 'k')
                key = 75; // tests: map K
            if (key)
                ps2x_controls::bindKey(m.map, m.ctlSelected, key);
            if (padIn >= 0)
                ps2x_controls::bindPad(m.map, m.ctlSelected, padIn);
            if (key || padIn >= 0 || t - m.waitStart > 5.0)
            {
                m.waiting = false;
                ps2x_controls::save(m.map);
                ps2x_controls::set(m.map);
            }
        }
        else
        {
            int move = 0;
            bool accept = false, back = false, clear = false;
            if (IsKeyPressed(KEY_DOWN) || (pressed & 0x0040u) || testKey == 'd') move = 1;
            if (IsKeyPressed(KEY_UP) || (pressed & 0x0010u) || testKey == 'u') move = -1;
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || (pressed & 0x4000u) || testKey == 'a') accept = true;
            if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_ESCAPE) || (pressed & 0x2000u) || testKey == 'b') back = true;
            if (IsKeyPressed(KEY_DELETE) || (pressed & 0x1000u) || testKey == 'x') clear = true; // Delete / Y (Triangle)
            if (move != 0)
                m.ctlSelected = (m.ctlSelected + move + kPs2xCtlRows) % kPs2xCtlRows;
            if (accept && m.ctlSelected < ps2x_controls::ButtonCount)
            {
                m.waiting = true;
                m.waitStart = t;
                while (GetKeyPressed()) {}
            }
            else if (accept && m.ctlSelected == kPs2xCtlReset)
            {
                m.map = ps2x_controls::defaults();
                ps2x_controls::save(m.map);
                ps2x_controls::set(m.map);
            }
            else if (clear && m.ctlSelected < ps2x_controls::ButtonCount)
            {
                m.map.b[m.ctlSelected] = ps2x_controls::Binding{};
                ps2x_controls::save(m.map);
                ps2x_controls::set(m.map);
            }
            if (back || (accept && m.ctlSelected == kPs2xCtlBack))
                m.controls = false;
        }
        std::memcpy(m.lastRaw, raw, sizeof(raw));
    }
    else if (m.open && g_ps2xAch.page)
    {
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_C) || IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) ||
            IsKeyPressed(KEY_X) || (pressed & 0x6000u) || testKey == 'b' || testKey == 'a')
            g_ps2xAch.page = false;
    }
    else if (m.open && m.cheats)
    {
        int move = 0;
        bool flip = false, back = false;
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || (pressed & 0x0040u) || testKey == 'd') move = 1;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || (pressed & 0x0010u) || testKey == 'u') move = -1;
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_X) || IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_RIGHT) ||
            (pressed & 0x40A0u) || testKey == 'a' || testKey == 'l' || testKey == 'r')
            flip = true;
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_C) || (pressed & 0x2000u) || testKey == 'b') back = true;
        if (move != 0)
            m.chtSelected = (m.chtSelected + move + kPs2xCheatRows) % kPs2xCheatRows;
        if (flip && m.chtSelected < kPs2xCheatCount)
        {
            const int now = g_ps2xCheats.fetch_xor(kPs2xCheats[m.chtSelected].bit, std::memory_order_relaxed) ^ kPs2xCheats[m.chtSelected].bit;
            std::fprintf(stderr, "[menu] cheat %s: %s\n", kPs2xCheats[m.chtSelected].label, (now & kPs2xCheats[m.chtSelected].bit) ? "on" : "off");
        }
        if (back || (flip && m.chtSelected == kPs2xCheatCount))
            m.cheats = false;
    }
    else if (m.open)
    {
        int move = 0, change = 0;
        bool accept = false, back = false;
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S) || (pressed & 0x0040u) || testKey == 'd') move = 1;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W) || (pressed & 0x0010u) || testKey == 'u') move = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || (pressed & 0x0020u) || testKey == 'r') change = 1;
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || (pressed & 0x0080u) || testKey == 'l') change = -1;
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || IsKeyPressed(KEY_X) || (pressed & 0x4000u) || testKey == 'a') accept = true;
        if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressed(KEY_C) || (pressed & 0x2000u) || testKey == 'b') back = true;

        if (move != 0)
        {
            m.selected = (m.selected + move + MiCount) % MiCount;
            m.confirm = false;
        }
        const bool action = m.selected == MiResume || m.selected == MiRestart || m.selected == MiQuit || m.selected == MiControls || m.selected == MiCheats || m.selected == MiAchievements;
        if (accept && m.selected == MiAchievements)
        {
            g_ps2xAch.page = true;
            accept = false;
        }
        if (accept && m.selected == MiCheats)
        {
            m.cheats = true;
            m.chtSelected = 0;
            accept = false;
        }
        if (accept && m.selected == MiControls)
        {
            m.controls = true;
            m.ctlSelected = 0;
            m.waiting = false;
            m.map = ps2x_controls::current();
            ps2xMenuReadRaw(m.lastRaw);
            accept = false;
        }
        if (action)
            change = 0;
        else if (accept && change == 0)
            change = 1;
        if (change != 0)
        {
            switch (m.selected)
            {
            case MiDisplay:
                ps2xToggleFullscreen();
                break;
            case MiSharpen:
                if (m.gpu)
                {
                    m.sharp = (m.sharp + change + 5) % 5;
                    unsigned mode = 2u, cap = 24u;
                    std::sscanf(kPs2xMenuSharpEnv[m.sharp], "%u %u", &mode, &cap);
                    ps2xGpuSetTexSharp(mode, cap);
                }
                break;
            case MiSfx:
                m.sfx ^= 1;
                g_ps2xSpu2Gauss.store(m.sfx, std::memory_order_relaxed);
                break;
            case MiResolution:
                if (m.gpu)
                {
                    int at = 7;
                    for (int k = 0; k < 9; ++k)
                        if (kPs2xMenuScales[k] == m.now.scale)
                            at = k;
                    m.now.scale = kPs2xMenuScales[(at + change + 9) % 9];
                }
                break;
            case MiAspect: m.now.aspect = ps2x_aspect::step(m.now.aspect, change); break;
            case MiHdTex: if (m.gpu) m.now.texhd ^= 1; break;
            case MiHdMovies: m.now.moviehd ^= 1; break;
            case MiSmooth: m.now.movie60 ^= 1; break;
            case MiPrompts: if (m.gpu) m.now.prompts = (m.now.prompts + change + 3) % 3; break;
            case MiRumble: ps2xRumbleSetLevel((ps2xRumbleLevel() + change + 4) % 4); break;
            case MiMusicVol:
                m.musicVol = std::max(0, std::min(100, m.musicVol + 10 * change));
                g_ps2xVolMusic.store(m.musicVol, std::memory_order_relaxed);
                break;
            case MiSfxVol:
                m.sfxVol = std::max(0, std::min(100, m.sfxVol + 10 * change));
                g_ps2xVolSfx.store(m.sfxVol, std::memory_order_relaxed);
                break;
            case MiFps: m.fps = !m.fps; break;
            case MiFocusPause: m.focusPause = !m.focusPause; break;
            case MiRecording: m.recording = !m.recording; break;
            case MiSkipIntro: m.skipIntro = !m.skipIntro; break;
            default: break;
            }
            ps2xMenuSave();
        }
        if (accept && action)
        {
            if (m.selected == MiResume)
                back = true;
            else if (!m.confirm)
                m.confirm = true;
            else if (m.selected == MiRestart)
            {
                ps2xMenuSave();
                ps2xMenuRestart();
            }
            else
                m.quit = true;
        }
        if (back)
        {
            m.open = false;
            m.confirm = false;
            m.blockUntil = t + 0.35;
        }
    }
    // In the background (another window in front, or alt-tab): pause and go silent until the window is back.
    const bool unfocused = m.focusPause && !IsWindowFocused();
    if (unfocused && !m.focusPaused)
    {
        ps2xRumbleSet(0, 0, nullptr, t);
        std::fprintf(stderr, "[menu] window in the background: paused\n");
    }
    m.focusPaused = unfocused;
    g_ps2xMenuBlock.store(m.open || unfocused || t < m.blockUntil, std::memory_order_relaxed);
    g_ps2xPaused.store(m.open || unfocused, std::memory_order_relaxed);
}

namespace
{
    void ps2xMenuDrawControls(float sw, float sh, float u, double t)
    {
        Ps2xMenuState &m = g_ps2xMenu;
        const float rowW = 1180.0f * u, rowH = 44.0f * u, rowX = (sw - rowW) * 0.5f;
        const float blockH = kPs2xCtlRows * rowH + 190.0f * u;
        const float top = (sh - blockH) * 0.5f;
        const char *title = "CONTROLS";
        ps2xMenuText(title, (sw - ps2xMenuTextWidth(title, 56.0f * u)) * 0.5f, top, 56.0f * u, Color{240, 200, 60, 255});
        const float rowY0 = top + 112.0f * u;
        const float colKeys = rowX + rowW * 0.30f, colPad = rowX + rowW * 0.68f;
        ps2xMenuText("PS2 BUTTON", rowX + 30.0f * u, rowY0 - 36.0f * u, 22.0f * u, Color{240, 200, 60, 230});
        ps2xMenuText("KEYBOARD", colKeys, rowY0 - 36.0f * u, 22.0f * u, Color{240, 200, 60, 230});
        ps2xMenuText("CONTROLLER", colPad, rowY0 - 36.0f * u, 22.0f * u, Color{240, 200, 60, 230});
        for (int i = 0; i < kPs2xCtlRows; ++i)
        {
            const float y = rowY0 + i * rowH;
            const bool on = i == m.ctlSelected;
            const float pulse = on ? 0.5f + 0.5f * static_cast<float>(std::sin(t * 6.0)) : 0.0f;
            if (on)
                ps2xMenuSlab(rowX - 14.0f * u, y - 2.0f * u, rowW + 28.0f * u, rowH - 2.0f * u, 12.0f * u,
                             Color{static_cast<unsigned char>(200 + 40 * pulse), 24, 30, 255}, Color{120, 8, 12, 255});
            else
                ps2xMenuSlab(rowX, y, rowW, rowH - 8.0f * u, 10.0f * u, Color{30, 30, 34, 215}, Color{12, 12, 14, 230});
            const Color fg = on ? Color{255, 255, 255, 255} : Color{215, 215, 220, 255};
            const float ts = 24.0f * u;
            if (i < ps2x_controls::ButtonCount)
            {
                const ps2x_controls::Binding &b = m.map.b[i];
                ps2xMenuText(ps2x_controls::kButtonLabel[i], rowX + 30.0f * u, y + 7.0f * u, ts, fg);
                if (on && m.waiting)
                {
                    char wait[96];
                    std::snprintf(wait, sizeof(wait), "Press a key or controller button...  (%d)", 5 - static_cast<int>(t - m.waitStart));
                    ps2xMenuText(wait, colKeys, y + 7.0f * u, ts, Color{255, 230, 120, 255});
                }
                else
                {
                    const Color vc = on ? Color{255, 230, 120, 255} : Color{200, 200, 205, 255};
                    ps2xMenuText(ps2x_controls::keysText(b).c_str(), colKeys, y + 7.0f * u, ts, vc);
                    ps2xMenuText(ps2x_controls::padText(b), colPad, y + 7.0f * u, ts, vc);
                }
            }
            else
                ps2xMenuText(i == kPs2xCtlReset ? "RESET TO DEFAULTS" : "<  BACK", rowX + 30.0f * u, y + 7.0f * u, ts, fg);
        }
        const float fy = rowY0 + kPs2xCtlRows * rowH + 14.0f * u;
        const char *help1 = "Cross / Enter: change (then press the new key or button)     Triangle / Delete: clear     Circle / Backspace: back";
        const char *help2 = "Changes work at once and are saved to controls.cfg. This panel itself always uses the D-pad, A and B.";
        ps2xMenuText(help1, (sw - ps2xMenuTextWidth(help1, 21.0f * u)) * 0.5f, fy, 21.0f * u, Color{215, 215, 220, 235});
        ps2xMenuText(help2, (sw - ps2xMenuTextWidth(help2, 20.0f * u)) * 0.5f, fy + 32.0f * u, 20.0f * u, Color{230, 220, 190, 220});
    }
}

namespace
{
    void ps2xMenuDrawCheats(float sw, float sh, float u, double t)
    {
        Ps2xMenuState &m = g_ps2xMenu;
        const int on = g_ps2xCheats.load(std::memory_order_relaxed);
        const float rowW = 980.0f * u, rowH = 62.0f * u, rowX = (sw - rowW) * 0.5f;
        const float blockH = kPs2xCheatRows * rowH + 230.0f * u;
        const float top = (sh - blockH) * 0.5f;
        const char *title = "CHEATS";
        ps2xMenuText(title, (sw - ps2xMenuTextWidth(title, 64.0f * u)) * 0.5f, top, 64.0f * u, Color{240, 200, 60, 255});
        const float rowY0 = top + 96.0f * u;
        for (int i = 0; i < kPs2xCheatRows; ++i)
        {
            const float y = rowY0 + i * rowH;
            const bool sel = i == m.chtSelected;
            const float pulse = sel ? 0.5f + 0.5f * static_cast<float>(std::sin(t * 6.0)) : 0.0f;
            if (sel)
                ps2xMenuSlab(rowX - 18.0f * u, y - 3.0f * u, rowW + 36.0f * u, rowH - 4.0f * u, 16.0f * u,
                             Color{static_cast<unsigned char>(200 + 40 * pulse), 24, 30, 255}, Color{120, 8, 12, 255});
            else
                ps2xMenuSlab(rowX, y, rowW, rowH - 10.0f * u, 13.0f * u, Color{30, 30, 34, 215}, Color{12, 12, 14, 230});
            const Color fg = sel ? Color{255, 255, 255, 255} : Color{215, 215, 220, 255};
            if (i == kPs2xCheatCount)
            {
                ps2xMenuText("<  BACK", rowX + 34.0f * u, y + 9.0f * u, 32.0f * u, fg);
                continue;
            }
            ps2xMenuText(kPs2xCheats[i].label, rowX + 34.0f * u, y + 9.0f * u, 32.0f * u, fg);
            const bool active = (on & kPs2xCheats[i].bit) != 0;
            const char *value = active ? "On" : "Off";
            const float vs = 29.0f * u;
            const float vx = rowX + rowW - 60.0f * u - ps2xMenuTextWidth(value, vs);
            ps2xMenuText(value, vx, y + 11.0f * u, vs, active ? Color{120, 230, 120, 255} : (sel ? Color{255, 230, 120, 255} : Color{200, 200, 205, 255}));
        }
        const float fy = rowY0 + kPs2xCheatRows * rowH + 14.0f * u;
        const char *help = m.chtSelected < kPs2xCheatCount ? kPs2xCheats[m.chtSelected].help : "Back to the settings.";
        ps2xMenuText(help, (sw - ps2xMenuTextWidth(help, 22.0f * u)) * 0.5f, fy, 22.0f * u, Color{255, 230, 120, 235});
        const char *help1 = "Cross / Enter: switch on or off     Circle / Backspace: back";
        const char *help2 = "Cheats last until the game is closed. Unlocks stay once the game saves your profile.";
        ps2xMenuText(help1, (sw - ps2xMenuTextWidth(help1, 21.0f * u)) * 0.5f, fy + 40.0f * u, 21.0f * u, Color{215, 215, 220, 235});
        ps2xMenuText(help2, (sw - ps2xMenuTextWidth(help2, 20.0f * u)) * 0.5f, fy + 72.0f * u, 20.0f * u, Color{230, 220, 190, 220});
    }
}

// Main thread, inside BeginDrawing / EndDrawing, after the game picture.
namespace
{
    // F12: the game picture at full size (without the panel or the counter) to screenshots/ as a PNG. The file is
    // written on another thread so the game does not stop for it.
    void ps2xMenuScreenshot(double t)
    {
        Ps2xMenuState &m = g_ps2xMenu;
        std::error_code ec;
        std::filesystem::create_directories("screenshots", ec);
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::tm tmNow{};
#if defined(_WIN32)
        localtime_s(&tmNow, &now);
#else
        localtime_r(&now, &tmNow);
#endif
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", &tmNow);
        std::string name = std::string("screenshots/defjam_") + stamp + ".png";
        for (int n = 2; std::filesystem::exists(name, ec); ++n)
            name = std::string("screenshots/defjam_") + stamp + "_" + std::to_string(n) + ".png";
        rlDrawRenderBatchActive();
        const int fbW = GetRenderWidth(), fbH = GetRenderHeight();
        unsigned char *pixels = rlReadScreenPixels(fbW, fbH);
        if (!pixels)
            return;
        std::thread([pixels, fbW, fbH, name]
                    {
                        Image img{pixels, fbW, fbH, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
                        ExportImage(img, name.c_str());
                        RL_FREE(pixels);
                    })
            .detach();
        std::fprintf(stderr, "[menu] screenshot %s (%d x %d)\n", name.c_str(), fbW, fbH);
        m.note = "Screenshot saved: " + name;
        m.noteUntil = t + 3.0;
    }

    void ps2xMenuDrawOverlay(float sw, float u, double t)
    {
        Ps2xMenuState &m = g_ps2xMenu;
        if (m.fpsStart < 0.0)
            m.fpsStart = t;
        ++m.fpsFrames;
        if (t - m.fpsStart >= 0.5)
        {
            m.fpsShown = static_cast<int>(m.fpsFrames / (t - m.fpsStart) + 0.5);
            m.fpsFrames = 0;
            m.fpsStart = t;
        }
        if (m.fps && !m.open && !m.recording)
        {
            char text[32];
            std::snprintf(text, sizeof(text), "%d FPS", m.fpsShown);
            const float size = 26.0f * u;
            const float w = ps2xMenuTextWidth(text, size);
            DrawRectangle(static_cast<int>(12.0f * u), static_cast<int>(12.0f * u), static_cast<int>(w + 20.0f * u), static_cast<int>(size + 12.0f * u), Color{0, 0, 0, 150});
            const Color c = m.fpsShown >= 58 ? Color{120, 230, 120, 255} : (m.fpsShown >= 45 ? Color{240, 210, 90, 255} : Color{255, 110, 100, 255});
            ps2xMenuText(text, 22.0f * u, 18.0f * u, size, c);
        }
        // Cheats page, TRAINING NUMBERS: both fighters' health / maximum, the cap health recovers to, and momentum,
        // while a fight is on (in 4:3, where the fight HUD is not told apart, whenever the numbers look like a fighter's)
        if ((g_ps2xCheats.load(std::memory_order_relaxed) & 16) && !m.open)
        {
            float v[8];
            for (int i = 0; i < 8; ++i)
                v[i] = g_ps2xTraining[i].load(std::memory_order_relaxed);
            static const bool s_wide = [] { const char *w = std::getenv("PS2X_WIDESCREEN"); return w && w[0] == '1'; }();
            const bool fighters = v[1] >= 50.0f && v[1] <= 1000.0f && v[5] >= 50.0f && v[5] <= 1000.0f;
            if (fighters && (!s_wide || g_ps2xInFight.load(std::memory_order_relaxed)))
            {
                char left[96], right[96];
                std::snprintf(left, sizeof(left), "P1  %d / %d   cap %d   momentum %d", static_cast<int>(v[0] + 0.5f), static_cast<int>(v[1] + 0.5f),
                              static_cast<int>(v[2] + 0.5f), static_cast<int>(v[3] + 0.5f));
                std::snprintf(right, sizeof(right), "P2  %d / %d   cap %d   momentum %d", static_cast<int>(v[4] + 0.5f), static_cast<int>(v[5] + 0.5f),
                              static_cast<int>(v[6] + 0.5f), static_cast<int>(v[7] + 0.5f));
                const float size = 22.0f * u, pad = 10.0f * u;
                const float wl = ps2xMenuTextWidth(left, size), wr = ps2xMenuTextWidth(right, size);
                const float y = 12.0f * u + (m.fps ? size + 22.0f * u : 0.0f);
                DrawRectangle(static_cast<int>(12.0f * u), static_cast<int>(y), static_cast<int>(wl + 2.0f * pad), static_cast<int>(size + 1.2f * pad), Color{0, 0, 0, 150});
                ps2xMenuText(left, 12.0f * u + pad, y + 0.6f * pad, size, v[0] <= 0.5f ? Color{255, 110, 100, 255} : Color{235, 235, 240, 255});
                const float xr = sw - 12.0f * u - wr - 2.0f * pad;
                DrawRectangle(static_cast<int>(xr), static_cast<int>(y), static_cast<int>(wr + 2.0f * pad), static_cast<int>(size + 1.2f * pad), Color{0, 0, 0, 150});
                ps2xMenuText(right, xr + pad, y + 0.6f * pad, size, v[4] <= 0.5f ? Color{255, 110, 100, 255} : Color{235, 235, 240, 255});
            }
        }
        if (!m.open)
            ps2xAchDrawToast(sw, u, t);
        if (m.focusPaused && !m.open)
        {
            // seen when the window is visible but another one has the focus (a second screen, a window on top)
            const char *msg = "PAUSED  -  click the game window to carry on";
            const float size = 34.0f * u;
            const float w = ps2xMenuTextWidth(msg, size);
            DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(GetScreenHeight()), Color{0, 0, 0, 120});
            ps2xMenuText(msg, (sw - w) * 0.5f, GetScreenHeight() * 0.5f - size, size, Color{255, 255, 255, 245});
        }
        if (t < m.noteUntil && !m.note.empty() && !m.recording)
        {
            const float size = 24.0f * u;
            const float w = ps2xMenuTextWidth(m.note.c_str(), size);
            const float x = (sw - w) * 0.5f;
            DrawRectangle(static_cast<int>(x - 16.0f * u), static_cast<int>(14.0f * u), static_cast<int>(w + 32.0f * u), static_cast<int>(size + 14.0f * u), Color{0, 0, 0, 170});
            ps2xMenuText(m.note.c_str(), x, 21.0f * u, size, Color{255, 255, 255, 240});
        }
    }
}

void ps2xMenuDraw()
{
    Ps2xMenuState &m = g_ps2xMenu;
    const float sw = static_cast<float>(GetScreenWidth()), sh = static_cast<float>(GetScreenHeight());
    const float u = std::max(0.4f, std::min(sw / 1920.0f, sh / 1080.0f));
    if (!m.fontLoaded)
        ps2xMenuLoadFont(std::max(24, std::min(128, static_cast<int>(56.0f * u))));
    const double t = GetTime();
    // PS2X_TEST_SCREENSHOT=<seconds>: take one F12 screenshot at that time (automated checks)
    static const double s_testShot = [] { const char *v = std::getenv("PS2X_TEST_SCREENSHOT"); return v ? std::atof(v) : -1.0; }();
    static bool s_testShotDone = false;
    const bool testShot = s_testShot > 0.0 && !s_testShotDone && t >= s_testShot;
    if (testShot)
        s_testShotDone = true;
    if ((IsKeyPressed(KEY_F12) || testShot) && !m.open)
        ps2xMenuScreenshot(t);
    ps2xMenuDrawOverlay(sw, u, t);
    if (!m.open)
        return;
    const bool pending = m.now != m.started;

    DrawRectangle(0, 0, static_cast<int>(sw), static_cast<int>(sh), Color{0, 0, 0, 185});
    if (m.controls)
    {
        ps2xMenuDrawControls(sw, sh, u, t);
        return;
    }
    if (m.cheats)
    {
        ps2xMenuDrawCheats(sw, sh, u, t);
        return;
    }
    if (g_ps2xAch.page)
    {
        ps2xAchDrawPage(sw, sh, u);
        return;
    }
    // rows shrink to fit: the panel is drawn for a 1920 x 1080 screen scaled by u
    const float k = std::min(1.0f, (1080.0f - 210.0f) / (MiCount * 62.0f));
    const float rowW = 980.0f * u, rowH = 62.0f * u * k, rowX = (sw - rowW) * 0.5f;
    const float blockH = MiCount * rowH + 190.0f * u;
    const float top = (sh - blockH) * 0.5f;
    const char *title = "SETTINGS";
    ps2xMenuText(title, (sw - ps2xMenuTextWidth(title, 64.0f * u)) * 0.5f, top, 64.0f * u, Color{240, 200, 60, 255});
    const float rowY0 = top + 96.0f * u;

    char value[96];
    for (int i = 0; i < MiCount; ++i)
    {
        const float y = rowY0 + i * rowH;
        const bool on = i == m.selected;
        const float pulse = on ? 0.5f + 0.5f * static_cast<float>(std::sin(t * 6.0)) : 0.0f;
        if (on)
            ps2xMenuSlab(rowX - 18.0f * u, y - 3.0f * u * k, rowW + 36.0f * u, rowH - 4.0f * u * k, 16.0f * u * k,
                         Color{static_cast<unsigned char>(200 + 40 * pulse), 24, 30, 255}, Color{120, 8, 12, 255});
        else
            ps2xMenuSlab(rowX, y, rowW, rowH - 10.0f * u * k, 13.0f * u * k, Color{30, 30, 34, 215}, Color{12, 12, 14, 230});
        const char *label = "";
        value[0] = 0;
        bool star = false;
        switch (i)
        {
        case MiResume: label = "RESUME"; break;
        case MiDisplay: label = "DISPLAY"; std::snprintf(value, sizeof(value), "%s", ps2xMenuFullscreen() ? "Fullscreen" : "Windowed"); break;
        case MiSharpen: label = "SHARPENING"; std::snprintf(value, sizeof(value), "%s", m.gpu ? kPs2xMenuSharpNames[m.sharp] : "GPU only"); break;
        case MiSfx: label = "SOUND EFFECT FILTER"; std::snprintf(value, sizeof(value), "%s", m.sfx ? "Console (softer)" : "Off (sharper)"); break;
        case MiResolution:
            label = "RESOLUTION";
            star = m.now.scale != m.started.scale;
            std::snprintf(value, sizeof(value), "%s", m.gpu ? ps2xMenuScaleName(m.now.scale) : "PS2 original  (software)");
            break;
        case MiAspect: label = "ASPECT"; star = m.now.aspect != m.started.aspect; std::snprintf(value, sizeof(value), "%s", ps2x_aspect::kShapes[m.now.aspect].name); break;
        case MiHdTex: label = "HI-RES IMAGES"; star = m.now.texhd != m.started.texhd; std::snprintf(value, sizeof(value), "%s", !m.gpu ? "GPU only" : (m.now.texhd ? "On" : "Off")); break;
        case MiHdMovies: label = "HI-RES MOVIES"; star = m.now.moviehd != m.started.moviehd; std::snprintf(value, sizeof(value), "%s", m.now.moviehd ? "On" : "Off (original)"); break;
        case MiSmooth: label = "60 FPS MOVIES"; star = m.now.movie60 != m.started.movie60; std::snprintf(value, sizeof(value), "%s", m.now.movie60 ? "On" : "Off (30 fps)"); break;
        case MiControls: label = "CONTROLS  >"; break;
        case MiAchievements:
        {
            static char s_achLabel[48];
            std::snprintf(s_achLabel, sizeof(s_achLabel), "ACHIEVEMENTS  >     (%d of %d)", static_cast<int>(g_ps2xAch.unlocked.size()), kPs2xAchievementCount);
            label = s_achLabel;
            break;
        }
        case MiCheats:
        {
            static char s_cheatLabel[48];
            const int c = g_ps2xCheats.load(std::memory_order_relaxed);
            int n = 0;
            for (const Ps2xCheat &ch : kPs2xCheats)
                n += (c & ch.bit) ? 1 : 0;
            if (n > 0)
                std::snprintf(s_cheatLabel, sizeof(s_cheatLabel), "CHEATS  >     (%d on)", n);
            else
                std::snprintf(s_cheatLabel, sizeof(s_cheatLabel), "CHEATS  >");
            label = s_cheatLabel;
            break;
        }
        case MiRumble: label = "VIBRATION"; std::snprintf(value, sizeof(value), "%s", kPs2xMenuRumbleNames[ps2xRumbleLevel()]); break;
        case MiMusicVol: label = "MUSIC AND MOVIES VOLUME"; std::snprintf(value, sizeof(value), "%d%%", m.musicVol); break;
        case MiSfxVol: label = "SOUND EFFECTS VOLUME"; std::snprintf(value, sizeof(value), "%d%%", m.sfxVol); break;
        case MiFps: label = "FPS COUNTER"; std::snprintf(value, sizeof(value), "%s", m.fps ? "On" : "Off"); break;
        case MiRecording: label = "RECORDING MODE"; std::snprintf(value, sizeof(value), "%s", m.recording ? "On (nothing extra on screen)" : "Off"); break;
        case MiFocusPause: label = "PAUSE IN THE BACKGROUND"; std::snprintf(value, sizeof(value), "%s", m.focusPause ? "On" : "Off"); break;
        case MiSkipIntro: label = "SKIP INTRO MOVIES"; std::snprintf(value, sizeof(value), "%s", m.skipIntro ? "On (next start)" : "Off"); break;
        case MiPrompts: label = "BUTTON PROMPTS"; star = m.now.prompts != m.started.prompts; std::snprintf(value, sizeof(value), "%s", m.gpu ? kPs2xMenuPromptNames[m.now.prompts] : "GPU only"); break;
        case MiRestart:
            label = on && m.confirm ? "PRESS AGAIN TO RESTART  (unsaved progress is lost)" : (pending ? "RESTART GAME TO APPLY  *" : "RESTART GAME");
            break;
        case MiQuit: label = on && m.confirm ? "PRESS AGAIN TO QUIT  (unsaved progress is lost)" : "QUIT GAME"; break;
        default: break;
        }
        if (star)
            std::snprintf(value + std::strlen(value), sizeof(value) - std::strlen(value), "  *");
        const Color fg = on ? Color{255, 255, 255, 255} : Color{215, 215, 220, 255};
        const bool gold = !on && (i == MiResume || (i == MiRestart && pending));
        ps2xMenuText(label, rowX + 34.0f * u, y + 9.0f * u * k, 32.0f * u * k, gold ? Color{240, 200, 60, 255} : fg);
        if (value[0])
        {
            const float vs = 29.0f * u * k;
            const float vw = ps2xMenuTextWidth(value, vs);
            const float vx = rowX + rowW - 60.0f * u - vw;
            ps2xMenuText(value, vx, y + 11.0f * u * k, vs, on ? Color{255, 230, 120, 255} : Color{200, 200, 205, 255});
            if (on)
            {
                ps2xMenuText("<", vx - 30.0f * u, y + 9.0f * u * k, vs + 3.0f * u * k, WHITE);
                ps2xMenuText(">", rowX + rowW - 44.0f * u, y + 9.0f * u * k, vs + 3.0f * u * k, WHITE);
            }
        }
    }
    const float fy = rowY0 + MiCount * rowH + 14.0f * u;
    const char *help1 = "D-pad / arrows: choose and change     Cross / Enter: select     Circle / Backspace / F1: close";
    const char *help2 = "*  takes effect after a restart.     The game is paused while this panel is open.     F12: screenshot";
    ps2xMenuText(help1, (sw - ps2xMenuTextWidth(help1, 22.0f * u)) * 0.5f, fy, 22.0f * u, Color{215, 215, 220, 235});
    ps2xMenuText(help2, (sw - ps2xMenuTextWidth(help2, 20.0f * u)) * 0.5f, fy + 34.0f * u, 20.0f * u, Color{230, 220, 190, 220});
}
// <<< in-game settings menu
