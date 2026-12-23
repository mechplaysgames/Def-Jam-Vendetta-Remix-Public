// Launcher for the recompiled game: pick display options, then start ps2EntryRunner.
// Original artwork only (drawn with shapes and a system font); no game assets are used.
// Build: tools/launcher/build_launcher.sh (inside the ps2dev distrobox). Run on the host: ./DefJamLauncher
#include "raylib.h"
#include "../input/ps2x_controls.h"
#include "ps2x_window_check.h"
#include "ps2x_aspect.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <functional>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <filesystem>
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#if defined(_WIN32)
// Windows (MinGW-w64). windows.h is kept out of this file because its names collide with raylib's; the one
// thing that needs it, the file chooser, is in launcher_win.cpp.
#include <direct.h>
#include <fstream>
#include <io.h>
#include <process.h>
#include <stdlib.h>
std::string ps2xWinChooseDisc(); // launcher_win.cpp: the standard "Open" box; empty if cancelled
std::string ps2xWinSystemInfo(); // launcher_win.cpp: Windows version, processor and memory, for problem reports
std::string ps2xWinHttpGet(const std::string &url); // launcher_win.cpp: a web page as a string (the update check)
int ps2xWinRun(const std::string &commandLine, const std::function<void(const std::string &)> &onLine); // launcher_win.cpp
extern "C" __declspec(dllimport) int __stdcall CreateHardLinkA(const char *newName, const char *existingName, void *security);
static inline int ps2xSetEnv(const char *name, const char *value, int overwrite)
{
    if (!overwrite && std::getenv(name))
        return 0;
    return _putenv_s(name, value);
}
static inline int ps2xUnsetEnv(const char *name) { return _putenv_s(name, ""); }
#define setenv ps2xSetEnv
#define unsetenv ps2xUnsetEnv
#define chdir _chdir
#else
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

// GLFW (built into raylib): true only for a joystick with a controller mapping, so a microphone or an RGB
// controller that reports itself as a joystick is not shown as "the controller".
extern "C" int glfwJoystickIsGamepad(int jid);
extern "C" const char *glfwGetJoystickName(int jid);

#ifndef DJV_VERSION
#define DJV_VERSION "v0.2.9-test" // shown in the launcher's status bar; update for each release
#endif

namespace
{
    struct Settings
    {
        int scale = 10;     // PS2X_GPU_SCALE (10x: above a 4K screen, shrunk to fit, which smooths edges)
        int fullscreen = 0; // PS2X_FULLSCREEN
        int aspect = 1;     // a place in ps2x_aspect::kShapes: 1 = 16:9 widescreen
        int renderer = 0;   // 0 = gpu, 1 = software
        int perf = 0;       // PS2X_PERF_LOG
        int sharp = 3;      // texture sharpening: 0 off, 1 light, 2 medium, 3 strong, 4 max (PS2X_GPU_TEXSHARP)
        int texhd = 1;      // hi-res replacement images from textures_hd/ (PS2X_TEX_HD)
        int moviehd = 1;    // re-made movies from movies_hd/ (PS2X_MOVIE_HD)
        int movie60 = 1;    // 60 fps files of the re-made movies (PS2X_MOVIE_60)
        int prompts = 0;    // button prompts: 0 PlayStation (as on the disc), 1 Xbox, 2 Switch (PS2X_PROMPTS)
        int unlock = 0;     // every fighter and stage selectable (PS2X_UNLOCK_ALL)
        int sfxgauss = 0;   // sound-effect voices blended the way the console did (PS2X_SPU2_INTERP=gauss)
        int vibration = 3;  // controller vibration: 0 off, 1 low, 2 medium, 3 full (PS2X_RUMBLE)
        int musicvol = 100; // music and movie sound, percent (PS2X_VOL_MUSIC)
        int sfxvol = 100;   // sound effects, percent (PS2X_VOL_SFX)
        int fps = 0;        // frame-rate counter in the corner (PS2X_FPS_COUNTER)
        int focuspause = 1; // pause while the game window is in the background (PS2X_FOCUS_PAUSE)
        int keyboardplayer = 1; // 2: the keys play player 2 when player 1 has a controller (PS2X_KEYBOARD_PLAYER)
        int skipintro = 0;  // skip the EA logo and the intro movie (PS2X_SKIP_INTRO)
        int updatecheck = 1; // look on GitHub for a newer release when the launcher opens
        int hidecursor = 1; // no mouse pointer over the game in full screen (PS2X_HIDE_CURSOR)
        int achtoasts = 1;  // achievement pop-ups in the game (PS2X_ACH_TOASTS)
        int recording = 0;  // recording mode: nothing extra on screen (PS2X_RECORDING)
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

    const char *kSharpNames[] = {"Off", "Light", "Medium", "Strong", "Max"};
    const char *kSharpEnv[] = {"0", "1 16", "1 24", "2 24", "2 0"};
    const char *kPromptNames[] = {"PlayStation", "Xbox", "Switch"};
    const char *kPromptEnv[] = {"", "xbox", "switch"};
    const char *kRendererNames[] = {"GPU (OpenGL 4.5)", "Software"};
    const char *kIso = "iso/Def Jam - Vendetta (USA).iso";
#if defined(_WIN32)
    const char *kSubtitle = "RECOMPILED FOR WINDOWS";
    const char *kDiscTypes = ".iso or .chd";
#else
    const char *kSubtitle = "RECOMPILED FOR LINUX";
    const char *kDiscTypes = ".iso or .chd";
#endif
#if defined(_WIN32)
    const char *kGame = "ps2EntryRunner.exe"; // the Windows package is one flat folder
#else
    const char *kGame = "tools/PS2Recomp/out/build/ps2xRuntime/ps2EntryRunner";
#endif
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
        case 12: return "4K + smoothest";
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
            const std::string name = lower(path.substr(path.find_last_of("/\\") + 1));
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

    // What a path is. Folder links are not reported as folders, so the search never follows them.
    struct PathInfo
    {
        bool dir = false, file = false;
        long long size = 0;
    };

    bool pathInfo(const std::string &path, PathInfo &out)
    {
#if defined(_WIN32)
        struct _stat64 sb; // the plain stat has a 32-bit size here, too small for a disc image
        if (_stat64(path.c_str(), &sb) != 0)
            return false;
        out.dir = (sb.st_mode & _S_IFDIR) != 0;
        out.file = (sb.st_mode & _S_IFREG) != 0;
        out.size = static_cast<long long>(sb.st_size);
        return true;
#else
        struct stat sb;
        if (lstat(path.c_str(), &sb) != 0)
            return false;
        out.dir = S_ISDIR(sb.st_mode);
        if (S_ISREG(sb.st_mode) || S_ISLNK(sb.st_mode))
        {
            struct stat target;
            if (stat(path.c_str(), &target) == 0 && S_ISREG(target.st_mode))
            {
                out.file = true;
                out.size = static_cast<long long>(target.st_size);
            }
        }
        return true;
#endif
    }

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
            if (e->d_name[0] == '.' || e->d_name[0] == '$')
                continue;
#if defined(_WIN32)
            if (depth <= 1 && (!strcmp(e->d_name, "Windows") || !strncmp(e->d_name, "Program", 7) || !strcmp(e->d_name, "AppData")))
                continue; // system folders: large, and never where a disc image is kept
#endif
            const std::string path = dir + "/" + e->d_name;
            PathInfo info;
            if (!pathInfo(path, info))
                continue;
            if (info.dir)
                subdirs.push_back(path);
            else if (info.file && (hasExt(path, ".iso") || hasExt(path, ".chd")))
            {
                if (looksLikeDisc(path, info.size))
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
#if defined(_WIN32)
        int pid = -1;                  // 1 while the setup thread runs
        std::atomic<bool> done{false}; // set by the setup thread when it has finished
#else
        pid_t pid = -1;                // install.sh while it runs
#endif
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
#if defined(_WIN32)
            if (const char *home = std::getenv("USERPROFILE"))
            {
                std::string h(home);
                for (char &c : h)
                    if (c == '\\')
                        c = '/';
                roots.push_back(h);
            }
            for (char drive = 'C'; drive <= 'Z'; ++drive)
            {
                PathInfo info;
                const std::string root = std::string(1, drive) + ":";
                if (pathInfo(root + "/", info) && info.dir)
                    roots.push_back(root);
            }
#else
            if (const char *home = std::getenv("HOME"))
                roots.push_back(home);
            if (const char *user = std::getenv("USER"))
                roots.push_back(std::string("/run/media/") + user);
            roots.push_back("/media");
            roots.push_back("/mnt");
#endif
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
#if defined(_WIN32)
            std::string out = ps2xWinChooseDisc();
            for (char &c : out)
                if (c == '\\')
                    c = '/';
#else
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
#endif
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
#if defined(_WIN32)
    // Windows has no shell or Python to hand the work to, so the disc setup is done here: check the ISO, put it
    // in iso/ (a hard link when it is on the same drive, otherwise a copy) and extract its files into disc/.
    // Progress goes to install.log as "==> ..." lines, which the window shows like install.sh's on Linux.
    void setupLog(const std::string &line)
    {
        if (FILE *f = std::fopen("install.log", "a"))
        {
            std::fprintf(f, "==> %s\n", line.c_str());
            std::fclose(f);
        }
    }

    unsigned rd32(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<unsigned>(p[3]) << 24); }

    // ISO9660 directory walk (same logic as tools/chd2iso/isoextract.py).
    bool isoWalk(FILE *iso, unsigned blk, unsigned lba, unsigned size, const std::string &out, int &files, int depth)
    {
        if (depth > 16 || size > (64u << 20))
            return false;
        std::vector<unsigned char> data(size);
        if (_fseeki64(iso, static_cast<long long>(lba) * blk, SEEK_SET) != 0 || std::fread(data.data(), 1, size, iso) != size)
            return false;
        std::vector<unsigned char> chunk(1u << 22);
        size_t i = 0;
        while (i < data.size())
        {
            const unsigned len = data[i];
            if (len == 0) // records do not cross sector boundaries
            {
                i = (i / blk + 1) * blk;
                continue;
            }
            if (i + len > data.size() || len < 34)
                return false;
            const unsigned char *rec = &data[i];
            i += len;
            const unsigned elba = rd32(rec + 2), esz = rd32(rec + 10), flags = rec[25], nl = rec[32];
            if (33 + nl > len || (nl == 1 && rec[33] <= 1))
                continue;
            std::string name(reinterpret_cast<const char *>(rec + 33), nl);
            const size_t semi = name.find(';');
            if (semi != std::string::npos)
                name.resize(semi);
            while (!name.empty() && name.back() == '.')
                name.pop_back();
            if (name.empty() || name.find_first_of("/\\:") != std::string::npos || name == "..")
                continue;
            const std::string path = out + "/" + name;
            if (flags & 2)
            {
                _mkdir(path.c_str());
                if (!isoWalk(iso, blk, elba, esz, path, files, depth + 1))
                    return false;
            }
            else
            {
                FILE *o = std::fopen(path.c_str(), "wb");
                if (!o || _fseeki64(iso, static_cast<long long>(elba) * blk, SEEK_SET) != 0)
                {
                    if (o)
                        std::fclose(o);
                    return false;
                }
                unsigned left = esz;
                bool ok = true;
                while (left && ok)
                {
                    const size_t want = left < chunk.size() ? left : chunk.size();
                    ok = std::fread(chunk.data(), 1, want, iso) == want && std::fwrite(chunk.data(), 1, want, o) == want;
                    left -= static_cast<unsigned>(want);
                }
                std::fclose(o);
                if (!ok)
                    return false;
                if (++files % 200 == 0)
                    setupLog("Extracting the disc: " + std::to_string(files) + " files");
            }
        }
        return true;
    }

    bool winExtract(); // below: extracts iso/ into disc/
    bool winSetup(const std::string &disc)
    {
        if (disc.empty())
        {
            setupLog("Choose your disc file first");
            return false;
        }
        if (hasExt(disc, ".chd"))
        {
            // chd2iso_native.exe (tools/chd2iso, built with libchdr) writes the ISO into the game folder; its
            // progress lines go to the window and install.log.
            _mkdir("iso");
            PathInfo have;
            if (!(pathInfo(kIso, have) && have.file && have.size == kIsoBytes))
            {
                setupLog("Converting the .chd to an .iso (a few minutes)");
                const int code = ps2xWinRun("\"chd2iso_native.exe\" \"" + disc + "\" \"" + kIso + "\"",
                                            [](const std::string &line) { setupLog(line); });
                if (code == -1)
                {
                    setupLog("chd2iso_native.exe is missing: download the Windows package again");
                    return false;
                }
                PathInfo made;
                if (code != 0 || !(pathInfo(kIso, made) && made.file))
                    return false; // the converter said why
                if (made.size != kIsoBytes)
                {
                    std::remove(kIso);
                    setupLog("This .chd is not the USA disc (SLUS-20639): its ISO is not 2,216,034,304 bytes");
                    return false;
                }
            }
            return winExtract();
        }
        if (!hasExt(disc, ".iso"))
        {
            setupLog(std::string("The disc must be an ") + kDiscTypes + " file");
            return false;
        }
        PathInfo info;
        if (!pathInfo(disc, info) || !info.file)
        {
            setupLog("Cannot open the disc file");
            return false;
        }
        if (info.size != kIsoBytes)
        {
            setupLog("This is not the USA disc (SLUS-20639): the ISO should be exactly 2,216,034,304 bytes");
            return false;
        }
        _mkdir("iso");
        PathInfo have;
        if (!(pathInfo(kIso, have) && have.file && have.size == kIsoBytes))
        {
            std::remove(kIso);
            setupLog("Placing the disc image in the game folder");
            if (!CreateHardLinkA(kIso, disc.c_str(), nullptr))
            {
                FILE *in = std::fopen(disc.c_str(), "rb");
                FILE *out = std::fopen((std::string(kIso) + ".part").c_str(), "wb");
                std::vector<unsigned char> buf(1u << 23);
                long long done = 0;
                bool ok = in && out;
                int lastPct = -1;
                while (ok && done < kIsoBytes)
                {
                    const size_t n = std::fread(buf.data(), 1, buf.size(), in);
                    if (n == 0)
                        break;
                    ok = std::fwrite(buf.data(), 1, n, out) == n;
                    done += static_cast<long long>(n);
                    const int pct = static_cast<int>(done * 100 / kIsoBytes);
                    if (pct / 5 != lastPct / 5)
                        setupLog("Copying the disc image: " + std::to_string(lastPct = pct) + "%");
                }
                if (in)
                    std::fclose(in);
                if (out)
                    std::fclose(out);
                if (!ok || done != kIsoBytes || std::rename((std::string(kIso) + ".part").c_str(), kIso) != 0)
                {
                    std::remove((std::string(kIso) + ".part").c_str());
                    setupLog("Copying the disc image failed (is there 5 GB of free space?)");
                    return false;
                }
            }
        }
        return winExtract();
    }

