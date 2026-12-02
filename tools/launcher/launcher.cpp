// Launcher for the recompiled game: pick display options, then start ps2EntryRunner.
// Original artwork only (drawn with shapes and a system font); no game assets are used.
// Build: tools/launcher/build_launcher.sh (inside the ps2dev distrobox). Run on the host: ./DefJamLauncher
#include "raylib.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace
{
    struct Settings
    {
        int scale = 10;     // PS2X_GPU_SCALE (10x: above a 4K screen, shrunk to fit, which smooths edges)
        int fullscreen = 0; // PS2X_FULLSCREEN
        int aspect = 1;     // 0 = 4:3, 1 = 16:9 widescreen, 2 = native
        int renderer = 0;   // 0 = gpu, 1 = software
        int perf = 0;       // PS2X_PERF_LOG
        int sharp = 3;      // texture sharpening: 0 off, 1 light, 2 medium, 3 strong, 4 max (PS2X_GPU_TEXSHARP)
        int texhd = 1;      // hi-res replacement images from textures_hd/ (PS2X_TEX_HD)
        int moviehd = 1;    // re-made movies from movies_hd/ (PS2X_MOVIE_HD)
        int movie60 = 1;    // 60 fps files of the re-made movies (PS2X_MOVIE_60)
        int prompts = 0;    // button prompts: 0 PlayStation (as on the disc), 1 Xbox, 2 Switch (PS2X_PROMPTS)
        int unlock = 0;     // every fighter and stage selectable (PS2X_UNLOCK_ALL)
        int sfxgauss = 0;   // sound-effect voices blended the way the console did (PS2X_SPU2_INTERP=gauss)
        int capture = 0;    // save the game's images to textures_dump/ on the next run only (PS2X_TEX_DUMP); not stored
    };

    // Number of files in a folder whose name ends with `suffix` and (if given) does / does not contain `part`.
    int countFiles(const char *folder, const char *suffix, const char *part = nullptr, bool wantPart = true)
    {
        int n = 0;
        if (DIR *d = opendir(folder))
        {
            const size_t sl = std::strlen(suffix);
            while (const dirent *e = readdir(d))
            {
                const size_t len = std::strlen(e->d_name);
                if (len <= sl || std::strcmp(e->d_name + len - sl, suffix) != 0)
                    continue;
                if (part && (std::strstr(e->d_name, part) != nullptr) != wantPart)
                    continue;
                ++n;
            }
            closedir(d);
        }
        return n;
    }

    const char *kAspectNames[] = {"4:3", "16:9 widescreen", "Native pixels"};
    const char *kAspectEnv[] = {"4:3", "16:9", "native"};
    const char *kSharpNames[] = {"Off", "Light", "Medium", "Strong", "Max"};
    const char *kSharpEnv[] = {"0", "1 16", "1 24", "2 24", "2 0"};
    const char *kPromptNames[] = {"PlayStation", "Xbox", "Switch"};
    const char *kPromptEnv[] = {"", "xbox", "switch"};
    const char *kRendererNames[] = {"GPU (OpenGL 4.5)", "Software"};
    const char *kIso = "iso/Def Jam - Vendetta (USA).iso";
    const char *kGame = "tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner";
    const char *kElf = "disc/SLUS_206.39";

    // Resolution row: each step named by the screen it fully covers. The game is drawn at 512 x 448 times the
    // scale and then fitted to the window, so 5x (2560 x 2240) holds every pixel of a 2560 x 1440 screen and
    // 8x (4096 x 3584) every pixel of 3840 x 2160; 10x and 12x draw more than a 4K screen shows, which smooths edges.
    const char *scaleName(int scale)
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
        case 12: return "4K + smoothest  (may slow down)";
        default: return "?";
        }
    }


    // ---- first-time setup: find, pick or receive the disc file, then run install.sh on it --------------------
    // The disc is recognised by what it is, not where it is: the USA ISO is exactly 2,216,034,304 bytes; a .chd
    // (compressed, so no fixed size) must carry the game's name.
    const long long kIsoBytes = 2216034304LL;

    std::string lower(std::string v)
    {
        for (char &c : v)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v;
    }

    bool hasExt(const std::string &path, const char *ext)
    {
        const std::string l = lower(path);
        const size_t n = std::strlen(ext);
        return l.size() > n && l.compare(l.size() - n, n, ext) == 0;
    }

    bool looksLikeDisc(const std::string &path, long long size)
    {
        if (hasExt(path, ".iso"))
            return size == kIsoBytes;
        if (hasExt(path, ".chd"))
        {
            const std::string name = lower(path.substr(path.find_last_of('/') + 1));
            return size > 500000000LL && (name.find("def jam") != std::string::npos || name.find("defjam") != std::string::npos ||
                                          name.find("vendetta") != std::string::npos || name.find("slus-20639") != std::string::npos ||
                                          name.find("slus_206") != std::string::npos);
        }
        return false;
    }

    struct DiscSearch
    {
        std::chrono::steady_clock::time_point deadline;
        int dirsLeft = 30000;
        std::string found;    // the ISO, recognised by its exact size: the search stops here
        std::string foundChd; // a .chd with the game's name: used only if no ISO turns up (it needs converting)
    };

    // Depth-limited walk that skips hidden folders and never follows folder links.
    void searchDir(const std::string &dir, int depth, DiscSearch &st)
    {
        if (!st.found.empty() || depth > 7 || --st.dirsLeft < 0 || std::chrono::steady_clock::now() > st.deadline)
            return;
        DIR *d = opendir(dir.c_str());
        if (!d)
            return;
        std::vector<std::string> subdirs;
        while (const dirent *e = readdir(d))
        {
            if (e->d_name[0] == '.')
                continue;
            const std::string path = dir + "/" + e->d_name;
            struct stat sb;
            if (lstat(path.c_str(), &sb) != 0)
                continue;
            if (S_ISDIR(sb.st_mode))
                subdirs.push_back(path);
            else if ((S_ISREG(sb.st_mode) || S_ISLNK(sb.st_mode)) && (hasExt(path, ".iso") || hasExt(path, ".chd")))
            {
                struct stat target;
                if (stat(path.c_str(), &target) == 0 && S_ISREG(target.st_mode) && looksLikeDisc(path, static_cast<long long>(target.st_size)))
                {
                    if (hasExt(path, ".iso"))
                    {
                        st.found = path;
                        break;
                    }
                    if (st.foundChd.empty())
                        st.foundChd = path;
                }
            }
        }
        closedir(d);
        for (const std::string &sub : subdirs)
            searchDir(sub, depth + 1, st);
    }

    struct Setup
    {
        std::mutex lock;
        std::string found;             // disc file the search or the file chooser came up with
        std::string note;              // one line for the user (progress, or why it stopped)
        std::atomic<bool> searching{false}, choosing{false};
        pid_t pid = -1;                // install.sh while it runs
        bool failed = false;
        double nextPoll = 0.0;
    };

    void startSearch(Setup &su)
    {
        su.searching = true;
        std::thread([&su]
        {
            DiscSearch st;
            st.deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
            std::vector<std::string> roots;
            if (const char *home = std::getenv("HOME"))
                roots.push_back(home);
            if (const char *user = std::getenv("USER"))
                roots.push_back(std::string("/run/media/") + user);
            roots.push_back("/media");
            roots.push_back("/mnt");
            for (const std::string &root : roots)
                searchDir(root, 0, st);
            {
                std::lock_guard<std::mutex> g(su.lock);
                if (su.found.empty())
                    su.found = !st.found.empty() ? st.found : st.foundChd;
            }
            su.searching = false;
        }).detach();
    }

    // The desktop's own file chooser (KDE: kdialog, GNOME and others: zenity).
    void startChooser(Setup &su)
    {
        if (su.choosing.exchange(true))
            return;
        std::thread([&su]
        {
            const char *cmd =
                "if command -v kdialog >/dev/null 2>&1; then kdialog --title 'Choose your Def Jam Vendetta disc file' "
                "--getopenfilename \"$HOME\" 'Disc images (*.iso *.chd *.ISO *.CHD)' 2>/dev/null; "
                "elif command -v zenity >/dev/null 2>&1; then zenity --file-selection --title='Choose your Def Jam Vendetta disc file' "
                "--file-filter='Disc images | *.iso *.chd *.ISO *.CHD' 2>/dev/null; else echo NOCHOOSER; fi";
            std::string out;
            if (FILE *f = popen(cmd, "r"))
            {
                char buf[1024];
                while (std::fgets(buf, sizeof(buf), f))
                    out += buf;
                pclose(f);
            }
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
                out.pop_back();
            {
                std::lock_guard<std::mutex> g(su.lock);
                if (out == "NOCHOOSER")
                    su.note = "No file chooser on this system: drag the disc file onto this window instead";
                else if (!out.empty())
                {
                    su.found = out;
                    su.note.clear();
                }
            }
            su.choosing = false;
        }).detach();
    }

    // install.sh links the disc file, extracts it, fetches or builds the game program if it is missing and adds
    // the menu shortcut. Its output goes to install.log; the last line is shown while it runs.
    void startInstall(Setup &su, const std::string &disc)
    {
        if (su.pid > 0)
            return;
        su.failed = false;
        su.note = "Starting...";
        const pid_t pid = fork();
        if (pid == 0)
        {
            const int fd = open("install.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0)
            {
                dup2(fd, 1);
                dup2(fd, 2);
            }
            if (disc.empty())
                execl("/bin/bash", "bash", "install.sh", static_cast<char *>(nullptr));
            else
                execl("/bin/bash", "bash", "install.sh", disc.c_str(), static_cast<char *>(nullptr));
            _exit(127);
        }
        su.pid = pid;
    }

    std::string lastLogLine()
    {
        std::string last;
        if (FILE *f = std::fopen("install.log", "r"))
        {
            std::fseek(f, 0, SEEK_END);
            const long size = std::ftell(f);
            std::fseek(f, size > 4096 ? size - 4096 : 0, SEEK_SET);
            char buf[512];
            while (std::fgets(buf, sizeof(buf), f))
            {
                std::string line(buf);
                // progress bars rewrite one line with carriage returns: keep what is after the last one
                while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' '))
                    line.pop_back();
                const size_t cr = line.find_last_of('\r');
                if (cr != std::string::npos)
                    line = line.substr(cr + 1);
                if (line.rfind("==> ", 0) == 0)
                    line = line.substr(4);
                if (!line.empty())
                    last = line;
            }
            std::fclose(f);
        }
        return last;
    }

    std::string gameDir()
    {
        char buf[4096];
        const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
        if (n <= 0)
            return ".";
        buf[n] = 0;
        std::string path(buf);
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? "." : path.substr(0, slash);
    }

    void load(Settings &s)
    {
        if (FILE *f = std::fopen("launcher.cfg", "r"))
        {
            char key[64];
            int value = 0;
            while (std::fscanf(f, "%63[^=]=%d\n", key, &value) == 2)
            {
                if (!std::strcmp(key, "scale")) s.scale = value;
                else if (!std::strcmp(key, "fullscreen")) s.fullscreen = value;
                else if (!std::strcmp(key, "aspect")) s.aspect = value;
                else if (!std::strcmp(key, "renderer")) s.renderer = value;
                else if (!std::strcmp(key, "perf")) s.perf = value;
                else if (!std::strcmp(key, "sharp")) s.sharp = value;
                else if (!std::strcmp(key, "texhd")) s.texhd = value;
                else if (!std::strcmp(key, "moviehd")) s.moviehd = value;
                else if (!std::strcmp(key, "movie60")) s.movie60 = value;
                else if (!std::strcmp(key, "sfxgauss")) s.sfxgauss = value;
                else if (!std::strcmp(key, "prompts")) s.prompts = value;
                else if (!std::strcmp(key, "unlock")) s.unlock = value;
            }
            std::fclose(f);
        }
        s.scale = s.scale < 1 ? 1 : (s.scale > 12 ? 12 : s.scale);
        if (s.scale > 6 && s.scale % 2 != 0) // above 6x only 8, 10 and 12 are offered
            s.scale += 1;
        s.fullscreen = s.fullscreen ? 1 : 0;
        s.aspect = s.aspect < 0 || s.aspect > 2 ? 0 : s.aspect;
        s.renderer = s.renderer ? 1 : 0;
        s.perf = s.perf ? 1 : 0;
        s.sharp = s.sharp < 0 || s.sharp > 4 ? 3 : s.sharp;
        s.texhd = s.texhd ? 1 : 0;
        s.moviehd = s.moviehd ? 1 : 0;
        s.movie60 = s.movie60 ? 1 : 0;
        s.sfxgauss = s.sfxgauss ? 1 : 0;
        s.prompts = s.prompts < 0 || s.prompts > 2 ? 0 : s.prompts;
        s.unlock = s.unlock ? 1 : 0;
    }

    void save(const Settings &s)
    {
        if (FILE *f = std::fopen("launcher.cfg", "w"))
        {
            std::fprintf(f, "scale=%d\nfullscreen=%d\naspect=%d\nrenderer=%d\nperf=%d\nsharp=%d\n", s.scale, s.fullscreen,
                         s.aspect, s.renderer, s.perf, s.sharp);
            std::fprintf(f, "texhd=%d\nmoviehd=%d\nmovie60=%d\nsfxgauss=%d\nprompts=%d\nunlock=%d\n", s.texhd, s.moviehd, s.movie60, s.sfxgauss, s.prompts, s.unlock);
            std::fclose(f);
        }
    }

    Font loadFont(int size, bool italic)
    {
        static const char *kBold[] = {
            "/usr/share/fonts/google-noto/NotoSans-Black.ttf",
            "/usr/share/fonts/google-noto-vf/NotoSans[wght].ttf",
            "/usr/share/fonts/open-sans/OpenSans-ExtraBold.ttf",
            "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf",
            "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
            "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
        };
        static const char *kItalic[] = {
            "/usr/share/fonts/google-noto/NotoSans-BlackItalic.ttf",
            "/usr/share/fonts/open-sans/OpenSans-ExtraBoldItalic.ttf",
            "/usr/share/fonts/liberation-sans/LiberationSans-BoldItalic.ttf",
            "/usr/share/fonts/liberation-sans-fonts/LiberationSans-BoldItalic.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-BoldOblique.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf",
            "/usr/share/fonts/TTF/DejaVuSans-BoldOblique.ttf",
        };
        if (italic)
            for (const char *path : kItalic)
                if (FileExists(path))
                {
                    Font f = LoadFontEx(path, size, nullptr, 0);
                    if (f.texture.id != 0)
                    {
                        SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                        return f;
                    }
                }
        for (const char *path : kBold)
            if (FileExists(path))
            {
                Font f = LoadFontEx(path, size, nullptr, 0);
                if (f.texture.id != 0)
                {
                    SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                    return f;
                }
            }
        return GetFontDefault();
    }

    void text(const Font &font, const char *s, float x, float y, float size, Color color)
    {
        DrawTextEx(font, s, Vector2{x, y}, size, size * 0.04f, color);
    }

    float textWidth(const Font &font, const char *s, float size)
    {
        return MeasureTextEx(font, s, size, size * 0.04f).x;
    }

    // Slanted bar (parallelogram) used for the menu rows and the title plate.
    void slab(float x, float y, float w, float h, float skew, Color top, Color bottom)
    {
        const Vector2 a{x + skew, y}, b{x + w + skew, y}, c{x + w, y + h}, d{x, y + h};
        DrawTriangle(a, d, c, bottom);
        DrawTriangle(a, c, b, top);
    }

    void background(int w, int h, double t)
    {
        DrawRectangleGradientV(0, 0, w, h, Color{8, 4, 5, 255}, Color{70, 6, 10, 255});
        // sweeping stage lights
        for (int i = 0; i < 3; ++i)
        {
            const float cx = w * (0.2f + 0.3f * i) + 60.0f * std::sin(t * 0.5 + i * 2.1);
            const Color beam{255, 220, 200, 14};
            DrawTriangle(Vector2{cx, -20.0f}, Vector2{cx - 150.0f, (float)h}, Vector2{cx + 150.0f, (float)h}, beam);
        }
        // chain-link pattern
        for (int x = -h; x < w; x += 28)
        {
            DrawLineEx(Vector2{(float)x, (float)h}, Vector2{(float)x + h * 0.35f, h * 0.65f}, 1.0f, Color{255, 255, 255, 10});
            DrawLineEx(Vector2{(float)x + h * 0.35f, (float)h}, Vector2{(float)x, h * 0.65f}, 1.0f, Color{255, 255, 255, 10});
        }
        DrawRectangleGradientV(0, h - 120, w, 120, Color{0, 0, 0, 0}, Color{0, 0, 0, 200});
    }

    [[noreturn]] void launch(const Settings &s)
    {
        setenv("PS2X_FIELD_DISPLAY", "1", 0);
        const std::string iso = gameDir() + "/" + kIso;
        setenv("PS2X_CD_IMAGE", iso.c_str(), 0);
        if (s.renderer == 0)
        {
            setenv("PS2X_RENDERER", "gpu", 1);
            setenv("PS2X_GPU_SCALE", std::to_string(s.scale).c_str(), 1);
        }
        else
            unsetenv("PS2X_RENDERER");
        setenv("PS2X_ASPECT", kAspectEnv[s.aspect], 1);
        setenv("PS2X_GPU_TEXSHARP", kSharpEnv[s.sharp], 1); // crisper edges on enlarged crowd / floor / clothing textures
        if (s.aspect == 1)
            setenv("PS2X_WIDESCREEN", "1", 1); // wider 3D view rather than a stretched 4:3 picture
        else
            unsetenv("PS2X_WIDESCREEN");
        if (s.fullscreen)
            setenv("PS2X_FULLSCREEN", "1", 1);
        else
            unsetenv("PS2X_FULLSCREEN");
        if (s.perf)
            setenv("PS2X_PERF_LOG", "1", 1);
        // extras: each is on unless switched off here; capture only when asked for this run
        if (s.texhd) unsetenv("PS2X_TEX_HD"); else setenv("PS2X_TEX_HD", "0", 1);
        if (s.moviehd) unsetenv("PS2X_MOVIE_HD"); else setenv("PS2X_MOVIE_HD", "0", 1);
        if (s.movie60) unsetenv("PS2X_MOVIE_60"); else setenv("PS2X_MOVIE_60", "0", 1);
        if (s.unlock) setenv("PS2X_UNLOCK_ALL", "1", 1); else unsetenv("PS2X_UNLOCK_ALL");
        if (s.prompts) setenv("PS2X_PROMPTS", kPromptEnv[s.prompts], 1); else unsetenv("PS2X_PROMPTS");
        if (s.sfxgauss) setenv("PS2X_SPU2_INTERP", "gauss", 1); else unsetenv("PS2X_SPU2_INTERP");
        if (s.capture && s.renderer == 0) setenv("PS2X_TEX_DUMP", "1", 1); else unsetenv("PS2X_TEX_DUMP");
        const int log = open("run.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (log >= 0)
        {
            dup2(log, 1);
            dup2(log, 2);
            close(log);
        }
        execl(kGame, kGame, kElf, static_cast<char *>(nullptr));
        std::perror("launch failed");
        std::exit(1);
    }
}