    bool winExtract()
    {
        setupLog("Extracting the disc");
        FILE *iso = std::fopen(kIso, "rb");
        unsigned char pvd[2048];
        if (!iso || _fseeki64(iso, 16 * 2048, SEEK_SET) != 0 || std::fread(pvd, 1, sizeof(pvd), iso) != sizeof(pvd) ||
            pvd[0] != 1 || std::memcmp(pvd + 1, "CD001", 5) != 0)
        {
            if (iso)
                std::fclose(iso);
            setupLog("The disc image could not be read");
            return false;
        }
        const unsigned blk = pvd[128] | (pvd[129] << 8);
        _mkdir("disc");
        int files = 0;
        const bool ok = blk >= 512 && isoWalk(iso, blk, rd32(pvd + 156 + 2), rd32(pvd + 156 + 10), "disc", files, 0);
        std::fclose(iso);
        if (!ok || !FileExists(kElf))
        {
            setupLog("Extracting the disc failed (is there 3 GB of free space?)");
            return false;
        }
        setupLog("Disc ready: " + std::to_string(files) + " files");
        return true;
    }

    void startInstall(Setup &su, const std::string &disc)
    {
        if (su.pid > 0)
            return;
        su.failed = false;
        su.note = "Starting...";
        su.done = false;
        su.pid = 1;
        std::remove("install.log");
        std::thread([&su, disc]
        {
            winSetup(disc);
            su.done = true;
        }).detach();
    }
#else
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
#endif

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
#if defined(_WIN32)
        char *self = nullptr;
        if (_get_pgmptr(&self) != 0 || !self)
            return ".";
        std::string path(self);
        for (char &c : path)
            if (c == '\\')
                c = '/';
#else
        char buf[4096];
        const ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
        if (n <= 0)
            return ".";
        buf[n] = 0;
        std::string path(buf);
#endif
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? "." : path.substr(0, slash);
    }

    // Steam Deck (LCD "Jupiter" or OLED "Galileo"), from the firmware's product name. PS2X_STEAMDECK=1 / 0 overrides.
    bool isSteamDeckUncached();
    bool isSteamDeck()
    {
        static const bool deck = isSteamDeckUncached();
        return deck;
    }
    bool isSteamDeckUncached()
    {
        if (const char *v = std::getenv("PS2X_STEAMDECK"))
            return v[0] == '1';
#if defined(_WIN32)
        return false;
#else
        char vendor[64] = "", product[64] = "";
        if (FILE *f = std::fopen("/sys/devices/virtual/dmi/id/board_vendor", "r"))
        {
            if (!std::fgets(vendor, sizeof(vendor), f)) vendor[0] = 0;
            std::fclose(f);
        }
        if (FILE *f = std::fopen("/sys/devices/virtual/dmi/id/product_name", "r"))
        {
            if (!std::fgets(product, sizeof(product), f)) product[0] = 0;
            std::fclose(f);
        }
        return std::strncmp(vendor, "Valve", 5) == 0 && (std::strncmp(product, "Jupiter", 7) == 0 || std::strncmp(product, "Galileo", 7) == 0);
#endif
    }

    // Handheld settings (Steam Deck: 1280 x 800, Xbox-style buttons): 720p detail fitted to the screen, fullscreen,
    // widescreen, medium sharpening, Xbox button letters.
    void applyHandheld(Settings &s)
    {
        s.scale = 3;
        s.fullscreen = 1;
        s.aspect = 1;
        s.renderer = 0;
        s.sharp = 2;
        s.prompts = 1;
    }

    void load(Settings &s)
    {
        if (!FileExists("launcher.cfg") && isSteamDeck())
            applyHandheld(s); // first start on a Steam Deck; the player can change anything afterwards
        int oldRumble = -1; // "rumble" (on/off) from before the strength setting
        bool haveVibration = false;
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
                else if (!std::strcmp(key, "rumble")) oldRumble = value;
                else if (!std::strcmp(key, "vibration")) { s.vibration = value; haveVibration = true; }
                else if (!std::strcmp(key, "musicvol")) s.musicvol = value;
                else if (!std::strcmp(key, "sfxvol")) s.sfxvol = value;
                else if (!std::strcmp(key, "fps")) s.fps = value;
                else if (!std::strcmp(key, "focuspause")) s.focuspause = value;
                else if (!std::strcmp(key, "skipintro")) s.skipintro = value;
                else if (!std::strcmp(key, "keyboardplayer")) s.keyboardplayer = value;
                else if (!std::strcmp(key, "updatecheck")) s.updatecheck = value;
                else if (!std::strcmp(key, "hidecursor")) s.hidecursor = value;
                else if (!std::strcmp(key, "achtoasts")) s.achtoasts = value;
                else if (!std::strcmp(key, "recording")) s.recording = value;
            }
            std::fclose(f);
        }
        s.scale = s.scale < 1 ? 1 : (s.scale > 12 ? 12 : s.scale);
        if (s.scale > 6 && s.scale % 2 != 0) // above 6x only 8, 10 and 12 are offered
            s.scale += 1;
        s.fullscreen = s.fullscreen ? 1 : 0;
        s.aspect = s.aspect < 0 || s.aspect >= ps2x_aspect::kCount ? 0 : s.aspect;
        s.renderer = s.renderer ? 1 : 0;
        s.perf = s.perf ? 1 : 0;
        s.sharp = s.sharp < 0 || s.sharp > 4 ? 3 : s.sharp;
        s.texhd = s.texhd ? 1 : 0;
        s.moviehd = s.moviehd ? 1 : 0;
        s.movie60 = s.movie60 ? 1 : 0;
        s.sfxgauss = s.sfxgauss ? 1 : 0;
        s.prompts = s.prompts < 0 || s.prompts > 2 ? 0 : s.prompts;
        s.unlock = s.unlock ? 1 : 0;
        if (!haveVibration && oldRumble >= 0)
            s.vibration = oldRumble ? 3 : 0;
        s.vibration = s.vibration < 0 || s.vibration > 3 ? 3 : s.vibration;
        s.musicvol = (s.musicvol < 0 ? 0 : (s.musicvol > 100 ? 100 : s.musicvol)) / 10 * 10;
        s.sfxvol = (s.sfxvol < 0 ? 0 : (s.sfxvol > 100 ? 100 : s.sfxvol)) / 10 * 10;
        s.fps = s.fps ? 1 : 0;
        s.focuspause = s.focuspause ? 1 : 0;
        s.skipintro = s.skipintro ? 1 : 0;
        s.keyboardplayer = s.keyboardplayer == 2 ? 2 : 1;
        s.updatecheck = s.updatecheck ? 1 : 0;
        s.hidecursor = s.hidecursor ? 1 : 0;
        s.achtoasts = s.achtoasts ? 1 : 0;
        s.recording = s.recording ? 1 : 0;
    }

    void save(const Settings &s)
    {
        if (FILE *f = std::fopen("launcher.cfg", "w"))
        {
            std::fprintf(f, "scale=%d\nfullscreen=%d\naspect=%d\nrenderer=%d\nperf=%d\nsharp=%d\n", s.scale, s.fullscreen,
                         s.aspect, s.renderer, s.perf, s.sharp);
            std::fprintf(f, "texhd=%d\nmoviehd=%d\nmovie60=%d\nsfxgauss=%d\nprompts=%d\nunlock=%d\n", s.texhd, s.moviehd, s.movie60, s.sfxgauss, s.prompts, s.unlock);
            std::fprintf(f, "vibration=%d\nmusicvol=%d\nsfxvol=%d\nfps=%d\nfocuspause=%d\nskipintro=%d\n", s.vibration, s.musicvol, s.sfxvol, s.fps, s.focuspause, s.skipintro);
            std::fprintf(f, "keyboardplayer=%d\n", s.keyboardplayer);
            std::fprintf(f, "updatecheck=%d\nhidecursor=%d\nachtoasts=%d\nrecording=%d\n", s.updatecheck, s.hidecursor, s.achtoasts, s.recording);
            std::fclose(f);
        }
    }

    // ---- Achievements (the list the game keeps in achievements.cfg; keep in step with tools/menu/ingame_menu.inc)
    struct AchInfo
    {
        const char *id, *name, *desc;
    };
    const AchInfo kAchievements[] = {
        {"story_drake", "DRAKE DROPPED", "Beat Drake in Story mode."},
        {"story_steel", "STEEL BENT", "Beat Steel in Story mode."},
        {"story_dmob", "D-MOB'S DOWN", "Beat D-Mob in Story mode."},
        {"story_pockets", "PICKED POCKETS", "Beat Pockets in Story mode."},
        {"story_snowman", "MELTED", "Beat Snowman in Story mode."},
        {"story_house", "HOUSE CLEANED", "Beat House in Story mode."},
        {"story_methodman", "METHOD BROKEN", "Beat Method Man in Story mode."},
        {"story_redman", "RED ALERT", "Beat Redman in Story mode."},
        {"story_nore", "N.O.R.E. NO MORE", "Beat N.O.R.E. in Story mode."},
        {"story_ludacris", "LUDICROUS", "Beat Ludacris in Story mode."},
        {"story_dmx", "DOG DAYS", "Beat DMX in Story mode."},
        {"story_keithmurray", "MURRAY'S MOMENT", "Beat Keith Murray in Story mode."},
        {"story_wc", "WEST COAST DOWN", "Beat WC in Story mode."},
        {"story_capone", "CAPONE CAUGHT", "Beat Capone in Story mode."},
        {"story_ghostface", "GHOST BUSTED", "Beat Ghostface Killah in Story mode."},
        {"story_scarface", "FACE OFF", "Beat Scarface in Story mode."},
        {"blazin_briggs", "BRIGGS IS BLAZIN'", "Land a Blazin' move as Briggs."},
        {"blazin_tank", "TANK IS BLAZIN'", "Land a Blazin' move as Tank."},
        {"blazin_proof", "PROOF IS BLAZIN'", "Land a Blazin' move as Proof."},
        {"blazin_spider", "SPIDER IS BLAZIN'", "Land a Blazin' move as Spider."},
        {"danger_win", "NEVER SAY DIE", "Win a fight while you're in danger."},
        {"story_complete", "THE TOP OF THE CARD", "Beat Story mode: take down D-Mob in the Def Jam tournament."},
        {"gf_changed", "NEW GIRL", "In Story, pick the new girl in a girl fight and win."},
        {"gf_loyal", "RIDE OR DIE", "Beat Story mode without changing girlfriends, defending her at least once."},
    };
    constexpr int kAchCount = static_cast<int>(sizeof(kAchievements) / sizeof(kAchievements[0]));

    // which achievements are unlocked (unix time, 0 = locked) and the number of fights won
    void loadAchievements(std::vector<long long> &when, int &wins)
    {
        when.assign(kAchCount, 0);
        wins = 0;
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
                wins = static_cast<int>(value);
            for (int i = 0; i < kAchCount; ++i)
                if (key == kAchievements[i].id)
                    when[i] = value > 0 ? value : 1;
        }
    }

    // ---- Stats (achievements.cfg, written by the game: see tools/menu/ingame_menu.inc)
    struct Stats
    {
        int wins = 0, losses = 0, streak = 0, best = 0, pins = 0, kos = 0, subs = 0, blazin = 0;
        long long secs = 0;
        std::vector<std::pair<int, int>> winsWith; // (wins, fighter's first ID), most first
    };

    // a fighter's name from the game's fighter table (keep in step with ps2xFighterName in ingame_menu.inc)
    const char *fighterName(int id)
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
                return sp.name;
        return "Unknown";
    }

    Stats loadStats()
    {
        Stats st;
        std::ifstream in("achievements.cfg");
        std::string line;
        while (std::getline(in, line))
        {
            const size_t eq = line.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = line.substr(0, eq);
            const long long v = std::atoll(line.c_str() + eq + 1);
            if (key == "wins") st.wins = static_cast<int>(v);
            else if (key == "st_losses") st.losses = static_cast<int>(v);
            else if (key == "st_streak") st.streak = static_cast<int>(v);
            else if (key == "st_best") st.best = static_cast<int>(v);
            else if (key == "st_pins") st.pins = static_cast<int>(v);
            else if (key == "st_kos") st.kos = static_cast<int>(v);
            else if (key == "st_subs") st.subs = static_cast<int>(v);
            else if (key == "st_blazin") st.blazin = static_cast<int>(v);
            else if (key == "st_time") st.secs = v;
            else if (key.compare(0, 3, "wb_") == 0) st.winsWith.push_back({static_cast<int>(v), std::atoi(key.c_str() + 3)});
        }
        std::sort(st.winsWith.rbegin(), st.winsWith.rend());
        return st;
    }

    // ---- Backups: saves_backup/<date and time>/ (memory cards mc0, mc1) and settings_backup/<date and time>/
    // (launcher.cfg, controls.cfg, achievements.cfg), made by the game at every start, the last 5 of each kept.
    struct Backup
    {
        bool saves;        // true: memory cards, false: settings
        std::string path;  // saves_backup/2026-12-05_14-03-11
        std::string label; // Saves  ·  Dec 5 2026, 14:03
    };

    std::vector<Backup> listBackups()
    {
        namespace fs = std::filesystem;
        std::vector<Backup> out;
        std::error_code ec;
        for (const bool saves : {true, false})
        {
            std::vector<std::string> names;
            for (fs::directory_iterator it(saves ? "saves_backup" : "settings_backup", ec), end; !ec && it != end; it.increment(ec))
                if (it->is_directory(ec))
                    names.push_back(it->path().filename().string());
            std::sort(names.rbegin(), names.rend()); // newest first
            for (const std::string &n : names)
            {
                int y = 0, mo = 0, d = 0, h = 0, mi = 0, sec = 0;
                std::string when = n;
                if (std::sscanf(n.c_str(), "%d-%d-%d_%d-%d-%d", &y, &mo, &d, &h, &mi, &sec) == 6 && mo >= 1 && mo <= 12)
                {
                    static const char *kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
                    char buf[48];
                    std::snprintf(buf, sizeof(buf), "%s %d %d, %02d:%02d", kMonths[mo - 1], d, y, h, mi);
                    when = buf;
                }
                out.push_back(Backup{saves, std::string(saves ? "saves_backup/" : "settings_backup/") + n,
                                     std::string(saves ? "Saves" : "Settings") + "  \xC2\xB7  " + when});
            }
        }
        return out;
    }

    // Put a backup back. What is there now is first kept as a new backup next to the others, so a restore can be
    // undone by restoring that one. Returns a short note for the screen.
    std::string restoreBackup(const Backup &b)
    {
        namespace fs = std::filesystem;
        std::error_code q, ec; // q: questions (is it there?), whose "no" is not a failure; ec: the copying
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", std::localtime(&now));
        fs::path keep = fs::path(b.saves ? "saves_backup" : "settings_backup") / stamp;
        if (fs::exists(keep, q))
            keep += "b";
        fs::create_directories(keep, ec);
        if (ec)
            return "Could not make a copy of the current files first; nothing was changed";
        static const char *kCards[] = {"mc0", "mc1"};
        static const char *kFiles[] = {"launcher.cfg", "controls.cfg", "achievements.cfg"};
        if (b.saves)
        {
            for (const char *card : kCards)
                if (fs::is_directory(fs::path("disc") / card, q))
                    fs::copy(fs::path("disc") / card, keep / card, fs::copy_options::recursive, ec);
            if (ec)
                return "Could not make a copy of the current saves first; nothing was changed";
            for (const char *card : kCards)
                if (fs::is_directory(fs::path(b.path) / card, q) && !ec)
                {
                    fs::remove_all(fs::path("disc") / card, ec);
                    if (!ec)
                        fs::copy(fs::path(b.path) / card, fs::path("disc") / card, fs::copy_options::recursive, ec);
                }
        }
        else
        {
            for (const char *f : kFiles)
                if (fs::is_regular_file(f, q))
                    fs::copy_file(f, keep / f, fs::copy_options::overwrite_existing, ec);
            if (ec)
                return "Could not make a copy of the current settings first; nothing was changed";
            for (const char *f : kFiles)
                if (fs::is_regular_file(fs::path(b.path) / f, q) && !ec)
                    fs::copy_file(fs::path(b.path) / f, f, fs::copy_options::overwrite_existing, ec);
        }
        if (ec)
            return "Restore failed: " + ec.message() + ". The files from before are in " + keep.generic_string();
        return "Restored. What was there before is kept in " + keep.generic_string();
    }

    // Open a folder in the file manager (made first if it is not there yet).
    void openFolder(const std::string &dir, const std::string &sub)
    {
        std::error_code ec;
        std::string path = sub.empty() ? dir : dir + "/" + sub;
        std::filesystem::create_directories(path, ec);
#if defined(_WIN32)
        for (char &c : path)
            if (c == '/')
                c = '\\';
#endif
        OpenURL(path.c_str());
    }

    // ---- "Report a problem": problem_report_<date>.zip with the logs, the settings and a description of the system.
    // No game files go in: only what the game and the launcher write themselves. The zip is stored (not compressed),
    // which keeps this small; the files are text and a few MB at most.
    uint32_t crc32Of(const std::string &data)
    {
        static uint32_t table[256];
        static bool made = false;
        if (!made)
        {
            for (uint32_t i = 0; i < 256; ++i)
            {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k)
                    c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                table[i] = c;
            }
            made = true;
        }
        uint32_t c = 0xFFFFFFFFu;
        for (unsigned char b : data)
            c = table[(c ^ b) & 0xFFu] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    }

    bool writeZip(const std::string &path, const std::vector<std::pair<std::string, std::string>> &files)
    {
        FILE *f = std::fopen(path.c_str(), "wb");
        if (!f)
            return false;
        const auto u16 = [f](unsigned v) { const unsigned char b[2] = {(unsigned char)v, (unsigned char)(v >> 8)}; std::fwrite(b, 1, 2, f); };
        const auto u32 = [f](uint32_t v) { const unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)}; std::fwrite(b, 1, 4, f); };
        const std::time_t now = std::time(nullptr);
        const std::tm *lt = std::localtime(&now);
        const unsigned dosTime = (lt->tm_hour << 11) | (lt->tm_min << 5) | (lt->tm_sec / 2);
        const unsigned dosDate = ((lt->tm_year - 80) << 9) | ((lt->tm_mon + 1) << 5) | lt->tm_mday;
        std::vector<uint32_t> offsets, crcs;
        for (const auto &file : files)
        {
            offsets.push_back(static_cast<uint32_t>(std::ftell(f)));
            crcs.push_back(crc32Of(file.second));
            u32(0x04034b50u); u16(20); u16(0); u16(0); u16(dosTime); u16(dosDate);
            u32(crcs.back()); u32((uint32_t)file.second.size()); u32((uint32_t)file.second.size());
            u16((unsigned)file.first.size()); u16(0);
            std::fwrite(file.first.data(), 1, file.first.size(), f);
            std::fwrite(file.second.data(), 1, file.second.size(), f);
        }
        const uint32_t dirStart = static_cast<uint32_t>(std::ftell(f));
        for (size_t i = 0; i < files.size(); ++i)
        {
            u32(0x02014b50u); u16(20); u16(20); u16(0); u16(0); u16(dosTime); u16(dosDate);
            u32(crcs[i]); u32((uint32_t)files[i].second.size()); u32((uint32_t)files[i].second.size());
            u16((unsigned)files[i].first.size()); u16(0); u16(0); u16(0); u16(0); u32(0); u32(offsets[i]);
            std::fwrite(files[i].first.data(), 1, files[i].first.size(), f);
        }
        const uint32_t dirSize = static_cast<uint32_t>(std::ftell(f)) - dirStart;
        u32(0x06054b50u); u16(0); u16(0); u16((unsigned)files.size()); u16((unsigned)files.size()); u32(dirSize); u32(dirStart); u16(0);
        const bool ok = std::ferror(f) == 0;
        std::fclose(f);
        return ok;
    }

    // The end of a text file (a long run.log keeps its last `limit` bytes); empty if it is not there.
    std::string readTail(const char *path, size_t limit)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in)
            return std::string();
        std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (all.size() > limit)
            all = "[... earlier lines left out ...]\n" + all.substr(all.size() - limit);
        return all;
    }

    std::string systemDescription()
    {
        std::string out;
        out += std::string("Launcher: ") + kSubtitle + "\n";
#if defined(_WIN32)
        out += ps2xWinSystemInfo();
#else
        {
            std::ifstream os("/etc/os-release");
            std::string line;
            while (std::getline(os, line))
                if (line.rfind("PRETTY_NAME=", 0) == 0)
                    out += "System: " + line.substr(12) + "\n";
        }
        struct utsname u{};
        if (uname(&u) == 0)
            out += std::string("Kernel: ") + u.sysname + " " + u.release + " " + u.machine + "\n";
        {
            std::ifstream cpu("/proc/cpuinfo");
            std::string line;
            while (std::getline(cpu, line))
                if (line.rfind("model name", 0) == 0)
                {
                    out += "Processor: " + line.substr(line.find(':') + 2) + "\n";
                    break;
                }
        }
        {
            std::ifstream mem("/proc/meminfo");
            std::string line;
            if (std::getline(mem, line))
                out += "Memory: " + line + "\n";
        }
        if (const char *desk = std::getenv("XDG_CURRENT_DESKTOP"))
            out += std::string("Desktop: ") + desk + (std::getenv("WAYLAND_DISPLAY") ? " (Wayland)" : " (X11)") + "\n";
        out += std::string("Steam Deck: ") + (isSteamDeck() ? "yes" : "no") + "\n";
#endif
        // the graphics card, as the game's last run saw it
        std::ifstream log("run.log", std::ios::binary);
        std::string line;
        int found = 0;
        while (std::getline(log, line) && found < 6)
            if (line.find("GL: Vendor") != std::string::npos || line.find("GL: Renderer") != std::string::npos ||
                line.find("GL: Version") != std::string::npos || line.find("(glad ") != std::string::npos)
            {
                out += "Graphics: " + line + "\n";
                ++found;
            }
        if (found == 0)
            out += "Graphics: not known (the game has not been run yet)\n";
        return out;
    }

    // Writes the zip next to the launcher; returns its name, or an empty string if it could not be written.
    // The update check: GitHub's list of the public repository's releases, read once in the background when the
    // launcher opens (curl on Linux, urlmon on Windows; no answer within 8 seconds or no network = nothing shown).
    // A newer release than DJV_VERSION is offered as a bar over the picture; it opens the release page.
    struct UpdateCheck
    {
        std::mutex lock;
        std::string tag, url; // set when a newer release is out
        std::atomic<bool> busy{false};
    };

    // "v0.2.3-test" -> {0, 2, 3}; false if it does not start with v<number>.<number>
    bool versionNumbers(const std::string &v, int out[3])
    {
        out[0] = out[1] = out[2] = 0;
        return std::sscanf(v.c_str(), "v%d.%d.%d", &out[0], &out[1], &out[2]) >= 2;
    }

    // The first "key": "value" string after position `from` in a JSON text (enough for GitHub's release list)
    std::string jsonString(const std::string &json, const char *key, size_t from = 0, size_t *at = nullptr)
    {
        const std::string k = std::string("\"") + key + "\"";
        size_t p = json.find(k, from);
        if (p == std::string::npos)
            return std::string();
        p = json.find(':', p + k.size());
        if (p == std::string::npos)
            return std::string();
        p = json.find('"', p);
        if (p == std::string::npos)
            return std::string();
        const size_t e = json.find('"', p + 1);
        if (e == std::string::npos)
            return std::string();
        if (at)
            *at = p;
        return json.substr(p + 1, e - p - 1);
    }

    void startUpdateCheck(UpdateCheck &uc)
    {
        if (uc.busy.exchange(true))
            return;
        std::thread([&uc]
        {
            const char *url = "https://api.github.com/repos/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases?per_page=10";
            std::string json;
            if (const char *fake = std::getenv("PS2X_LAUNCHER_FAKE_UPDATE")) // tests: pretend this tag is out
                json = std::string("[{\"tag_name\": \"") + fake + "\"}]";
            else
            {
#if defined(_WIN32)
                json = ps2xWinHttpGet(url);
#else
                const std::string cmd = std::string("curl -fsSL --max-time 8 -A djv-remix-launcher -H 'Accept: application/vnd.github+json' '") + url + "' 2>/dev/null";
                if (FILE *f = popen(cmd.c_str(), "r"))
                {
                    char buf[4096];
                    size_t n = 0;
                    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && json.size() < (4u << 20))
                        json.append(buf, n);
                    pclose(f);
                }
#endif
            }
            // the newest release by version number (the list is newest first, but a re-published one can move)
            int mine[3], best[3] = {-1, -1, -1};
            versionNumbers(DJV_VERSION, mine);
            std::string bestTag;
            size_t pos = 0;
            for (int guard = 0; guard < 50; ++guard)
            {
                size_t at = 0;
                const std::string tag = jsonString(json, "tag_name", pos, &at);
                if (tag.empty())
                    break;
                int v[3];
                if (versionNumbers(tag, v) && std::lexicographical_compare(best, best + 3, v, v + 3))
                {
                    std::copy(v, v + 3, best);
                    bestTag = tag;
                }
                pos = at + 1;
            }
            if (!bestTag.empty() && std::lexicographical_compare(mine, mine + 3, best, best + 3))
            {
                std::lock_guard<std::mutex> g(uc.lock);
                uc.tag = bestTag;
                // its page, from the tag (letters, digits and . - _ only, so nothing odd ends up in the address)
                const bool plain = std::all_of(bestTag.begin(), bestTag.end(), [](char c)
                                               { return std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-' || c == '_'; });
                uc.url = "https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/releases" + (plain ? "/tag/" + bestTag : std::string());
            }
            uc.busy = false;
        }).detach();
    }

    std::string makeProblemReport()
    {
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", std::localtime(&now));
        const std::string name = std::string("problem_report_") + stamp + ".zip";
        std::vector<std::pair<std::string, std::string>> files;
        files.emplace_back("system.txt", systemDescription());
        for (const char *path : {"run.log", "crash.log", "slowdowns.log", "install.log", "launcher.cfg", "controls.cfg"})
        {
            std::string data = readTail(path, 4u << 20);
            if (!data.empty())
                files.emplace_back(path, data);
        }
        return writeZip(name, files) ? name : std::string();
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
            "C:/Windows/Fonts/segoeuib.ttf",
            "C:/Windows/Fonts/arialbd.ttf",
            "C:/Windows/Fonts/tahomabd.ttf",
            "C:/Windows/Fonts/verdanab.ttf",
        };
        static const char *kItalic[] = {
            "/usr/share/fonts/google-noto/NotoSans-BlackItalic.ttf",
            "/usr/share/fonts/open-sans/OpenSans-ExtraBoldItalic.ttf",
            "/usr/share/fonts/liberation-sans/LiberationSans-BoldItalic.ttf",
            "/usr/share/fonts/liberation-sans-fonts/LiberationSans-BoldItalic.ttf",
            "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-BoldOblique.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans-BoldOblique.ttf",
            "/usr/share/fonts/TTF/DejaVuSans-BoldOblique.ttf",
            "C:/Windows/Fonts/segoeuiz.ttf",
            "C:/Windows/Fonts/arialbi.ttf",
            "C:/Windows/Fonts/verdanaz.ttf",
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

    // ---- look (launcher design "A": a solid panel on the right of the cover, sections, a status bar) ----
    // Fonts shipped in tools/launcher/fonts (SIL Open Font License, licences beside them): Anton for headings,
    // Fira Sans for the rest. Without them the system fonts above are used.
    struct UiFonts
    {
        Font head, body, bold;
        bool bundled = false;
    };

    Font loadBundled(const char *name, int size)
    {
        static std::vector<int> cps;
        if (cps.empty())
        {
            for (int c = 32; c < 127; ++c)
                cps.push_back(c);
            for (int c : {0xB7, 0x2022, 0x2039, 0x203A, 0x2190, 0x2191, 0x2192, 0x2193})
                cps.push_back(c);
        }
        for (const char *dir : {"tools/launcher/fonts/", "fonts/"})
        {
            const std::string path = std::string(dir) + name;
            if (FileExists(path.c_str()))
            {
                Font f = LoadFontEx(path.c_str(), size, cps.data(), static_cast<int>(cps.size()));
                if (f.texture.id != 0)
                {
                    SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
                    return f;
                }
            }
        }
        return Font{};
    }

    namespace ui
    {
        const Color kPanel{18, 16, 17, 242}, kRowSel{42, 35, 37, 255}, kAccent{255, 90, 79, 255}, kRed{216, 31, 38, 255};
        const Color kInk{242, 239, 239, 255}, kMuted{207, 200, 201, 255}, kDim{163, 154, 155, 255}, kTrack{74, 66, 68, 255};
        const Color kButton{31, 26, 28, 255}, kGold{255, 211, 107, 255}, kFooter{7, 6, 6, 248}, kGood{79, 209, 122, 255};
        const Color kWarn{240, 190, 70, 255};
        const float kX = 556.0f, kW = 380.0f;     // the panel's content column
        const float kFooterY = 566.0f;             // the status bar (window height 600)

        void say(const Font &f, const char *s, float x, float y, float size, Color c, float spacing = 0.0f)
        {
            DrawTextEx(f, s, Vector2{x, y}, size, spacing, c);
        }
        float width(const Font &f, const char *s, float size, float spacing = 0.0f) { return MeasureTextEx(f, s, size, spacing).x; }

        // The words of `s` in lines no wider than `w`.
        std::vector<std::string> wrap(const Font &f, const std::string &s, float size, float w)
        {
            std::vector<std::string> lines;
            std::string line, word;
            for (size_t i = 0; i <= s.size(); ++i)
            {
                if (i == s.size() || s[i] == ' ')
                {
                    const std::string next = line.empty() ? word : line + " " + word;
                    if (!line.empty() && width(f, next.c_str(), size) > w)
                    {
                        lines.push_back(line);
                        line = word;
                    }
                    else
                        line = next;
                    word.clear();
                }
                else
                    word += s[i];
            }
            if (!line.empty())
                lines.push_back(line);
            return lines;
        }

        void keycap(const Font &f, const char *k, float x, float y, float size)
        {
            const float w = width(f, k, size) + 10.0f;
            DrawRectangleRoundedLinesEx(Rectangle{x, y, w, size + 6.0f}, 0.3f, 4, 1.0f, Color{107, 97, 99, 255});
            say(f, k, x + 5.0f, y + 3.0f, size, kInk);
        }
        float keycapWidth(const Font &f, const char *k, float size) { return width(f, k, size) + 10.0f; }

        // a bar for a 0-100 value
        void meter(float x, float y, float w, int pct)
        {
            DrawRectangleRounded(Rectangle{x, y, w, 5.0f}, 1.0f, 4, kTrack);
            if (pct > 0)
                DrawRectangleRounded(Rectangle{x, y, w * pct / 100.0f, 5.0f}, 1.0f, 4, kInk);
        }

        // an on/off switch
        void toggle(float x, float y, bool on)
        {
            DrawRectangleRounded(Rectangle{x, y, 30.0f, 16.0f}, 1.0f, 8, on ? kRed : kTrack);
            DrawCircleV(Vector2{on ? x + 22.0f : x + 8.0f, y + 8.0f}, 6.0f, on ? kInk : Color{190, 182, 184, 255});
        }

        // choose-one cells, the chosen one filled
        void segments(const Font &f, float right, float y, const char *const *names, int count, int chosen, float size)
        {
            float w = 0.0f;
            for (int i = 0; i < count; ++i)
                w += width(f, names[i], size) + 14.0f;
            float x = right - w;
            DrawRectangleRoundedLinesEx(Rectangle{x, y, w, size + 8.0f}, 0.25f, 4, 1.0f, kTrack);
            for (int i = 0; i < count; ++i)
            {
                const float cw = width(f, names[i], size) + 14.0f;
                if (i == chosen)
                    DrawRectangleRounded(Rectangle{x + 1.0f, y + 1.0f, cw - 2.0f, size + 6.0f}, 0.25f, 4, kInk);
                say(f, names[i], x + 7.0f, y + 4.0f, size, i == chosen ? Color{18, 16, 17, 255} : kDim);
                x += cw;
            }
        }
    }

    int g_screenW = 0, g_screenH = 0; // the screen the launcher was on when Play was pressed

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
        setenv("PS2X_ASPECT", ps2x_aspect::env(s.aspect, g_screenW, g_screenH).c_str(), 1);
        setenv("PS2X_GPU_TEXSHARP", kSharpEnv[s.sharp], 1); // crisper edges on enlarged crowd / floor / clothing textures
        if (ps2x_aspect::wide(s.aspect))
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
        setenv("PS2X_RUMBLE", std::to_string(s.vibration).c_str(), 1);
        setenv("PS2X_VOL_MUSIC", std::to_string(s.musicvol).c_str(), 1);
        setenv("PS2X_VOL_SFX", std::to_string(s.sfxvol).c_str(), 1);
        setenv("PS2X_FPS_COUNTER", s.fps ? "1" : "0", 1);
        setenv("PS2X_FOCUS_PAUSE", s.focuspause ? "1" : "0", 1);
        setenv("PS2X_SKIP_INTRO", s.skipintro ? "1" : "0", 1);
        setenv("PS2X_KEYBOARD_PLAYER", s.keyboardplayer == 2 ? "2" : "1", 1);
        setenv("PS2X_HIDE_CURSOR", s.hidecursor ? "1" : "0", 1);
        setenv("PS2X_ACH_TOASTS", s.achtoasts ? "1" : "0", 1);
        setenv("PS2X_RECORDING", s.recording ? "1" : "0", 1);
        if (s.capture && s.renderer == 0) setenv("PS2X_TEX_DUMP", "1", 1); else unsetenv("PS2X_TEX_DUMP");
#if defined(_WIN32)
        // The game inherits this program's output files, so its messages land in run.log. Windows joins the
        // arguments into one command line without quoting them, so they are quoted here.
        const int log = _open("run.log", _O_WRONLY | _O_CREAT | _O_TRUNC, _S_IREAD | _S_IWRITE);
        if (log >= 0)
        {
            _dup2(log, 1);
            _dup2(log, 2);
            _close(log);
        }
        const std::string a0 = std::string("\"") + kGame + "\"", a1 = std::string("\"") + kElf + "\"";
        if (_spawnl(_P_NOWAIT, kGame, a0.c_str(), a1.c_str(), static_cast<char *>(nullptr)) != -1)
            std::exit(0);
#else
        const int log = open("run.log", O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (log >= 0)
        {
            dup2(log, 1);
            dup2(log, 2);
            close(log);
        }
        execl(kGame, kGame, kElf, static_cast<char *>(nullptr));
#endif
        std::perror("launch failed");
        std::exit(1);
    }
}

int main(int argc, char **argv)
{
    const std::string dir = gameDir();
    if (chdir(dir.c_str()) != 0)
        return 1;
#if defined(_WIN32)
    if (argc >= 3 && !std::strcmp(argv[1], "--setup")) // disc setup without the window; progress in install.log
    {
        std::remove("install.log");
        std::string disc(argv[2]);
        for (char &c : disc)
            if (c == '\\')
                c = '/';
        return winSetup(disc) ? 0 : 1;
    }
#endif
    const char *selfTest = argc >= 3 && !std::strcmp(argv[1], "--selftest") ? argv[2] : nullptr;
    const bool selfTestExtras = selfTest && argc >= 4 && !std::strcmp(argv[3], "extras");
    const bool selfTestControls = selfTest && argc >= 4 && !std::strcmp(argv[3], "controls");
    const bool selfTestOptions = selfTest && argc >= 4 && !std::strcmp(argv[3], "options");

    Settings s;
    load(s);
    UpdateCheck updates;
    if (s.updatecheck && (!selfTest || std::getenv("PS2X_LAUNCHER_FAKE_UPDATE")))
        startUpdateCheck(updates);

    const int W = 960, H = 600;
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    {
        ps2x_window::Check check;
        InitWindow(W, H, "Def Jam Vendetta - Launcher");
    }
    // Everything is laid out for 960 x 600 and drawn twice that size where the screen has room (a smaller
    // screen gets the largest size that fits). PS2X_LAUNCHER_SCALE=<number> picks the size.
    float uiScale = 2.0f;
    {
        const int mon = GetCurrentMonitor();
        const float mw = static_cast<float>(GetMonitorWidth(mon)), mh = static_cast<float>(GetMonitorHeight(mon));
        if (mw > 0.0f && mh > 0.0f)
            uiScale = std::min(uiScale, std::min(mw * 0.92f / W, mh * 0.88f / H));
        if (const char *v = std::getenv("PS2X_LAUNCHER_SCALE"))
            if (std::atof(v) > 0.0)
                uiScale = static_cast<float>(std::atof(v));
        uiScale = std::max(1.0f, std::min(4.0f, uiScale));
        if (selfTest && !std::getenv("PS2X_LAUNCHER_SCALE"))
            uiScale = 1.0f; // previews stay 960 x 600
        const int ww = static_cast<int>(W * uiScale), wh = static_cast<int>(H * uiScale);
        SetWindowSize(ww, wh);
        if (mw > 0.0f && mh > 0.0f)
        {
            const Vector2 at = GetMonitorPosition(mon);
            SetWindowPosition(static_cast<int>(at.x) + (static_cast<int>(mw) - ww) / 2, static_cast<int>(at.y) + (static_cast<int>(mh) - wh) / 2);
        }
    }
    const Camera2D uiCam{Vector2{0.0f, 0.0f}, Vector2{0.0f, 0.0f}, 0.0f, uiScale};
    SetTargetFPS(60);
    SetExitKey(KEY_NULL);
    const Font titleFont = loadFont(96, true);
    const Font uiFont = loadFont(40, false);
    UiFonts fonts;
    fonts.head = loadBundled("Anton-Regular.ttf", 112);
    fonts.body = loadBundled("FiraSans-SemiBold.ttf", 56);
    fonts.bold = loadBundled("FiraSans-Bold.ttf", 56);
    fonts.bundled = fonts.head.texture.id != 0 && fonts.body.texture.id != 0 && fonts.bold.texture.id != 0;
    if (!fonts.bundled)
        fonts.head = titleFont, fonts.body = uiFont, fonts.bold = uiFont;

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

    enum Item { Play, Resolution, Display, Aspect, Sharpen, Renderer, Controls, Options, Extras, Quit, HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Handheld, Report,
                Rumble, MusicVol, SfxVol, Fps, FocusPause, SkipIntro, KeyboardRow, UpdateCheckRow, HideCursor, AchToasts, RecordingRow, AchRow, StatsRow, RestoreRow, OpenFolder, Back };
    static const Item kMainPage[] = {Play, Resolution, Display, Aspect, Sharpen, Renderer, MusicVol, SfxVol, Rumble, Controls, Options, Extras, Quit};
    static const Item kExtrasPage[] = {HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Handheld, Report, Back};
    static const Item kOptionsPage[] = {KeyboardRow, Fps, FocusPause, SkipIntro, HideCursor, AchToasts, RecordingRow, UpdateCheckRow, AchRow, StatsRow, RestoreRow, OpenFolder, Back};
    const int kMainCount = static_cast<int>(sizeof(kMainPage) / sizeof(kMainPage[0]));
    const int kExtrasCount = static_cast<int>(sizeof(kExtrasPage) / sizeof(kExtrasPage[0]));
    const int kOptionsCount = static_cast<int>(sizeof(kOptionsPage) / sizeof(kOptionsPage[0]));
    const auto kMainIndexOf = [&](Item it)
    {
        for (int i = 0; i < kMainCount; ++i)
            if (kMainPage[i] == it)
                return i;
        return 0;
    };
    std::string reportNote; // what the Report row says after a report was made
    bool handheldDone = false; // "applied" shown on the Handheld row until the page is left
    bool extras = selfTestExtras, options = selfTestOptions;
    int selected = 0;
    // Controls page: one row per PS2 button, then "reset to defaults" and "back" (tools/input/ps2x_controls.h).
    bool controlsPage = selfTestControls, waiting = false;
    int ctlSelected = 0;
    double waitStart = 0.0;
    ps2x_controls::Map ctlMap = ps2x_controls::load();
    const int kCtlReset = ps2x_controls::ButtonCount, kCtlBack = ps2x_controls::ButtonCount + 1, kCtlRows = ps2x_controls::ButtonCount + 2;
    // the Achievements page (1) and the Restore a backup page (2), opened from More options
    int listPage = 0, listSelected = 0, restoreArmed = -1;
    std::vector<long long> achWhen;
    int achWins = 0;
    std::vector<Backup> backups;
    Stats stats;
    std::string restoreNote;
    int folderPick = 0; // Open folder: 0 the game folder, 1 screenshots, 2 saves
    static const char *kFolderNames[] = {"Game folder", "Screenshots", "Saves"};
    static const char *kFolderSubs[] = {"", "screenshots", "disc/mc0"};
    if (selfTest && argc >= 4 && !std::strcmp(argv[3], "achievements"))
        listPage = 1, loadAchievements(achWhen, achWins);
    if (selfTest && argc >= 4 && !std::strcmp(argv[3], "stats"))
        listPage = 3, stats = loadStats();
    if (selfTest && argc >= 4 && !std::strcmp(argv[3], "restore"))
        listPage = 2, backups = listBackups();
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
        if (controlsPage)
        {
            if (waiting)
            {
                // The next key or controller button pressed becomes the mapping; nothing for 5 s cancels.
                int key = 0, padIn = -1;
                while (const int k = GetKeyPressed())
                    if (key == 0 && !ps2x_controls::keyReserved(k))
                        key = k;
                // raylib's button numbers, in ps2x_controls' order (A B X Y LB RB Back Start Guide LS RS, D-pad, LT RT)
                static const int kRaylib[ps2x_controls::PadInputCount] = {
                    GAMEPAD_BUTTON_RIGHT_FACE_DOWN, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, GAMEPAD_BUTTON_RIGHT_FACE_LEFT, GAMEPAD_BUTTON_RIGHT_FACE_UP,
                    GAMEPAD_BUTTON_LEFT_TRIGGER_1, GAMEPAD_BUTTON_RIGHT_TRIGGER_1, GAMEPAD_BUTTON_MIDDLE_LEFT, GAMEPAD_BUTTON_MIDDLE_RIGHT,
                    GAMEPAD_BUTTON_MIDDLE, GAMEPAD_BUTTON_LEFT_THUMB, GAMEPAD_BUTTON_RIGHT_THUMB, GAMEPAD_BUTTON_LEFT_FACE_UP,
                    GAMEPAD_BUTTON_LEFT_FACE_RIGHT, GAMEPAD_BUTTON_LEFT_FACE_DOWN, GAMEPAD_BUTTON_LEFT_FACE_LEFT,
                    GAMEPAD_BUTTON_LEFT_TRIGGER_2, GAMEPAD_BUTTON_RIGHT_TRIGGER_2};
                for (int pad = 0; pad < 4 && padIn < 0; ++pad)
                    if (IsGamepadAvailable(pad))
                        for (int i = 0; i < ps2x_controls::PadInputCount && padIn < 0; ++i)
                            if (IsGamepadButtonPressed(pad, kRaylib[i]))
                                padIn = i;
                if (t - waitStart < 0.15)
                    key = 0, padIn = -1; // the press that started waiting
                if (key)
                    ps2x_controls::bindKey(ctlMap, ctlSelected, key);
                if (padIn >= 0)
                    ps2x_controls::bindPad(ctlMap, ctlSelected, padIn);
                if (key || padIn >= 0 || t - waitStart > 5.0)
                {
                    waiting = false;
                    ps2x_controls::save(ctlMap);
                }
            }
            else
            {
                bool clear = IsKeyPressed(KEY_DELETE);
                for (int pad = 0; pad < 4; ++pad)
                    if (IsGamepadAvailable(pad) && IsGamepadButtonPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_UP))
                        clear = true;
                // the mouse: hovering picks a row, a click acts on it (same rows as drawn below)
                {
                    const Vector2 m{GetMousePosition().x / uiScale, GetMousePosition().y / uiScale};
                    for (int i = 0; i < kCtlRows; ++i)
                        if (CheckCollisionPointRec(m, Rectangle{100.0f, 104.0f + i * 23.0f, 760.0f, 21.0f}))
                        {
                            if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f)
                                ctlSelected = i;
                            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                            {
                                ctlSelected = i;
                                accept = true;
                            }
                        }
                }
                ctlSelected = (ctlSelected + move + kCtlRows) % kCtlRows;
                if (accept && ctlSelected < ps2x_controls::ButtonCount)
                {
                    waiting = true;
                    waitStart = t;
                    while (GetKeyPressed()) {}
                }
                else if (accept && ctlSelected == kCtlReset)
                {
                    ctlMap = ps2x_controls::defaults();
                    ps2x_controls::save(ctlMap);
                }
                else if (clear && ctlSelected < ps2x_controls::ButtonCount)
                {
                    ctlMap.b[ctlSelected] = ps2x_controls::Binding{};
                    ps2x_controls::save(ctlMap);
                }
                if (back || (accept && ctlSelected == kCtlBack))
                    controlsPage = false;
            }
            if (IsFileDropped())
                UnloadDroppedFiles(LoadDroppedFiles());

            BeginDrawing();
            BeginMode2D(uiCam);
            background(W, H, t);
            DrawRectangle(0, 0, W, H, Color{0, 0, 0, 120});
            DrawRectangleRounded(Rectangle{70.0f, 16.0f, 820.0f, ui::kFooterY - 30.0f}, 0.03f, 6, ui::kPanel);
            ui::say(fonts.bold, kSubtitle, 100.0f, 30.0f, 11.0f, ui::kAccent, 2.2f);
            ui::say(fonts.head, "CONTROLS", 100.0f, 44.0f, 30.0f, ui::kInk, 1.5f);
            const float rowX = 100.0f, rowW = 760.0f, rowY0 = 104.0f, rowH = 23.0f;
            const float colKeys = rowX + 190.0f, colPad = rowX + 500.0f;
            ui::say(fonts.bold, "PS2 BUTTON", rowX + 12.0f, rowY0 - 20.0f, 10.0f, ui::kDim, 2.2f);
            ui::say(fonts.bold, "KEYBOARD", colKeys, rowY0 - 20.0f, 10.0f, ui::kDim, 2.2f);
            ui::say(fonts.bold, "CONTROLLER", colPad, rowY0 - 20.0f, 10.0f, ui::kDim, 2.2f);
            for (int i = 0; i < kCtlRows; ++i)
            {
                const float y = rowY0 + i * rowH;
                const bool on = i == ctlSelected;
                const float pulse = on ? 0.5f + 0.5f * std::sin(t * 5.0) : 0.0f;
                const Rectangle r{rowX, y, rowW, rowH - 2.0f};
                if (on)
                {
                    DrawRectangleRounded(r, 0.25f, 6, ui::kRowSel);
                    DrawRectangleRoundedLinesEx(r, 0.25f, 6, 1.6f, Color{ui::kAccent.r, ui::kAccent.g, ui::kAccent.b, (unsigned char)(190 + 65 * pulse)});
                }
                else if (i >= ps2x_controls::ButtonCount)
                    DrawRectangleRounded(r, 0.25f, 6, ui::kButton);
                if (i < ps2x_controls::ButtonCount)
                {
                    const ps2x_controls::Binding &b = ctlMap.b[i];
                    ui::say(on ? fonts.bold : fonts.body, ps2x_controls::kButtonLabel[i], rowX + 12.0f, y + 4.0f, 13.0f, ui::kInk);
                    const Color vc = on ? ui::kGold : ui::kMuted;
                    if (on && waiting)
                    {
                        char wait[80];
                        std::snprintf(wait, sizeof(wait), "Press a key or controller button...  (%d)", 5 - (int)(t - waitStart));
                        ui::say(fonts.bold, wait, colKeys, y + 4.0f, 13.0f, vc);
                    }
                    else
                    {
                        ui::say(fonts.body, ps2x_controls::keysText(b).c_str(), colKeys, y + 4.0f, 13.0f, vc);
                        ui::say(fonts.body, ps2x_controls::padText(b), colPad, y + 4.0f, 13.0f, vc);
                    }
                }
                else
                    ui::say(fonts.bold, i == kCtlReset ? "Reset to defaults" : "\xE2\x80\xB9  Back", rowX + 12.0f, y + 4.0f, 13.0f, ui::kInk);
            }
            const char *help1 = "Enter / A: change, then press the new key or button.   Delete / Y: clear.   Esc / B: back.";
            const char *help2 = "Saved to controls.cfg. Also on the Controls page of the in-game settings (F1 or L3+R3).";
            ui::say(fonts.body, help1, rowX, ui::kFooterY - 46.0f, 12.0f, ui::kMuted);
            ui::say(fonts.body, help2, rowX, ui::kFooterY - 29.0f, 12.0f, ui::kDim);
            DrawRectangle(0, (int)ui::kFooterY, W, H - (int)ui::kFooterY, ui::kFooter);
            ui::say(fonts.bold, DJV_VERSION, 18.0f, ui::kFooterY + 10.0f, 11.5f, ui::kDim);
            EndMode2D();
            EndDrawing();
            if (selfTest && ++frames == 5)
            {
                Image img = LoadImageFromScreen();
                ExportImage(img, selfTest);
                UnloadImage(img);
                quit = true;
            }
            continue;
        }
        if (listPage != 0)
        {
            // ---- Achievements (1) / Restore a backup (2) ----
            const bool ach = listPage == 1 || listPage == 3; // pages to look at (Esc / Enter: back), not to pick from
            const bool statsPage = listPage == 3;
            const int rowsN = ach ? 0 : static_cast<int>(backups.size()) + 1; // the backups, then Back
            const float rowX = 100.0f, rowW = 760.0f, rowY0 = 104.0f, rowH = 23.0f;
            if (!ach)
            {
                const Vector2 m{GetMousePosition().x / uiScale, GetMousePosition().y / uiScale};
                for (int i = 0; i < rowsN; ++i)
                    if (CheckCollisionPointRec(m, Rectangle{rowX, rowY0 + i * rowH, rowW, rowH - 2.0f}))
                    {
                        if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f)
                            listSelected = i;
                        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                            listSelected = i, accept = true;
                    }
                if (move != 0)
                {
                    listSelected = (listSelected + move + rowsN) % rowsN;
                    restoreArmed = -1; // moving away cancels "press again to restore"
                }
                if (accept && listSelected < rowsN - 1)
                {
                    if (restoreArmed == listSelected)
                    {
                        restoreNote = restoreBackup(backups[listSelected]);
                        restoreArmed = -1;
                        load(s); // a restored launcher.cfg takes effect at once
                        ctlMap = ps2x_controls::load();
                        backups = listBackups();
                        listSelected = std::min(listSelected, static_cast<int>(backups.size()));
                    }
                    else
                    {
                        restoreArmed = listSelected;
                        restoreNote.clear();
                    }
                }
            }
            if (back || (ach && accept) || (!ach && accept && listSelected == rowsN - 1))
            {
                listPage = 0;
                restoreArmed = -1;
                restoreNote.clear();
            }
            if (IsFileDropped())
                UnloadDroppedFiles(LoadDroppedFiles());

            BeginDrawing();
            BeginMode2D(uiCam);
            background(W, H, t);
            DrawRectangle(0, 0, W, H, Color{0, 0, 0, 120});
            DrawRectangleRounded(Rectangle{70.0f, 16.0f, 820.0f, ui::kFooterY - 30.0f}, 0.03f, 6, ui::kPanel);
            ui::say(fonts.bold, kSubtitle, 100.0f, 30.0f, 11.0f, ui::kAccent, 2.2f);
            ui::say(fonts.head, statsPage ? "STATS" : (ach ? "ACHIEVEMENTS" : "RESTORE A BACKUP"), 100.0f, 44.0f, 30.0f, ui::kInk, 1.5f);
            if (statsPage)
            {
                // left: the record; right: wins with each fighter
                const int fights = stats.wins + stats.losses;
                char buf[96];
                const auto line = [&](int i, const char *name, const char *value)
                {
                    const float y = 104.0f + i * 27.0f;
                    DrawRectangleRounded(Rectangle{rowX, y, 380.0f, 24.0f}, 0.25f, 6, ui::kButton);
                    ui::say(fonts.body, name, rowX + 12.0f, y + 5.0f, 13.0f, ui::kMuted);
                    ui::say(fonts.bold, value, rowX + 368.0f - ui::width(fonts.bold, value, 13.0f), y + 5.0f, 13.0f, ui::kInk);
                };
                std::snprintf(buf, sizeof(buf), "%d", stats.wins); line(0, "Fights won", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.losses); line(1, "Fights lost", buf);
                std::snprintf(buf, sizeof(buf), "%d%%", fights ? (stats.wins * 100 + fights / 2) / fights : 0); line(2, "Win rate", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.streak); line(3, "Winning streak now", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.best); line(4, "Best winning streak", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.pins); line(5, "Wins by pin", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.kos); line(6, "Wins by knockout", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.subs); line(7, "Wins by submission", buf);
                std::snprintf(buf, sizeof(buf), "%d", stats.blazin); line(8, "Blazin' moves landed", buf);
                std::snprintf(buf, sizeof(buf), "%lldh %02lldm", stats.secs / 3600, (stats.secs / 60) % 60); line(9, "Time fought", buf);
                ui::say(fonts.bold, "WINS WITH EACH FIGHTER", rowX + 400.0f, 88.0f, 11.0f, ui::kAccent, 2.0f);
                if (stats.winsWith.empty())
                    ui::say(fonts.body, "None yet.", rowX + 400.0f, 108.0f, 13.0f, ui::kMuted);
                const int topN = std::min<int>(static_cast<int>(stats.winsWith.size()), 12);
                const int most = topN ? std::max(1, stats.winsWith[0].first) : 1;
                for (int i = 0; i < topN; ++i)
                {
                    const float y = 104.0f + i * 27.0f;
                    const auto &w = stats.winsWith[i];
                    ui::say(fonts.body, fighterName(w.second), rowX + 400.0f, y + 5.0f, 13.0f, ui::kInk);
                    DrawRectangleRounded(Rectangle{rowX + 530.0f, y + 6.0f, 190.0f * w.first / most, 12.0f}, 0.5f, 6, ui::kAccent);
                    std::snprintf(buf, sizeof(buf), "%d", w.first);
                    ui::say(fonts.bold, buf, rowX + 728.0f, y + 5.0f, 13.0f, ui::kInk);
                }
                const char *help = "Counted from player 1's side since this version; fights with the health or momentum cheats on do not count.   Esc / B: back.";
                ui::say(fonts.body, help, rowX, ui::kFooterY - 29.0f, 11.0f, ui::kDim);
            }
            else if (ach)
            {
                int got = 0;
                for (long long w : achWhen)
                    got += w != 0 ? 1 : 0;
                char sub[96];
                std::snprintf(sub, sizeof(sub), "%d of %d unlocked     fights won: %d", got, kAchCount, achWins);
                ui::say(fonts.bold, sub, 100.0f, 82.0f, 12.0f, ui::kMuted);
                // two columns of cards: the name, what to do, and when it was unlocked
                const int perCol = (kAchCount + 1) / 2;
                const float colW = 374.0f, cardH = 33.0f, y0 = 104.0f;
                for (int i = 0; i < kAchCount; ++i)
                {
                    const float x = rowX + (i / perCol) * (colW + 12.0f), y = y0 + (i % perCol) * (cardH + 2.0f);
                    const bool have = achWhen[i] != 0;
                    DrawRectangleRounded(Rectangle{x, y, colW, cardH}, 0.2f, 6, have ? Color{60, 48, 14, 235} : ui::kButton);
                    ui::say(fonts.bold, kAchievements[i].name, x + 10.0f, y + 3.0f, 12.0f, have ? Color{255, 225, 120, 255} : ui::kMuted);
                    ui::say(fonts.body, kAchievements[i].desc, x + 10.0f, y + 18.0f, 10.0f, have ? ui::kInk : ui::kDim);
                    char when[32] = "LOCKED";
                    if (have && achWhen[i] > 1)
                    {
                        const std::time_t tt = static_cast<std::time_t>(achWhen[i]);
                        std::strftime(when, sizeof(when), "%b %d %Y", std::localtime(&tt));
                    }
                    else if (have)
                        std::snprintf(when, sizeof(when), "UNLOCKED");
                    ui::say(fonts.bold, when, x + colW - 10.0f - ui::width(fonts.bold, when, 10.0f), y + 4.0f, 10.0f, have ? ui::kGood : ui::kDim);
                }
                const char *help = "Earned in the game, from player 1's side. Fights with the health or momentum cheats on do not count.   Esc / B: back.";
                ui::say(fonts.body, help, rowX, ui::kFooterY - 29.0f, 11.0f, ui::kDim);
            }
            else
            {
                if (backups.empty())
                    ui::say(fonts.body, "No backups yet. The game makes one at every start when your saves or settings have changed.", rowX + 12.0f, rowY0 - 20.0f, 12.0f, ui::kMuted);
                for (int i = 0; i < rowsN; ++i)
                {
                    const float y = rowY0 + i * rowH;
                    const bool on = i == listSelected;
                    const float pulse = on ? 0.5f + 0.5f * std::sin(t * 5.0) : 0.0f;
                    const Rectangle r{rowX, y, rowW, rowH - 2.0f};
                    if (on)
                    {
                        DrawRectangleRounded(r, 0.25f, 6, ui::kRowSel);
                        DrawRectangleRoundedLinesEx(r, 0.25f, 6, 1.6f, Color{ui::kAccent.r, ui::kAccent.g, ui::kAccent.b, (unsigned char)(190 + 65 * pulse)});
                    }
                    else if (i == rowsN - 1)
                        DrawRectangleRounded(r, 0.25f, 6, ui::kButton);
                    if (i == rowsN - 1)
                    {
                        ui::say(fonts.bold, "\xE2\x80\xB9  Back", rowX + 12.0f, y + 4.0f, 13.0f, ui::kInk);
                        continue;
                    }
                    ui::say(on ? fonts.bold : fonts.body, backups[i].label.c_str(), rowX + 12.0f, y + 4.0f, 13.0f, ui::kInk);
                    const char *what = restoreArmed == i ? "Press Enter again to restore" : (on ? "Enter: restore" : "");
                    ui::say(fonts.bold, what, rowX + rowW - 12.0f - ui::width(fonts.bold, what, 12.0f), y + 4.5f, 12.0f,
                            restoreArmed == i ? ui::kWarn : ui::kGold);
                }
                const std::string help1 = restoreNote.empty()
                                              ? "Saves are your memory cards; Settings are launcher.cfg, controls.cfg and achievements.cfg."
                                              : restoreNote;
                const char *help2 = "What is there now is kept as a new backup first, so a restore can be undone. Esc / B: back.";
                ui::say(fonts.body, help1.c_str(), rowX, ui::kFooterY - 46.0f, 12.0f, restoreNote.empty() ? ui::kMuted : ui::kGood);
                ui::say(fonts.body, help2, rowX, ui::kFooterY - 29.0f, 12.0f, ui::kDim);
            }
            DrawRectangle(0, (int)ui::kFooterY, W, H - (int)ui::kFooterY, ui::kFooter);
            ui::say(fonts.bold, DJV_VERSION, 18.0f, ui::kFooterY + 10.0f, 11.5f, ui::kDim);
            EndMode2D();
            EndDrawing();
            if (selfTest && ++frames == 5)
            {
                Image img = LoadImageFromScreen();
                ExportImage(img, selfTest);
                UnloadImage(img);
                quit = true;
            }
            continue;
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
#if defined(_WIN32)
                const bool finished = setup.done.load();