int main(int argc, char **argv)
{
    const std::string dir = gameDir();
    if (chdir(dir.c_str()) != 0)
        return 1;
    const char *selfTest = argc >= 3 && !std::strcmp(argv[1], "--selftest") ? argv[2] : nullptr;
    const bool selfTestExtras = selfTest && argc >= 4 && !std::strcmp(argv[3], "extras");

    Settings s;
    load(s);

    const int W = 960, H = 600;
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    InitWindow(W, H, "Def Jam Vendetta - Launcher");
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    const Font titleFont = loadFont(96, true);
    const Font uiFont = loadFont(40, false);

    // Optional cover picture supplied by the player (not part of the repository): launcher_art/cover.png or .jpg
    Texture2D cover{};
    for (const char *path : {"launcher_art/cover.png", "launcher_art/cover.jpg", "launcher_art/cover.jpeg",
                             "launcher_art/boxart.png", "launcher_art/boxart.jpg"})
        if (cover.id == 0 && FileExists(path))
        {
            cover = LoadTexture(path);
            if (cover.id != 0)
            {
                GenTextureMipmaps(&cover);
                SetTextureFilter(cover, TEXTURE_FILTER_TRILINEAR);
            }
        }
    const bool hasCover = cover.id != 0;

    bool haveGame = FileExists(kGame);
    bool haveIso = FileExists(kIso);
    bool haveDisc = FileExists(kElf);
    bool ready = haveGame && haveIso && haveDisc;
    const bool selfTestSetup = selfTest && argc >= 4 && !std::strcmp(argv[3], "setup");
    Setup setup;
    if (selfTestSetup)
    {
        ready = haveDisc = haveIso = false;
        setup.found = "/home/you/Games/Def Jam - Vendetta (USA).iso";
    }
    else if (!haveDisc || !haveIso)
        startSearch(setup); // look for the disc file while the window is already up

    const int nTex = countFiles("textures_hd", ".png");
    const int nMovies = countFiles("movies_hd", ".h264", ".x2.", false);
    const int nSmooth = countFiles("movies_hd", ".x2.h264");
    const int nPrompts[3] = {1, countFiles("textures_prompts/xbox", ".png"), countFiles("textures_prompts/switch", ".png")};

    enum Item { Play, Resolution, Display, Aspect, Sharpen, Renderer, Extras, Quit, HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Back };
    static const Item kMainPage[] = {Play, Resolution, Display, Aspect, Sharpen, Renderer, Extras, Quit};
    static const Item kExtrasPage[] = {HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Back};
    bool extras = selfTestExtras;
    int selected = 0;
    bool start = false, quit = false;
    int frames = 0;

    while (!WindowShouldClose() && !start && !quit)
    {
        const double t = GetTime();
        int move = 0, change = 0;
        bool accept = false;
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) move = 1;
        if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) move = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) change = 1;
        if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) change = -1;
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) accept = true;
        bool back = IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE);
        for (int pad = 0; pad < 4; ++pad)
        {
            if (!IsGamepadAvailable(pad))
                continue;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_DOWN)) move = 1;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_UP)) move = -1;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) change = 1;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_LEFT_FACE_LEFT)) change = -1;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_MIDDLE_RIGHT))
                accept = true;
            if (IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT))
                back = true;
        }
        // ---- first-time setup ----
        const bool needDisc = !haveDisc || !haveIso;
        std::string foundDisc, setupNote;
        {
            std::lock_guard<std::mutex> g(setup.lock);
            foundDisc = setup.found;
            setupNote = setup.note;
        }
        if (!ready && !selfTest)
        {
            if (setup.pid > 0)
            {
                int status = 0;
                if (waitpid(setup.pid, &status, WNOHANG) == setup.pid)
                {
                    setup.pid = -1;
                    haveGame = FileExists(kGame);
                    haveIso = FileExists(kIso);
                    haveDisc = FileExists(kElf);
                    ready = haveGame && haveIso && haveDisc;
                    setup.failed = !ready;
                    const std::string line = lastLogLine();
                    std::lock_guard<std::mutex> g(setup.lock);
                    setup.note = ready ? "" : (line.empty() ? "Setup stopped" : line);
                }
                else if (t >= setup.nextPoll)
                {
                    setup.nextPoll = t + 0.5;
                    const std::string line = lastLogLine();
                    std::lock_guard<std::mutex> g(setup.lock);
                    if (!line.empty())
                        setup.note = line;
                }
            }
            else
            {
                if (IsFileDropped())
                {
                    const FilePathList dropped = LoadDroppedFiles();
                    if (dropped.count > 0)
                    {
                        const std::string path = dropped.paths[0];
                        std::lock_guard<std::mutex> g(setup.lock);
                        if (hasExt(path, ".iso") || hasExt(path, ".chd"))
                        {
                            setup.found = path;
                            setup.note.clear();
                            setup.failed = false;
                        }
                        else
                            setup.note = "That is not an .iso or .chd file";
                    }
                    UnloadDroppedFiles(dropped);
                }
                if (needDisc && IsKeyPressed(KEY_O))
                    startChooser(setup);
            }
        }
        else if (IsFileDropped())
            UnloadDroppedFiles(LoadDroppedFiles());
        const bool setupBusy = setup.pid > 0;

        const Item *items = extras ? kExtrasPage : kMainPage;
        const int Count = extras ? 9 : 8;
        const auto isAction = [](Item it) { return it == Play || it == Quit || it == Extras || it == Back; };

        const float rowX = hasCover ? 548.0f : 150.0f, rowY0 = hasCover ? 176.0f : 228.0f, rowH = std::fmin(40.0f, (540.0f - rowY0) / (extras ? 9 : 8)), rowW = hasCover ? 372.0f : 660.0f;
        const float labelSize = hasCover ? 19.0f : (rowH < 38.0f ? 22.0f : 26.0f), valueSize = hasCover ? 16.0f : (rowH < 38.0f ? 20.0f : 24.0f);
        const Vector2 mouse = GetMousePosition();
        for (int i = 0; i < Count; ++i)
        {
            const Rectangle r{rowX, rowY0 + i * rowH, rowW, rowH - 6.0f};
            if (CheckCollisionPointRec(mouse, r))
            {
                if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f)
                    selected = i;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    selected = i;
                    if (isAction(items[i]))
                        accept = true;
                    else
                        change = mouse.x < rowX + rowW * 0.72f ? -1 : 1;
                }
            }
        }

        selected = (selected + move + Count) % Count;
        const Item cur = items[selected];
        if (isAction(cur))
            change = 0;
        else if (accept && change == 0)
            change = 1;
        if (change != 0)
        {
            switch (cur)
            {
            case Resolution:
            {
                // 1x-6x, then 8x/10x/12x: more than a 4K screen can show, shrunk to fit, which smooths edges
                static const int kScales[] = {1, 2, 3, 4, 5, 6, 8, 10, 12};
                int at = 0;
                for (int k = 0; k < 9; ++k)
                    if (kScales[k] == s.scale)
                        at = k;
                s.scale = kScales[(at + change + 9) % 9];
                break;
            }
            case Display: s.fullscreen ^= 1; break;
            case Aspect: s.aspect = (s.aspect + change + 3) % 3; break;
            case Sharpen: s.sharp = (s.sharp + change + 5) % 5; break;
            case Renderer: s.renderer ^= 1; break;
            case Perf: s.perf ^= 1; break;
            case HdTex: s.texhd ^= 1; break;
            case HdMovies: s.moviehd ^= 1; break;
            case Smooth: s.movie60 ^= 1; break;
            case SfxFilter: s.sfxgauss ^= 1; break;
            case Prompts: s.prompts = (s.prompts + change + 3) % 3; break;
            case Unlock: s.unlock ^= 1; break;
            case Capture: s.capture ^= 1; break;
            default: break;
            }
            save(s);
        }
        if (accept && cur == Play && ready) start = true;
        else if (accept && cur == Play && !selfTest && !setupBusy)
        {
            if (!needDisc)
                startInstall(setup, "");            // disc is here, the game program is not
            else if (!foundDisc.empty())
                startInstall(setup, foundDisc);
            else
                startChooser(setup);
        }
        if (accept && cur == Quit) quit = true;
        if (accept && cur == Extras) { extras = true; selected = 0; }
        else if (extras && (back || (accept && cur == Back))) { extras = false; selected = 6; }
        else if (back) quit = true;
        items = extras ? kExtrasPage : kMainPage;
        const int rows = extras ? 9 : 8;

        BeginDrawing();
        if (hasCover)
        {
            // The cover fills the window: a slow camera tilt from the figure at the top down to the ring and back,
            // with a slight push-in, embers rising from the fiery sky and a faint flicker of the light.
            const float zoom = 1.07f + 0.02f * std::sin(t * 0.21);
            const float sw = W * zoom, sh = cover.height * (sw / cover.width);
            const float travel = sh - H;
            const float phase = 0.5f - 0.5f * std::cos(t * (2.0 * PI / 56.0)); // 0 -> 1 -> 0 every 56 s, eased
            const float oy = -(0.04f + 0.88f * phase) * travel;
            const float ox = -(sw - W) * (0.5f + 0.25f * std::sin(t * 0.13));
            const unsigned char lum = (unsigned char)(232 + 14 * std::sin(t * 1.7) * std::sin(t * 0.37));
            DrawTexturePro(cover, Rectangle{0, 0, (float)cover.width, (float)cover.height}, Rectangle{ox, oy, sw, sh},
                           Vector2{0, 0}, 0.0f, Color{lum, lum, lum, 255});
            BeginBlendMode(BLEND_ADDITIVE);
            for (int i = 0; i < 70; ++i)
            {
                const float seed = i * 12.9898f;
                const float speed = 18.0f + 34.0f * (0.5f + 0.5f * std::sin(seed * 3.1f));
                const float life = std::fmod((float)t * speed + i * 97.0f, (float)H + 80.0f);
                const float ex = std::fmod(i * 137.5f, (float)W) + 26.0f * std::sin(t * 0.8 + seed) + life * 0.08f;
                const float ey = H + 20.0f - life;
                const float fade = std::fmin(1.0f, life / 120.0f) * (1.0f - life / (H + 80.0f));
                const float flick = 0.6f + 0.4f * std::sin(t * 9.0 + seed * 5.0f);
                const float r = 1.2f + 1.6f * (0.5f + 0.5f * std::sin(seed * 7.7f));
                DrawCircleV(Vector2{ex, ey}, r * 2.6f, Color{255, 90, 20, (unsigned char)(40 * fade * flick)});
                DrawCircleV(Vector2{ex, ey}, r, Color{255, 190, 90, (unsigned char)(210 * fade * flick)});
            }
            EndBlendMode();
            // darken the right side for the menu and the bottom edge for the help text
            DrawRectangleGradientH(W / 2 - 40, 0, W / 2 + 40, H, Color{0, 0, 0, 0}, Color{0, 0, 0, 215});
            DrawRectangleGradientV(0, H - 110, W, 110, Color{0, 0, 0, 0}, Color{0, 0, 0, 220});
        }
        else
            background(W, H, t);

        if (!hasCover)
        {
        // title plate
        slab(60.0f, 54.0f, 840.0f, 128.0f, 36.0f, Color{235, 235, 240, 255}, Color{120, 122, 130, 255});
        slab(68.0f, 60.0f, 824.0f, 116.0f, 33.0f, Color{22, 22, 26, 255}, Color{6, 6, 8, 255});
        const char *title = "DEF JAM VENDETTA";
        float titleSize = 84.0f;
        while (textWidth(titleFont, title, titleSize) > 760.0f)
            titleSize -= 2.0f;
        const float tx = 480.0f + 16.0f - textWidth(titleFont, title, titleSize) / 2.0f;
        text(titleFont, title, tx + 4.0f, 76.0f + 4.0f, titleSize, Color{150, 10, 16, 255});
        text(titleFont, title, tx, 76.0f, titleSize, Color{245, 245, 248, 255});
        const char *sub = "RECOMPILED FOR LINUX";
        text(uiFont, sub, 480.0f - textWidth(uiFont, sub, 20.0f) / 2.0f, 192.0f, 20.0f, Color{240, 200, 60, 255});
        }
        else
        {
            const char *sub = "RECOMPILED FOR LINUX";
            text(uiFont, sub, 548.0f + 186.0f - textWidth(uiFont, sub, 18.0f) / 2.0f, 150.0f, 18.0f, Color{240, 200, 60, 255});
        }

        char value[96];
        for (int i = 0; i < rows; ++i)
        {
            const Item item = items[i];
            const float y = rowY0 + i * rowH;
            const bool on = i == selected;
            const bool disabled = item == Play && !ready && setupBusy;
            const float pulse = on ? 0.5f + 0.5f * std::sin(t * 6.0) : 0.0f;
            if (on)
                slab(rowX - 14.0f, y - 2.0f, rowW + 28.0f, rowH - 2.0f, 12.0f,
                     Color{(unsigned char)(200 + 40 * pulse), 24, 30, 255}, Color{120, 8, 12, 255});
            else
                slab(rowX, y, rowW, rowH - 6.0f, 10.0f, Color{0, 0, 0, 120}, Color{0, 0, 0, 170});
            const char *label = "";
            value[0] = 0;
            switch (item)
            {
            case Play:
                if (ready) label = "PLAY";
                else if (setupBusy) label = "SETTING UP...";
                else if (!needDisc) label = "GET THE GAME";
                else if (!foundDisc.empty()) label = "USE THIS DISC";
                else label = setup.searching ? "FINDING DISC..." : "ADD YOUR DISC";
                break;
            case Resolution:
                label = hasCover ? "RES" : "RESOLUTION";
                if (s.renderer == 0)
                {
                    std::snprintf(value, sizeof(value), "%s", scaleName(s.scale));
                }
                else
                    std::snprintf(value, sizeof(value), "PS2 original  (software)");
                break;
            case Display: label = "DISPLAY"; std::snprintf(value, sizeof(value), "%s", s.fullscreen ? "Fullscreen" : "Windowed"); break;
            case Aspect: label = "ASPECT"; std::snprintf(value, sizeof(value), "%s", kAspectNames[s.aspect]); break;
            case Sharpen: label = hasCover ? "SHARPEN" : "SHARPENING"; std::snprintf(value, sizeof(value), "%s", kSharpNames[s.sharp]); break;
            case Renderer: label = "RENDERER"; std::snprintf(value, sizeof(value), "%s", hasCover ? (s.renderer ? "Software" : "GPU") : kRendererNames[s.renderer]); break;
            case Perf: label = hasCover ? "PERF LOG" : "PERFORMANCE LOG"; std::snprintf(value, sizeof(value), "%s", s.perf ? "On (run.log)" : "Off"); break;
            case Quit: label = "QUIT"; break;
            case Extras: label = hasCover ? "EXTRAS  >" : "EXTRAS AND HI-RES  >"; break;
            case Back: label = "<  BACK"; break;
            case HdTex:
                label = hasCover ? "HI-RES IMAGES" : "HI-RES TEXT AND TEXTURES";
                if (nTex == 0) std::snprintf(value, sizeof(value), "None installed");
                else if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else if (s.texhd) std::snprintf(value, sizeof(value), "On (%d)", nTex);
                else std::snprintf(value, sizeof(value), "Off");
                break;
            case HdMovies:
                label = hasCover ? "HI-RES MOVIES" : "HI-RES MOVIES";
                if (nMovies == 0) std::snprintf(value, sizeof(value), "None installed");
                else if (s.moviehd) std::snprintf(value, sizeof(value), "On (%d)", nMovies);
                else std::snprintf(value, sizeof(value), "Off (original)");
                break;
            case Smooth:
                label = "60 FPS MOVIES";
                if (nSmooth == 0) std::snprintf(value, sizeof(value), "None made");
                else if (!s.moviehd) std::snprintf(value, sizeof(value), "Needs hi-res movies");
                else if (s.movie60) std::snprintf(value, sizeof(value), "On (%d of %d)", nSmooth, nMovies);
                else std::snprintf(value, sizeof(value), "Off (30 fps)");
                break;
            case Prompts:
                label = hasCover ? "BUTTONS" : "BUTTON PROMPTS";
                if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else if (nPrompts[s.prompts] == 0) std::snprintf(value, sizeof(value), "%s (not made)", kPromptNames[s.prompts]);
                else std::snprintf(value, sizeof(value), "%s", kPromptNames[s.prompts]);
                break;
            case SfxFilter:
                label = hasCover ? "SFX FILTER" : "SOUND EFFECT FILTER";
                std::snprintf(value, sizeof(value), "%s", s.sfxgauss ? "Console (softer)" : "Off (sharper)");
                break;
            case Unlock:
                label = "UNLOCK ALL";
                std::snprintf(value, sizeof(value), "%s", s.unlock ? "On" : "Off");
                break;
            case Capture:
                label = hasCover ? "CAPTURE" : "CAPTURE GAME IMAGES";
                if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else std::snprintf(value, sizeof(value), "%s", s.capture ? "Next run only" : "Off");
                break;
            }
            const Color fg = disabled ? Color{150, 150, 150, 255} : (on ? Color{255, 255, 255, 255} : Color{215, 215, 220, 255});
            text(uiFont, label, rowX + 26.0f, y + (hasCover ? 8.0f : 5.0f), item == Play ? labelSize + 4.0f : labelSize, item == Play && ready && !on ? Color{240, 200, 60, 255} : fg);
            if (value[0])
            {
                const float vw = textWidth(uiFont, value, valueSize);
                const float vx = rowX + rowW - 46.0f - vw;
                text(uiFont, value, vx, y + (hasCover ? 9.0f : 7.0f), valueSize, on ? Color{255, 230, 120, 255} : Color{200, 200, 205, 255});
                if (on)
                {
                    text(uiFont, "<", vx - 22.0f, y + 7.0f, valueSize + 2.0f, WHITE);
                    text(uiFont, ">", rowX + rowW - 34.0f, y + 7.0f, valueSize + 2.0f, WHITE);
                }
            }
        }

        if (!ready)
        {
            // one line saying where setup stands, one line saying what to do
            std::string line1, line2;
            Color c1{255, 255, 255, 240};
            if (setupBusy)
            {
                line1 = setupNote.empty() ? "Working..." : setupNote;
                line2 = "Setting up: extracting your disc takes a few minutes. Details are written to install.log";
            }
            else if (setup.failed)
            {
                line1 = "Setup stopped: " + setupNote;
                line2 = "See install.log in the game folder.   Enter: try again";
                c1 = Color{255, 120, 120, 255};
            }
            else if (!needDisc)
            {
                line1 = "Your disc is ready. The game program is missing.";
                line2 = "Enter: download it (or build it if this system needs that)";
            }
            else if (!foundDisc.empty())
            {
                line1 = "Found: " + foundDisc;
                line2 = "Enter: use this file     O: choose another     or drag an .iso / .chd onto this window";
            }
            else
            {
                line1 = !setupNote.empty() ? setupNote : (setup.searching ? "Looking for your Def Jam Vendetta disc file on this computer..."
                                                                          : "No disc file found on this computer.");
                line2 = "Drag your .iso or .chd onto this window, or press Enter to choose it";
            }
            while (line1.size() > 24 && textWidth(uiFont, line1.c_str(), 16.0f) > 920.0f) // keep the end: the file name
                line1 = "..." + line1.substr(line1.size() > 12 ? 9 : 0);
            text(uiFont, line1.c_str(), 480.0f - textWidth(uiFont, line1.c_str(), 16.0f) / 2.0f, 550.0f, 16.0f, c1);
            text(uiFont, line2.c_str(), 480.0f - textWidth(uiFont, line2.c_str(), 14.0f) / 2.0f, 574.0f, 14.0f, Color{240, 200, 60, 235});
        }
        else if (extras)
        {
            const char *help = "";
            switch (items[selected])
            {
            case HdTex: help = "Sharper menu text, icons and fighter textures from textures_hd/. Off shows the original ones."; break;
            case HdMovies: help = "Plays the re-made 2560 x 1792 movies from movies_hd/. Off plays the movies on the disc."; break;
            case Smooth: help = "Plays the 60 fps versions where they exist. Off plays the re-made movies at their original 30 fps."; break;
            case Prompts: help = "Shows Xbox or Switch button letters in menus instead of the PlayStation symbols. Matched by button position."; break;
            case SfxFilter: help = "Blends sound effects the way the PS2's sound chip did. Music and movie sound are not affected."; break;
            case Unlock: help = "Every fighter, stage and gallery picture is unlocked. A user record saved while this is on keeps them."; break;
            case Capture: help = "Saves every image the game draws to textures_dump/ for upscaling. Slower. Switches itself off after one run."; break;
            case Perf: help = "Writes speed measurements to run.log once a second."; break;
            default: help = "Esc / Circle: back to the main menu"; break;
            }
            text(uiFont, help, 480.0f - textWidth(uiFont, help, 15.0f) / 2.0f, 552.0f, 15.0f, Color{230, 220, 190, 230});
        }
        else
        {
            const char *help = "Arrows / D-pad: choose and change     Enter / Cross / Start: select     Esc: quit";
            text(uiFont, help, 480.0f - textWidth(uiFont, help, 16.0f) / 2.0f, 552.0f, 16.0f, Color{200, 200, 205, 200});
        }
        const char *keys = ready ? "In game:  F1 or L3+R3 settings   F11 fullscreen   Arrows + Z X C V   Enter = Start" : "";
        text(uiFont, keys, 480.0f - textWidth(uiFont, keys, 14.0f) / 2.0f, 574.0f, 14.0f, Color{160, 160, 165, 200});
        EndDrawing();

        if (selfTest && ++frames == 5)
        {
            Image img = LoadImageFromScreen();
            ExportImage(img, selfTest);
            UnloadImage(img);
            quit = true;
        }
    }

    CloseWindow();
    if (start)
    {
        save(s);
        launch(s);
    }
    return 0;
}