#else
                int status = 0;
                const bool finished = waitpid(setup.pid, &status, WNOHANG) == setup.pid;
#endif
                if (finished)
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
                            setup.note = std::string("That is not an ") + kDiscTypes + " file";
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

        const Item *items = options ? kOptionsPage : (extras ? kExtrasPage : kMainPage);
        const int Count = options ? kOptionsCount : (extras ? kExtrasCount : kMainCount);
        const auto isAction = [](Item it) { return it == Play || it == Quit || it == Extras || it == Options || it == Back || it == Controls || it == Handheld || it == Report ||
                                                   it == AchRow || it == StatsRow || it == RestoreRow; };

        // Where each row of this page is: the main page has PLAY, two sections and a row of buttons; the other
        // pages have their sections and a BACK button. The same rectangles serve the mouse and the drawing.
        struct Layout
        {
            std::vector<Rectangle> r;
            std::vector<std::pair<float, const char *>> heads; // section titles: y, text
            float helpY = 0.0f;
            int buttonRow = -1; // first item drawn side by side (main page), -1: none
        };
        const auto layoutFor = [&](bool ext, bool opt, int count)
        {
            Layout L;
            float y = 146.0f;
            const auto head = [&](const char *t) { L.heads.emplace_back(y, t); y += 20.0f; };
            // More options has 13 rows: a little tighter, so its help text stays clear of the status bar
            const float rowH = opt ? 21.5f : 25.0f, rowStep = opt ? 23.0f : 27.0f;
            const auto row = [&]() { L.r.push_back(Rectangle{ui::kX, y, ui::kW, rowH}); y += rowStep; };
            if (!ext && !opt)
            {
                L.r.push_back(Rectangle{ui::kX, 86.0f, ui::kW, 46.0f}); // PLAY
                head("PICTURE");
                for (int i = 0; i < 5; ++i)
                    row();
                head("SOUND AND FEEL");
                for (int i = 0; i < 3; ++i)
                    row();
                y += 10.0f;
                L.buttonRow = static_cast<int>(L.r.size());
                const int n = count - L.buttonRow;
                const float gap = 7.0f, bw = (ui::kW - gap * (n - 1)) / n;
                for (int i = 0; i < n; ++i)
                    L.r.push_back(Rectangle{ui::kX + i * (bw + gap), y, bw, 30.0f});
                y += 30.0f;
            }
            else
            {
                if (ext)
                {
                    head("HI-RES AND LOOK");
                    for (int i = 0; i < 5; ++i)
                        row();
                    head("TOOLS");
                    for (int i = 0; i < count - 6; ++i)
                        row();
                }
                else
                {
                    head("IN THE GAME");
                    for (int i = 0; i < 8; ++i)
                        row();
                    head("YOUR FILES");
                    for (int i = 0; i < count - 9; ++i)
                        row();
                }
                y += 10.0f;
                L.r.push_back(Rectangle{ui::kX, y, ui::kW, 30.0f}); // BACK
                y += 30.0f;
            }
            L.helpY = y + 14.0f;
            return L;
        };
        Layout lay = layoutFor(extras, options, Count);

        const Vector2 mouse{GetMousePosition().x / uiScale, GetMousePosition().y / uiScale};
        for (int i = 0; i < Count; ++i)
        {
            const Rectangle &r = lay.r[i];
            if (CheckCollisionPointRec(mouse, r))
            {
                if (GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f)
                    selected = i;
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
                {
                    selected = i;
                    if (isAction(items[i]) || items[i] == OpenFolder)
                        accept = true;
                    else
                        change = mouse.x < r.x + r.width * 0.6f ? -1 : 1;
                }
            }
        }

        // The buttons side by side: left and right move between them; down goes back to the top, up to the
        // row above them.
        if (lay.buttonRow >= 0 && selected >= lay.buttonRow)
        {
            if (change != 0)
            {
                selected = std::max(lay.buttonRow, std::min(Count - 1, selected + change));
                change = 0;
            }
            if (move == 1)
                selected = 0, move = 0;
            else if (move == -1)
                selected = lay.buttonRow - 1, move = 0;
        }
        selected = (selected + move + Count) % Count;
        const Item cur = items[selected];
        if (isAction(cur))
            change = 0;
        else if (accept && change == 0 && cur != OpenFolder)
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
            case Aspect: s.aspect = ps2x_aspect::step(s.aspect, change); break;
            case Sharpen: s.sharp = (s.sharp + change + 5) % 5; break;
            case Renderer: s.renderer ^= 1; break;
            case Perf: s.perf ^= 1; break;
            case HdTex: s.texhd ^= 1; break;
            case HdMovies: s.moviehd ^= 1; break;
            case Smooth: s.movie60 ^= 1; break;
            case SfxFilter: s.sfxgauss ^= 1; break;
            case Prompts: s.prompts = (s.prompts + change + 3) % 3; break;
            case Unlock: s.unlock ^= 1; break;
            case Rumble: s.vibration = std::max(0, std::min(3, s.vibration + change)); break;
            case MusicVol: s.musicvol = std::max(0, std::min(100, s.musicvol + 10 * change)); break;
            case SfxVol: s.sfxvol = std::max(0, std::min(100, s.sfxvol + 10 * change)); break;
            case Fps: s.fps ^= 1; break;
            case FocusPause: s.focuspause ^= 1; break;
            case SkipIntro: s.skipintro ^= 1; break;
            case KeyboardRow: s.keyboardplayer = 3 - s.keyboardplayer; break;
            case UpdateCheckRow: s.updatecheck ^= 1; break;
            case HideCursor: s.hidecursor ^= 1; break;
            case AchToasts: s.achtoasts ^= 1; break;
            case RecordingRow: s.recording ^= 1; break;
            case OpenFolder: folderPick = (folderPick + change + 3) % 3; break;
            case Capture: s.capture ^= 1; break;
            default: break;
            }
            save(s);
        }
        if (accept && cur == Play && ready) start = true;
        else if (accept && cur == Play && !selfTest && !setupBusy)
        {
            if (!needDisc)
#if defined(_WIN32)
            {
                // the Windows package carries the game program; nothing to fetch, so only say what is wrong
                std::lock_guard<std::mutex> g(setup.lock);
                setup.note = "ps2EntryRunner.exe is missing";
            }
#else
                startInstall(setup, "");            // disc is here, the game program is not
#endif
            else if (!foundDisc.empty())
                startInstall(setup, foundDisc);
            else
                startChooser(setup);
        }
        if (accept && cur == Quit) quit = true;
        if (accept && cur == Handheld) { applyHandheld(s); save(s); handheldDone = true; }
        if (accept && cur == Report)
        {
            const std::string zip = makeProblemReport();
            reportNote = zip.empty() ? "Could not write the zip" : "Saved " + zip;
            if (!zip.empty() && !selfTest)
                OpenURL("https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues/new/choose");
        }
        if (accept && cur == AchRow) { listPage = 1; loadAchievements(achWhen, achWins); back = false; }
        if (accept && cur == StatsRow) { listPage = 3; stats = loadStats(); back = false; }
        if (accept && cur == RestoreRow) { listPage = 2; listSelected = 0; restoreArmed = -1; restoreNote.clear(); backups = listBackups(); back = false; }
        if (accept && cur == OpenFolder && !selfTest) openFolder(dir, kFolderSubs[folderPick]);
        if (accept && cur == Controls) { controlsPage = true; ctlSelected = 0; ctlMap = ps2x_controls::load(); back = false; }
        else if (accept && cur == Extras) { extras = true; selected = 0; }
        else if (accept && cur == Options) { options = true; selected = 0; }
        else if (extras && (back || (accept && cur == Back))) { extras = false; selected = kMainIndexOf(Extras); handheldDone = false; reportNote.clear(); }
        else if (options && (back || (accept && cur == Back))) { options = false; selected = kMainIndexOf(Options); }
        else if (back) quit = true;
        items = options ? kOptionsPage : (extras ? kExtrasPage : kMainPage);
        const int rows = options ? kOptionsCount : (extras ? kExtrasCount : kMainCount);
        lay = layoutFor(extras, options, rows);

        BeginDrawing();
        BeginMode2D(uiCam);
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
        }
        else
            background(W, H, t);

        // the panel: solid, with a slanted left edge
        {
            const Vector2 a{562.0f, 0.0f}, b{(float)W, 0.0f}, c{(float)W, ui::kFooterY}, d{480.0f, ui::kFooterY};
            DrawTriangle(a, d, c, ui::kPanel);
            DrawTriangle(a, c, b, ui::kPanel);
        }
        ui::say(fonts.bold, kSubtitle, ui::kX, 24.0f, 11.0f, ui::kAccent, 2.2f);
        {
            const char *title = "DEF JAM VENDETTA REMIX";
            float size = 30.0f;
            while (ui::width(fonts.head, title, size, 0.6f) > ui::kW && size > 18.0f)
                size -= 1.0f;
            ui::say(fonts.head, title, ui::kX, 40.0f, size, ui::kInk, 0.6f);
        }
        if (extras || options)
            ui::say(fonts.head, extras ? "EXTRAS" : "MORE OPTIONS", ui::kX, 92.0f, 26.0f, ui::kInk, 1.5f);

        // section titles
        for (const auto &h : lay.heads)
            ui::say(fonts.bold, h.second, ui::kX + 3.0f, h.first + 6.0f, 10.0f, ui::kDim, 2.2f);

        char value[96];
        static const char *kLevelNames[] = {"Off", "Low", "Med", "Full"};
        for (int i = 0; i < rows; ++i)
        {
            const Item item = items[i];
            const Rectangle r = lay.r[i];
            const bool on = i == selected;
            const float pulse = on ? 0.5f + 0.5f * std::sin(t * 5.0) : 0.0f;
            const bool disabled = item == Play && !ready && setupBusy;
            const char *label = "";
            value[0] = 0;
            enum { Text, Meter, Toggle, Levels, Segments } kind = Text;
            int number = 0;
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
                label = "Resolution";
                if (s.renderer == 0) std::snprintf(value, sizeof(value), "%s", scaleName(s.scale));
                else std::snprintf(value, sizeof(value), "PS2 original (software)");
                break;
            case Display: label = "Display"; std::snprintf(value, sizeof(value), "%s", s.fullscreen ? "Full screen" : "Window"); break;
            case Aspect: label = "Aspect"; std::snprintf(value, sizeof(value), "%s", ps2x_aspect::kShapes[s.aspect].name); break;
            case Sharpen: label = "Sharpening"; kind = Levels; number = s.sharp; std::snprintf(value, sizeof(value), "%s", kSharpNames[s.sharp]); break;
            case Renderer: label = "Renderer"; std::snprintf(value, sizeof(value), "%s", s.renderer ? "Software" : "GPU"); break;
            case MusicVol: label = "Music and movies"; kind = Meter; number = s.musicvol; break;
            case SfxVol: label = "Sound effects"; kind = Meter; number = s.sfxvol; break;
            case Rumble: label = "Vibration"; kind = Segments; number = s.vibration; break;
            case Controls: label = "Controls"; break;
            case Options: label = "More options"; break;
            case Extras: label = "Extras"; break;
            case Quit: label = "Quit"; break;
            case Back: label = "Back"; break;
            case Fps: label = "FPS counter"; kind = Toggle; number = s.fps; break;
            case FocusPause: label = "Pause in the background"; kind = Toggle; number = s.focuspause; break;
            case KeyboardRow: label = "Keyboard plays"; std::snprintf(value, sizeof(value), "Player %d", s.keyboardplayer); break;
            case SkipIntro: label = "Skip intro movies"; kind = Toggle; number = s.skipintro; break;
            case UpdateCheckRow: label = "Check for updates"; kind = Toggle; number = s.updatecheck; break;
            case HideCursor: label = "Hide the mouse in full screen"; kind = Toggle; number = s.hidecursor; break;
            case AchToasts: label = "Achievement pop-ups"; kind = Toggle; number = s.achtoasts; break;
            case RecordingRow: label = "Recording mode"; kind = Toggle; number = s.recording; break;
            case AchRow: label = "Achievements"; break;
            case StatsRow: label = "Stats"; break;
            case RestoreRow: label = "Restore a backup"; break;
            case OpenFolder: label = "Open folder"; std::snprintf(value, sizeof(value), "%s", kFolderNames[folderPick]); break;
            case Unlock: label = "Unlock everything"; kind = Toggle; number = s.unlock; break;
            case Perf: label = "Performance log"; kind = Toggle; number = s.perf; break;
            case Report:
                label = "Report a problem";
                std::snprintf(value, sizeof(value), "%s", reportNote.empty() ? "Make zip" : (reportNote.size() > 4 && reportNote[0] == 'S' ? "Saved" : "Failed"));
                break;
            case Handheld:
                label = "Handheld settings";
                std::snprintf(value, sizeof(value), "%s", handheldDone ? "Applied" : (isSteamDeck() ? "Steam Deck: apply" : "Apply"));
                break;
            case HdTex:
                label = "Hi-res images";
                if (nTex == 0) std::snprintf(value, sizeof(value), "None installed");
                else if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else if (s.texhd) std::snprintf(value, sizeof(value), "On  \xC2\xB7  %d files", nTex);
                else std::snprintf(value, sizeof(value), "Off");
                break;
            case HdMovies:
                label = "Hi-res movies";
                if (nMovies == 0) std::snprintf(value, sizeof(value), "None installed");
                else if (s.moviehd) std::snprintf(value, sizeof(value), "On  \xC2\xB7  %d movies", nMovies);
                else std::snprintf(value, sizeof(value), "Off (original)");
                break;
            case Smooth:
                label = "60 fps movies";
                if (nSmooth == 0) std::snprintf(value, sizeof(value), "None made");
                else if (!s.moviehd) std::snprintf(value, sizeof(value), "Needs hi-res movies");
                else if (s.movie60) std::snprintf(value, sizeof(value), "On  \xC2\xB7  %d of %d", nSmooth, nMovies);
                else std::snprintf(value, sizeof(value), "Off (30 fps)");
                break;
            case Prompts:
                label = "Button letters";
                if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else if (nPrompts[s.prompts] == 0) std::snprintf(value, sizeof(value), "%s (not made)", kPromptNames[s.prompts]);
                else std::snprintf(value, sizeof(value), "%s", kPromptNames[s.prompts]);
                break;
            case SfxFilter:
                label = "Sound effect filter";
                std::snprintf(value, sizeof(value), "%s", s.sfxgauss ? "Console (softer)" : "Off (sharper)");
                break;
            case Capture:
                label = "Capture game images";
                if (s.renderer != 0) std::snprintf(value, sizeof(value), "GPU only");
                else kind = Toggle, number = s.capture;
                break;
            }

            if (item == Play)
            {
                // the big slanted bar
                Color top = disabled || !ready ? Color{120, 92, 40, 255}
                                               : (on ? Color{(unsigned char)(214 + 16 * pulse), (unsigned char)(28 + 10 * pulse), (unsigned char)(36 + 10 * pulse), 255}
                                                     : Color{176, 22, 30, 255});
                if (!ready && !disabled)
                    top = Color{180, 120, 30, 255};
                slab(r.x, r.y, r.width - 14.0f, r.height, 14.0f, top, top);
                if (on)
                {
                    DrawLineEx(Vector2{r.x + 14.0f, r.y - 3.0f}, Vector2{r.x + r.width, r.y - 3.0f}, 2.0f, Color{255, 255, 255, (unsigned char)(120 + 100 * pulse)});
                    DrawLineEx(Vector2{r.x - 3.0f, r.y + r.height + 3.0f}, Vector2{r.x + r.width - 14.0f, r.y + r.height + 3.0f}, 2.0f, Color{255, 255, 255, (unsigned char)(120 + 100 * pulse)});
                }
                const float size = ready ? 28.0f : 22.0f;
                ui::say(fonts.head, label, r.x + 24.0f, r.y + (r.height - size) / 2.0f - 1.0f, size, disabled ? Color{220, 220, 220, 200} : ui::kInk, ready ? 2.5f : 1.0f);
                const char *hint = "Enter  \xC2\xB7  A";
                ui::say(fonts.body, hint, r.x + r.width - 28.0f - ui::width(fonts.body, hint, 11.0f), r.y + 17.0f, 11.0f, Color{255, 227, 225, 230});
                continue;
            }
            const bool isButton = isAction(item);
            if (isButton)
            {
                DrawRectangleRounded(r, 0.2f, 6, on ? ui::kRowSel : ui::kButton);
                if (on)
                    DrawRectangleRoundedLinesEx(r, 0.2f, 6, 1.6f, Color{ui::kAccent.r, ui::kAccent.g, ui::kAccent.b, (unsigned char)(190 + 65 * pulse)});
                const bool arrow = item == Controls || item == Options || item == Extras;
                const bool center = lay.buttonRow >= 0 && i >= lay.buttonRow;
                std::string text = item == Back ? std::string("\xE2\x80\xB9  ") + label : std::string(label);
                const float size = 12.5f;
                if (center && arrow)
                {
                    ui::say(fonts.bold, text.c_str(), r.x + 10.0f, r.y + 8.0f, size, ui::kInk);
                    ui::say(fonts.bold, "\xE2\x80\xBA", r.x + r.width - 14.0f, r.y + 7.0f, size + 1.0f, ui::kMuted);
                }
                else if (center)
                    ui::say(fonts.bold, text.c_str(), r.x + (r.width - ui::width(fonts.bold, text.c_str(), size)) / 2.0f, r.y + 8.0f, size, ui::kInk);
                else
                {
                    ui::say(fonts.bold, text.c_str(), r.x + 14.0f, r.y + 8.0f, size, ui::kInk);
                    if (value[0])
                        ui::say(fonts.body, value, r.x + r.width - 14.0f - ui::width(fonts.body, value, 12.0f), r.y + 8.5f, 12.0f, on ? ui::kGold : ui::kMuted);
                }
                continue;
            }
            if (on)
            {
                DrawRectangleRounded(r, 0.22f, 6, ui::kRowSel);
                DrawRectangleRoundedLinesEx(r, 0.22f, 6, 1.6f, Color{ui::kAccent.r, ui::kAccent.g, ui::kAccent.b, (unsigned char)(190 + 65 * pulse)});
            }
            ui::say(on ? fonts.bold : fonts.body, label, r.x + 12.0f, r.y + 5.5f, 13.5f, ui::kInk);
            const float right = r.x + r.width - 12.0f, cy = r.y + r.height / 2.0f;
            switch (kind)
            {
            case Meter:
            {
                char pct[8];
                std::snprintf(pct, sizeof(pct), "%d%%", number);
                const float pw = 34.0f;
                ui::say(fonts.body, pct, right - ui::width(fonts.body, pct, 12.0f), r.y + 6.5f, 12.0f, on ? ui::kGold : ui::kMuted);
                ui::meter(right - pw - 6.0f - 110.0f, cy - 2.5f, 110.0f, number);
                break;
            }
            case Toggle:
                ui::toggle(right - 30.0f, cy - 8.0f, number != 0);
                break;
            case Segments:
                ui::segments(fonts.body, right, cy - 9.0f, kLevelNames, 4, number, 10.5f);
                break;
            case Levels:
            {
                float x = right - 4 * 18.0f;
                for (int k = 0; k < 4; ++k)
                    DrawRectangleRounded(Rectangle{x + k * 18.0f, cy - 3.0f, 15.0f, 6.0f}, 0.4f, 4, k < number ? ui::kAccent : ui::kTrack);
                ui::say(fonts.body, value, x - 10.0f - ui::width(fonts.body, value, 12.0f), r.y + 6.5f, 12.0f, on ? ui::kGold : ui::kMuted);
                break;
            }
            case Text:
                if (value[0])
                {
                    const float vw = ui::width(fonts.body, value, 12.5f);
                    if (on)
                    {
                        ui::say(fonts.bold, "\xE2\x80\xBA", right - 6.0f, r.y + 4.5f, 14.0f, ui::kInk);
                        ui::say(fonts.body, value, right - 16.0f - vw, r.y + 6.0f, 12.5f, ui::kGold);
                        ui::say(fonts.bold, "\xE2\x80\xB9", right - 28.0f - vw, r.y + 4.5f, 14.0f, ui::kInk);
                    }
                    else
                        ui::say(fonts.body, value, right - vw, r.y + 6.0f, 12.5f, ui::kMuted);
                }
                break;
            }
        }

        // what the selected row does, or where setup stands
        {
            std::string line1, line2;
            Color c1 = ui::kMuted;
            if (!ready)
            {
                if (setupBusy)
                {
                    line1 = setupNote.empty() ? "Working..." : setupNote;
                    line2 = "Extracting your disc takes a few minutes. Details go to install.log.";
                    c1 = ui::kInk;
                }
                else if (setup.failed)
                {
                    line1 = "Setup stopped: " + setupNote;
                    line2 = "See install.log in the game folder. Enter: try again.";
                    c1 = Color{255, 130, 120, 255};
                }
                else if (!needDisc)
                {
                    line1 = "Your disc is ready. The game program is missing.";
#if defined(_WIN32)
                    line2 = "Download the Windows package again: ps2EntryRunner.exe belongs next to DefJamLauncher.exe.";
#else
                    line2 = "Enter: download it (or build it if this system needs that).";
#endif
                    c1 = ui::kInk;
                }
                else if (!foundDisc.empty())
                {
                    line1 = "Found: " + foundDisc;
                    line2 = std::string("Enter: use this file.  O: choose another, or drag an ") + kDiscTypes + " file onto this window.";
                    c1 = ui::kInk;
                }
                else
                {
                    line1 = !setupNote.empty() ? setupNote : (setup.searching ? "Looking for your Def Jam Vendetta disc file on this computer..."
                                                                              : "No disc file found on this computer.");
                    line2 = std::string("Drag your ") + kDiscTypes + " file onto this window, or press Enter to choose it.";
                    c1 = ui::kInk;
                }
                while (line1.size() > 24 && ui::width(fonts.body, line1.c_str(), 12.0f) > ui::kW) // keep the end: the file name
                    line1 = "..." + line1.substr(line1.size() > 12 ? 9 : 0);
            }
            else
            {
                switch (items[selected])
                {
                case Play: line1 = "In the game: F1 or L3+R3 opens the settings, F11 switches full screen, F12 saves a screenshot."; break;
                case Resolution: line1 = "How sharp the game is drawn. The top steps need a strong graphics card; on Grimeyville use \"4K + smoother edges\"."; break;
                case Display: line1 = "Full screen or a window. F11 switches while you play."; break;
                case Aspect: line1 = "Wider shapes show more of the arena. Pick the one that matches your screen. 4:3 is the original picture."; break;
                case Sharpen: line1 = "Crisper crowd, floor and clothing textures when the game is drawn larger than the PS2 did."; break;
                case Renderer: line1 = "GPU draws on your graphics card and allows the higher resolutions. Software is the fallback."; break;
                case MusicVol: line1 = "Volume of the music and the movies. Also in the in-game settings (F1), where it changes at once."; break;
                case SfxVol: line1 = "Volume of the fighting, crowd and menu sounds. Also in the in-game settings (F1)."; break;
                case Rumble: line1 = "How hard your controller shakes when the game would shake a DualShock 2."; break;
                case Controls: line1 = "Choose the key and the controller button for each PS2 button."; break;
                case Options: line1 = "FPS counter, pausing in the background, the mouse, achievements, backups and the game's folders."; break;
                case Extras: line1 = "Hi-res images and movies, button letters, unlocking, and reporting a problem."; break;
                case Quit: line1 = "Close the launcher. Your settings are saved."; break;
                case HdTex: line1 = "Sharper menu text, icons and fighter textures from textures_hd/. Off shows the original ones."; break;
                case HdMovies: line1 = "Plays the re-made 2560 x 1792 movies from movies_hd/. Off plays the movies on the disc."; break;
                case Smooth: line1 = "Plays the 60 fps versions where they exist. Off plays the re-made movies at 30 fps."; break;
                case Prompts: line1 = "Shows Xbox or Switch button letters in the game's menus instead of the PlayStation symbols."; break;
                case SfxFilter: line1 = "Blends sound effects the way the PS2's sound chip did. Music and movie sound are not affected."; break;
                case Unlock: line1 = "Every fighter, stage and gallery picture is unlocked. A user record saved while this is on keeps them."; break;
                case Capture: line1 = "Saves every image the game draws to textures_dump/ for upscaling. Slower. Switches itself off after one run."; break;
                case Fps: line1 = "Shows frames per second in the top-left corner while you play."; break;
                case FocusPause: line1 = "Pauses the game and its sound while another window is in front (alt-tab), and carries on when you come back."; break;
                case KeyboardRow: line1 = s.keyboardplayer == 2 ? "Player 1 uses the controller, player 2 the keyboard. Without a controller the keyboard is player 1." : "The keyboard plays player 1, together with the first controller. Choose Player 2 to share the game with one controller."; break;
                case SkipIntro: line1 = "Starts at the title screen: the EA logo and the intro movie are skipped."; break;
                case HideCursor: line1 = "No mouse pointer over the game in full screen. Moving the mouse shows it for 2 seconds."; break;
                case RecordingRow: line1 = "For videos and streams: no FPS counter, pop-ups, notes or mouse over the game. Achievements still count."; break;
                case AchToasts: line1 = "The gold pop-up in the game when you unlock an achievement. They are still earned when this is off."; break;
                case AchRow: line1 = "See the 24 achievements, which ones you have, when you got them, and how many fights you have won."; break;
                case StatsRow: line1 = "Your record: wins and losses, streaks, pins and knockouts, Blazin' moves, time fought, wins per fighter."; break;
                case RestoreRow: line1 = "Put back an earlier copy of your saves or settings. The game keeps the last 5 of each."; break;
                case OpenFolder: line1 = "Opens the folder in your file manager. Left / right: the game folder, screenshots (F12) or your saves."; break;
                case UpdateCheckRow: line1 = "When the launcher opens, asks GitHub whether a newer version is out and offers its download page. Nothing is installed by itself."; break;
                case Report:
                    line1 = reportNote.empty() ? "Zips the game's logs, your settings and a description of your PC (no game files), then opens the bug report page."
                                               : reportNote + ". Attach it to your report; no game files are in it.";
                    break;
                case Handheld: line1 = "Steam Deck and other small screens: 720p detail, full screen, 16:9, medium sharpening, Xbox button letters."; break;
                case Perf: line1 = "Writes speed measurements to run.log once a second."; break;
                case Back: line1 = "Back to the main page (Esc or B)."; break;
                default: break;
                }
            }
            float y = lay.helpY;
            int lines = 0;
            for (const std::string &l : ui::wrap(fonts.body, line1, 12.0f, ui::kW))
                if (lines++ < 3 && y < ui::kFooterY - 16.0f)
                {
                    ui::say(fonts.body, l.c_str(), ui::kX, y, 12.0f, c1);
                    y += 16.0f;
                }
            for (const std::string &l : ui::wrap(fonts.body, line2, 12.0f, ui::kW))
                if (lines++ < 4 && y < ui::kFooterY - 16.0f)
                {
                    ui::say(fonts.body, l.c_str(), ui::kX, y, 12.0f, ui::kWarn);
                    y += 16.0f;
                }
        }

        // a newer release: a bar over the picture; a click or U opens its page
        {
            std::string tag, url;
            {
                std::lock_guard<std::mutex> g(updates.lock);
                tag = updates.tag;
                url = updates.url;
            }
            if (!tag.empty() && !controlsPage)
            {
                const Rectangle bar{18.0f, ui::kFooterY - 48.0f, 440.0f, 34.0f};
                const Vector2 mouse{GetMousePosition().x / uiScale, GetMousePosition().y / uiScale};
                const bool hover = CheckCollisionPointRec(mouse, bar);
                DrawRectangleRounded(bar, 0.3f, 6, hover ? Color{255, 210, 70, 255} : Color{240, 190, 50, 245});
                const std::string line = "NEW VERSION  " + tag + "  IS OUT";
                ui::say(fonts.bold, line.c_str(), bar.x + 14.0f, bar.y + 9.0f, 13.0f, Color{20, 20, 24, 255});
                const char *how = "Click or press U to download";
                ui::say(fonts.body, how, bar.x + bar.width - 14.0f - ui::width(fonts.body, how, 11.5f), bar.y + 10.5f, 11.5f, Color{40, 34, 20, 255});
                if (!selfTest && ((hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) || (IsKeyPressed(KEY_U) && !waiting)))
                    OpenURL(url.c_str());
            }
        }

        // the status bar: disc, controller, version, and the keys
        DrawRectangle(0, (int)ui::kFooterY, W, H - (int)ui::kFooterY, ui::kFooter);
        {
            const float y = ui::kFooterY + 10.0f, size = 11.5f;
            float x = 18.0f;
            const Color dot = ready ? ui::kGood : (setupBusy ? ui::kWarn : Color{255, 110, 100, 255});
            DrawCircleV(Vector2{x + 4.0f, y + 7.0f}, 4.0f, dot);
            x += 14.0f;
            const char *disc = ready ? "Disc ready" : (setupBusy ? "Setting up" : "Disc not set up");
            ui::say(fonts.bold, disc, x, y, size, ui::kMuted);
            x += ui::width(fonts.bold, disc, size) + 20.0f;
            std::string pad = "No controller";
            int pads = 0;
            for (int p = 0; p < 4; ++p)
                if (IsGamepadAvailable(p) && glfwJoystickIsGamepad(p) && ++pads == 1)
                {
                    const char *name = glfwGetJoystickName(p);
                    pad = std::string("Controller: ") + (name && name[0] ? name : "connected");
                }
            if (pads > 1)
                pad = std::to_string(pads) + " controllers";
            if (pad.size() > 44)
                pad = pad.substr(0, 42) + "...";
            ui::say(fonts.bold, pad.c_str(), x, y, size, ui::kMuted);
            x += ui::width(fonts.bold, pad.c_str(), size) + 20.0f;
            ui::say(fonts.bold, DJV_VERSION, x, y, size, ui::kDim);

            struct Hint { const char *key, *what; };
            const Hint main[] = {{"\xE2\x86\x91\xE2\x86\x93", "choose"}, {"\xE2\x86\x90\xE2\x86\x92", "change"}, {"Enter", "select"}, {"Esc", "quit"}};
            const Hint sub[] = {{"\xE2\x86\x91\xE2\x86\x93", "choose"}, {"\xE2\x86\x90\xE2\x86\x92", "change"}, {"Enter", "select"}, {"Esc", "back"}};
            const Hint *hints = (extras || options) ? sub : main;
            float hx = W - 18.0f;
            for (int k = 3; k >= 0; --k)
            {
                const float ww = ui::width(fonts.body, hints[k].what, size);
                hx -= ww;
                ui::say(fonts.body, hints[k].what, hx, y, size, ui::kDim);
                hx -= 5.0f + ui::keycapWidth(fonts.bold, hints[k].key, size - 1.0f);
                ui::keycap(fonts.bold, hints[k].key, hx, y - 3.0f, size - 1.0f);
                hx -= 16.0f;
            }
        }
        EndMode2D();
        EndDrawing();

        if (selfTest && ++frames == 5)
        {
            Image img = LoadImageFromScreen();
            ExportImage(img, selfTest);
            UnloadImage(img);
            quit = true;
        }
    }

    g_screenW = GetMonitorWidth(GetCurrentMonitor());
    g_screenH = GetMonitorHeight(GetCurrentMonitor());
    CloseWindow();
    if (start)
    {
        save(s);
        launch(s);
    }
    return 0;
}
