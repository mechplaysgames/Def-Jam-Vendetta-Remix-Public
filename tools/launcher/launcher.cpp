// Launcher for the recompiled game: pick display options, then start ps2EntryRunner.
// Original artwork only (art/, made by art/src) and fonts under the Open Font License; no game assets are used.
// Build: tools/launcher/build_launcher.sh (inside the ps2dev distrobox). Run on the host: ./DefJamLauncher
#include "raylib.h"
#include "arena.h"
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
#include <map>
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
#define DJV_VERSION "v0.2.10-test" // shown in the launcher's status bar; update for each release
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
        int backdrop = 0;   // behind the launcher: 0 the arena, 1 the player's own cover picture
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
                else if (!std::strcmp(key, "backdrop")) s.backdrop = value;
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
        s.backdrop = s.backdrop ? 1 : 0;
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
            std::fprintf(f, "updatecheck=%d\nhidecursor=%d\nachtoasts=%d\nrecording=%d\nbackdrop=%d\n", s.updatecheck, s.hidecursor, s.achtoasts, s.recording, s.backdrop);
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

    // ---- text ----
    // Fonts shipped in tools/launcher/fonts (SIL Open Font License, licences beside them): Sedgwick Ave Display, a
    // graffiti hand, for the title; Barlow Condensed for the menu and headings; Fira Sans for the rest. Without them a
    // system font is used. Each size is made when it is first needed, at the pixels it covers, so text stays sharp.
    const char *systemFont()
    {
        for (const char *path : {"/usr/share/fonts/google-noto/NotoSans-Black.ttf", "/usr/share/fonts/open-sans/OpenSans-ExtraBold.ttf",
                                 "/usr/share/fonts/liberation-sans/LiberationSans-Bold.ttf", "/usr/share/fonts/liberation-sans-fonts/LiberationSans-Bold.ttf",
                                 "/usr/share/fonts/dejavu-sans-fonts/DejaVuSans-Bold.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                                 "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf", "C:/Windows/Fonts/segoeuib.ttf", "C:/Windows/Fonts/arialbd.ttf",
                                 "C:/Windows/Fonts/tahomabd.ttf", "C:/Windows/Fonts/verdanab.ttf"})
            if (FileExists(path))
                return path;
        return "";
    }

    class Face
    {
    public:
        void open(const char *name, float scale)
        {
            scale_ = scale;
            path_ = systemFont();
            for (const char *dir : {"tools/launcher/fonts/", "fonts/"})
                if (FileExists((std::string(dir) + name).c_str()))
                {
                    path_ = std::string(dir) + name;
                    break;
                }
        }
        const Font &at(float size)
        {
            const int px = std::max(6, static_cast<int>(std::lround(size * scale_)));
            const auto have = sizes_.find(px);
            if (have != sizes_.end())
                return have->second;
            static std::vector<int> letters = []
            {
                std::vector<int> v;
                for (int c = 32; c < 256; ++c)
                    if (c < 127 || c > 160)
                        v.push_back(c);
                for (int c : {0x2022, 0x2039, 0x203A, 0x2190, 0x2191, 0x2192, 0x2193})
                    v.push_back(c);
                return v;
            }();
            Font f = path_.empty() ? GetFontDefault() : LoadFontEx(path_.c_str(), px, letters.data(), static_cast<int>(letters.size()));
            if (f.texture.id == 0)
                f = GetFontDefault();
            SetTextureFilter(f.texture, TEXTURE_FILTER_BILINEAR);
            return sizes_[px] = f;
        }
        float scale() const { return scale_; }

    private:
        std::string path_;
        float scale_ = 1.0f;
        std::map<int, Font> sizes_;
    };

    namespace ui
    {
        const Color kInk{244, 236, 224, 255}, kMuted{205, 196, 186, 255}, kDim{164, 154, 147, 255}, kTrack{84, 74, 72, 255};
        const Color kRed{206, 20, 28, 255}, kGold{255, 190, 84, 255}, kGood{104, 214, 132, 255}, kWarn{255, 190, 84, 255}, kBad{255, 122, 108, 255};
        const Color kNight{9, 7, 9, 255}, kCard{28, 22, 24, 225};
        const float kW = 1280.0f, kH = 720.0f, kX = 72.0f; // the window everything is laid out for, and its left margin
        const float kFootY = 684.0f;                       // the status line

        Color alpha(Color c, float a)
        {
            c.a = static_cast<unsigned char>(c.a * std::max(0.0f, std::min(1.0f, a)));
            return c;
        }
        float width(Face &f, const std::string &s, float size, float spacing = 0.0f) { return MeasureTextEx(f.at(size), s.c_str(), size, spacing).x; }
        void say(Face &f, const std::string &s, float x, float y, float size, Color c, float spacing = 0.0f)
        {
            const float k = f.scale();
            DrawTextEx(f.at(size), s.c_str(), Vector2{std::round(x * k) / k, std::round(y * k) / k}, size, spacing, c);
        }
        void sayRight(Face &f, const std::string &s, float right, float y, float size, Color c, float spacing = 0.0f)
        {
            say(f, s, right - width(f, s, size, spacing), y, size, c, spacing);
        }

        // The words of `s` in lines no wider than `w`.
        std::vector<std::string> wrap(Face &f, const std::string &s, float size, float w)
        {
            std::vector<std::string> lines;
            std::string line, word;
            for (size_t i = 0; i <= s.size(); ++i)
            {
                if (i == s.size() || s[i] == ' ')
                {
                    const std::string next = line.empty() ? word : line + " " + word;
                    if (!line.empty() && width(f, next, size) > w)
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

        // A slanted bar, like the menu's letters.
        void slab(float x, float y, float w, float h, Color c)
        {
            const float skew = h * 0.22f;
            const Vector2 a{x + skew, y}, b{x + w + skew, y}, d{x, y + h}, e{x + w, y + h};
            DrawTriangle(a, d, e, c);
            DrawTriangle(a, e, b, c);
        }

        void keycap(Face &f, const char *k, float x, float y, float size)
        {
            DrawRectangleRoundedLinesEx(Rectangle{x, y, width(f, k, size) + 12.0f, size + 8.0f}, 0.3f, 4, 1.0f, Color{140, 128, 122, 255});
            say(f, k, x + 6.0f, y + 4.0f, size, kInk);
        }

        void meter(float x, float y, float w, int pct, Color c)
        {
            slab(x, y, w, 10.0f, kTrack);
            if (pct > 0)
                slab(x, y, w * pct / 100.0f, 10.0f, c);
        }

        void toggle(float x, float y, bool on)
        {
            DrawRectangleRounded(Rectangle{x, y, 40.0f, 20.0f}, 1.0f, 10, on ? kRed : kTrack);
            DrawCircleV(Vector2{on ? x + 30.0f : x + 10.0f, y + 10.0f}, 7.5f, on ? kInk : Color{186, 176, 170, 255});
        }
    }

    // The launcher's look without the arena's pictures (or with "Backdrop: your cover"): plain stage lights, or the
    // player's cover filling the window, with a slow tilt and embers rising over it.
    void plainBackdrop(float w, float h, double t)
    {
        DrawRectangleGradientV(0, 0, (int)w, (int)h, Color{8, 4, 5, 255}, Color{70, 6, 10, 255});
        for (int i = 0; i < 3; ++i)
        {
            const float cx = w * (0.4f + 0.25f * i) + 60.0f * (float)std::sin(t * 0.5 + i * 2.1);
            DrawTriangle(Vector2{cx, -20.0f}, Vector2{cx - 180.0f, h}, Vector2{cx + 180.0f, h}, Color{255, 220, 200, 14});
        }
    }

    void coverBackdrop(const Texture2D &cover, float w, float h, double t)
    {
        const float zoom = 1.07f + 0.02f * (float)std::sin(t * 0.21);
        const float sw = w * zoom, sh = std::max(h * zoom, cover.height * (sw / cover.width));
        const float phase = 0.5f - 0.5f * (float)std::cos(t * (2.0 * PI / 56.0)); // down and up again in 56 s, eased
        const float oy = -(0.04f + 0.88f * phase) * (sh - h), ox = -(sw - w) * (0.5f + 0.25f * (float)std::sin(t * 0.13));
        const unsigned char lum = (unsigned char)(232 + 14 * std::sin(t * 1.7) * std::sin(t * 0.37));
        DrawTexturePro(cover, Rectangle{0, 0, (float)cover.width, (float)cover.height}, Rectangle{ox, oy, sw, sh}, Vector2{0, 0}, 0.0f, Color{lum, lum, lum, 255});
        BeginBlendMode(BLEND_ADDITIVE);
        for (int i = 0; i < 70; ++i)
        {
            const float seed = i * 12.9898f, speed = 18.0f + 34.0f * (0.5f + 0.5f * std::sin(seed * 3.1f));
            const float life = std::fmod((float)t * speed + i * 97.0f, h + 80.0f);
            const float ex = std::fmod(i * 137.5f, w) + 26.0f * (float)std::sin(t * 0.8 + seed) + life * 0.08f, ey = h + 20.0f - life;
            const float fade = std::fmin(1.0f, life / 120.0f) * (1.0f - life / (h + 80.0f));
            const float flick = 0.6f + 0.4f * (float)std::sin(t * 9.0 + seed * 5.0f), r = 1.2f + 1.6f * (0.5f + 0.5f * std::sin(seed * 7.7f));
            DrawCircleV(Vector2{ex, ey}, r * 2.6f, Color{255, 90, 20, (unsigned char)(40 * fade * flick)});
            DrawCircleV(Vector2{ex, ey}, r, Color{255, 190, 90, (unsigned char)(210 * fade * flick)});
        }
        EndBlendMode();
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
    // --selftest <picture.png> [page]: draw one page, save it and quit (tools/launcher/build_launcher.sh)
    const char *selfTest = argc >= 3 && !std::strcmp(argv[1], "--selftest") ? argv[2] : nullptr;
    const std::string testPage = selfTest && argc >= 4 ? argv[3] : "";

    Settings s;
    load(s);
    UpdateCheck updates;
    if (s.updatecheck && (!selfTest || std::getenv("PS2X_LAUNCHER_FAKE_UPDATE")))
        startUpdateCheck(updates);

    const float W = ui::kW, H = ui::kH;
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_VSYNC_HINT);
    SetTraceLogLevel(LOG_WARNING);
    {
        ps2x_window::Check check;
        InitWindow((int)W, (int)H, "Def Jam Vendetta - Launcher");
    }
    // Everything is laid out for 1280 x 720 and drawn up to twice that size where the screen has room (a smaller
    // screen gets the largest size that fits). PS2X_LAUNCHER_SCALE=<number> picks the size.
    float uiScale = 2.0f;
    {
        const int mon = GetCurrentMonitor();
        const float mw = static_cast<float>(GetMonitorWidth(mon)), mh = static_cast<float>(GetMonitorHeight(mon));
        if (mw > 0.0f && mh > 0.0f)
            uiScale = std::min(uiScale, std::min(mw * 0.92f / W, mh * 0.88f / H));
        if (selfTest)
            uiScale = 1.0f; // previews stay 1280 x 720
        if (const char *v = std::getenv("PS2X_LAUNCHER_SCALE"))
            if (std::atof(v) > 0.0)
                uiScale = static_cast<float>(std::atof(v));
        uiScale = std::max(0.6f, std::min(4.0f, uiScale));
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
    Face tag, head, body, bold;
    tag.open("SedgwickAveDisplay-Regular.ttf", uiScale);
    head.open("BarlowCondensed-ExtraBoldItalic.ttf", uiScale);
    body.open("FiraSans-SemiBold.ttf", uiScale);
    bold.open("FiraSans-Bold.ttf", uiScale);

    // Optional cover picture supplied by the player (not part of the repository): launcher_art/cover.png or .jpg.
    // It hangs beside the ring as the fight poster, or fills the window (Extras, Backdrop).
    Texture2D cover{};
    for (const char *path : {"launcher_art/cover.png", "launcher_art/cover.jpg", "launcher_art/cover.jpeg",
                             "launcher_art/boxart.png", "launcher_art/boxart.jpg"})
        if (cover.id == 0)
            cover = arena::loadPicture(path);
    const bool hasCover = cover.id != 0;
    arena::Scene scene;
    scene.load(cover);

    bool haveGame = FileExists(kGame), haveIso = FileExists(kIso), haveDisc = FileExists(kElf);
    bool ready = haveGame && haveIso && haveDisc;
    Setup setup;
    if (testPage == "setup")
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

    // ---- the pages ----
    enum Page { Home, Picture, Sound, ControlsPage, Game, Extras, PageCount, Mapping, Achievements, StatsPage, RestorePage };
    enum Item { Play, GoPicture, GoSound, GoControls, GoGame, GoRecord, GoExtras, Quit,
                Resolution, Display, Aspect, Sharpen, Renderer, HdTex, HdMovies, Smooth,
                MusicVol, SfxVol, SfxFilter,
                MapButtons, KeyboardRow, Prompts, Rumble,
                SkipIntro, FocusPause, HideCursor, Fps, AchToasts, RecordingRow, Unlock,
                OpenFolder, RestoreRow, Report, UpdateCheckRow, Handheld, Backdrop, Capture, Perf, Back };
    static const std::vector<Item> kItems[PageCount] = {
        {Play, GoPicture, GoSound, GoControls, GoGame, GoRecord, GoExtras, Quit},
        {Resolution, Display, Aspect, Sharpen, Renderer, HdTex, HdMovies, Smooth, Back},
        {MusicVol, SfxVol, SfxFilter, Back},
        {MapButtons, Prompts, Rumble, KeyboardRow, Back},
        {SkipIntro, FocusPause, HideCursor, Fps, AchToasts, RecordingRow, Unlock, Back},
        {OpenFolder, RestoreRow, Report, UpdateCheckRow, Backdrop, Handheld, Capture, Perf, Back}};
    static const char *kPageNames[PageCount] = {"", "PICTURE", "SOUND", "CONTROLS", "GAME", "EXTRAS"};
    // rows that do something instead of holding a value
    const auto isAction = [](Item it) { return it <= Quit || it == MapButtons || it == OpenFolder || it == RestoreRow || it == Report || it == Handheld || it == Back; };

    int page = Home, selected = 0, nextPage = -1, nextRow = 0;
    if (testPage == "picture") page = Picture;
    else if (testPage == "sound") page = Sound;
    else if (testPage == "controls") page = ControlsPage;
    else if (testPage == "game") page = Game;
    else if (testPage == "extras") page = Extras;
    else if (testPage == "mapping") page = Mapping;
    else if (testPage == "achievements") page = Achievements;
    else if (testPage == "stats") page = StatsPage;
    else if (testPage == "restore") page = RestorePage;
    const auto homeRow = [&](int from) // the menu line that leads to a page
    {
        const Item it = from == Picture ? GoPicture : from == Sound ? GoSound : from == ControlsPage ? GoControls : from == Game ? GoGame
                      : from == Extras ? GoExtras : from == Achievements || from == StatsPage ? GoRecord : Play;
        return static_cast<int>(std::find(kItems[Home].begin(), kItems[Home].end(), it) - kItems[Home].begin());
    };
    const auto rowOf = [&](int p, Item it) { return static_cast<int>(std::find(kItems[p].begin(), kItems[p].end(), it) - kItems[p].begin()); };

    std::string reportNote;    // what the Report row says after a report was made
    bool handheldDone = false; // "applied" shown on the Handheld row until the page is left
    int folderPick = 0;        // Open folder: 0 the game folder, 1 screenshots, 2 saves
    static const char *kFolderNames[] = {"Game folder", "Screenshots", "Saves"};
    static const char *kFolderSubs[] = {"", "screenshots", "disc/mc0"};
    // Button mapping: one row per PS2 button, then "reset to defaults" and "back" (tools/input/ps2x_controls.h)
    bool waiting = false;
    double waitStart = 0.0;
    ps2x_controls::Map ctlMap = ps2x_controls::load();
    const int kCtlReset = ps2x_controls::ButtonCount, kCtlBack = ps2x_controls::ButtonCount + 1, kCtlRows = ps2x_controls::ButtonCount + 2;
    // Restore a backup
    std::vector<Backup> backups = listBackups();
    int restoreArmed = -1;
    std::string restoreNote;
    // Achievements and stats
    std::vector<long long> achWhen;
    int achWins = 0;
    loadAchievements(achWhen, achWins);
    Stats stats = loadStats();
    const auto unlocked = [&] { return static_cast<int>(std::count_if(achWhen.begin(), achWhen.end(), [](long long w) { return w != 0; })); };

    bool start = false, quit = false, padLast = false, dragging = false;
    double playAt = -1.0; // when Play was pressed: the lights come up, then the game starts
    const double kPlaySeconds = 1.15;
    int frames = 0, stickHeld = 0;
    double stickNext = 0.0;
    float slabY = -1.0f, slabW = 0.0f, pageIn = 1.0f; // the red bar behind the chosen line; how far the page has slid in

    while (!WindowShouldClose() && !start && !quit)
    {
        if (nextPage >= 0)
        {
            page = nextPage;
            selected = nextRow;
            nextPage = -1;
            pageIn = 0.0f;
            slabY = -1.0f;
            dragging = false;
        }
        arena::cleanFpu();
        const double t = GetTime();
        const float dt = selfTest ? 1.0f : std::min(0.1f, GetFrameTime());
        const bool frozen = playAt >= 0.0; // the game is starting: nothing else is taken
        int move = 0, change = 0;
        bool accept = false, back = false, clear = false;
        const auto key = [](int k) { return IsKeyPressed(k) || IsKeyPressedRepeat(k); };
        if (key(KEY_DOWN) || key(KEY_S)) move = 1;
        if (key(KEY_UP) || key(KEY_W)) move = -1;
        if (key(KEY_RIGHT) || key(KEY_D)) change = 1;
        if (key(KEY_LEFT) || key(KEY_A)) change = -1;
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER) || IsKeyPressed(KEY_SPACE)) accept = true;
        if (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_BACKSPACE)) back = true;
        if (IsKeyPressed(KEY_DELETE)) clear = true;
        if (move || change || accept || back || clear || GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f)
            padLast = false;
        int stick = 0;
        bool padUsed = false;
        for (int pad = 0; pad < 4; ++pad)
        {
            if (!IsGamepadAvailable(pad))
                continue;
            const auto hit = [&](int b) { const bool p = IsGamepadButtonPressed(pad, b); padUsed = padUsed || p; return p; };
            if (hit(GAMEPAD_BUTTON_LEFT_FACE_DOWN)) move = 1;
            if (hit(GAMEPAD_BUTTON_LEFT_FACE_UP)) move = -1;
            if (hit(GAMEPAD_BUTTON_LEFT_FACE_RIGHT)) change = 1;
            if (hit(GAMEPAD_BUTTON_LEFT_FACE_LEFT)) change = -1;
            if (hit(GAMEPAD_BUTTON_RIGHT_FACE_DOWN) || hit(GAMEPAD_BUTTON_MIDDLE_RIGHT)) accept = true;
            if (hit(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT)) back = true;
            if (hit(GAMEPAD_BUTTON_RIGHT_FACE_UP)) clear = true;
            if (glfwJoystickIsGamepad(pad))
            {
                const float x = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_X), y = GetGamepadAxisMovement(pad, GAMEPAD_AXIS_LEFT_Y);
                if (std::fabs(y) > 0.6f && std::fabs(y) > std::fabs(x)) stick = y > 0.0f ? 2 : -2;
                else if (std::fabs(x) > 0.6f) stick = x > 0.0f ? 1 : -1;
            }
        }
        if (stick != 0 && (stick != stickHeld || t >= stickNext)) // the stick counts once, then repeats while held
        {
            stickNext = t + (stick != stickHeld ? 0.38 : 0.12);
            padUsed = true;
            if (std::abs(stick) == 2) move = stick / 2;
            else change = stick;
        }
        stickHeld = stick;
        padLast = padLast || padUsed;
        const Vector2 mouse{GetMousePosition().x / uiScale, GetMousePosition().y / uiScale};
        const bool mouseMoved = GetMouseDelta().x != 0.0f || GetMouseDelta().y != 0.0f, click = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        bool clicked = false; // this frame's accept or change came from the mouse
        if (frozen || waiting)
            move = change = 0, accept = back = false;

        const auto open = [&](int to, int row)
        {
            nextPage = to; // from the next frame on, so that one press can't act on both pages
            nextRow = row;
        };
        const auto leave = [&] // back to where this page was opened from
        {
            handheldDone = false;
            reportNote.clear();
            restoreArmed = -1;
            restoreNote.clear();
            if (page == Mapping) open(ControlsPage, rowOf(ControlsPage, MapButtons));
            else if (page == RestorePage) open(Extras, rowOf(Extras, RestoreRow));
            else open(Home, homeRow(page));
        };

        // ---- first-time setup ----
        const bool needDisc = !haveDisc || !haveIso;
        std::string foundDisc, setupNote;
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
                if (needDisc && IsKeyPressed(KEY_O) && !waiting)
                    startChooser(setup);
            }
        }
        else if (IsFileDropped())
            UnloadDroppedFiles(LoadDroppedFiles());
        {
            std::lock_guard<std::mutex> g(setup.lock);
            foundDisc = setup.found;
            setupNote = setup.note;
        }
        const bool setupBusy = setup.pid > 0;

        // ---- where the lines of this page are; the mouse and the drawing use the same places ----
        const bool list = page < PageCount;
        const float rowX = ui::kX, rowW = 560.0f, rowH = 42.0f, rowY0 = 176.0f;
        const float wideX = 96.0f, wideW = 1088.0f, mapY0 = 150.0f, mapH = 28.0f, bakY0 = 176.0f, bakH = 36.0f;
        std::vector<Rectangle> rows;
        if (page == Home)
            for (size_t i = 0; i < kItems[Home].size(); ++i)
                rows.push_back(i == 0 ? Rectangle{rowX - 10.0f, 252.0f, 330.0f, 62.0f} : Rectangle{rowX - 10.0f, 324.0f + (i - 1) * 43.0f, 330.0f, 40.0f});
        else if (list)
            for (size_t i = 0; i < kItems[page].size(); ++i)
                rows.push_back(Rectangle{rowX - 10.0f, rowY0 + i * rowH + (kItems[page][i] == Back ? 12.0f : 0.0f), rowW + 20.0f, rowH - 3.0f});
        else if (page == Mapping)
            for (int i = 0; i < kCtlRows; ++i)
                rows.push_back(Rectangle{wideX, mapY0 + i * mapH, wideW, mapH - 2.0f});
        else if (page == RestorePage)
            for (size_t i = 0; i <= backups.size(); ++i)
                rows.push_back(Rectangle{wideX, bakY0 + i * bakH, wideW, bakH - 3.0f});
        else
            rows.push_back(Rectangle{wideX, 636.0f, 150.0f, 32.0f}); // Back, on the pages to look at
        const int count = static_cast<int>(rows.size());
        const float valueRight = rowX + rowW - 4.0f, meterW = 190.0f, meterX = valueRight - 56.0f - meterW;

        // ---- the mouse ----
        const Rectangle tabs[2] = {{wideX, 96.0f, 214.0f, 44.0f}, {wideX + 226.0f, 96.0f, 110.0f, 44.0f}};
        if (!frozen && !waiting && !selfTest)
        {
            for (int i = 0; i < count; ++i)
                if (CheckCollisionPointRec(mouse, rows[i]))
                {
                    if (mouseMoved && !dragging)
                    {
                        if (selected != i)
                            restoreArmed = -1;
                        selected = i;
                    }
                    if (click)
                    {
                        selected = i;
                        clicked = true;
                        const Item it = list ? kItems[page][i] : Back;
                        if (!list || (isAction(it) && it != OpenFolder))
                            accept = true;
                        else if (it == MusicVol || it == SfxVol)
                            dragging = mouse.x >= meterX - 12.0f;
                        else if (it == Rumble)
                        {
                            for (int k = 0; k < 4; ++k)
                                if (mouse.x >= valueRight - (4 - k) * 58.0f && mouse.x < valueRight - (3 - k) * 58.0f)
                                    s.vibration = k, save(s);
                        }
                        else if (it == OpenFolder && mouse.x < rowX + rowW * 0.5f)
                            accept = true;
                        else // the arrows beside a value: left of its middle goes back, the rest goes on
                            change = mouse.x > rowX + rowW * 0.5f && mouse.x < valueRight - 100.0f ? -1 : 1;
                    }
                }
            if (dragging && list && (kItems[page][selected] == MusicVol || kItems[page][selected] == SfxVol))
            {
                const int v = std::max(0, std::min(10, static_cast<int>(std::lround((mouse.x - meterX) / meterW * 10.0f)))) * 10;
                int &vol = kItems[page][selected] == MusicVol ? s.musicvol : s.sfxvol;
                if (vol != v)
                    vol = v, save(s);
            }
            if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT))
                dragging = false;
            if ((page == Achievements || page == StatsPage) && click)
                for (int k = 0; k < 2; ++k)
                    if (CheckCollisionPointRec(mouse, tabs[k]))
                        page = k == 0 ? Achievements : StatsPage;
        }

        // ---- what was pressed ----
        if (move != 0 && count > 1)
        {
            selected = (selected + move + count) % count;
            restoreArmed = -1; // moving away cancels "press again to restore"
        }
        selected = std::min(selected, count - 1);
        if (page == Mapping)
        {
            if (waiting)
            {
                // The next key or controller button pressed becomes the mapping; nothing for 5 s cancels.
                int pressed = 0, padIn = -1;
                while (const int k = GetKeyPressed())
                    if (pressed == 0 && !ps2x_controls::keyReserved(k))
                        pressed = k;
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
                    pressed = 0, padIn = -1; // the press that started waiting
                if (pressed)
                    ps2x_controls::bindKey(ctlMap, selected, pressed);
                if (padIn >= 0)
                    ps2x_controls::bindPad(ctlMap, selected, padIn);
                if (pressed || padIn >= 0 || t - waitStart > 5.0)
                {
                    waiting = false;
                    ps2x_controls::save(ctlMap);
                }
            }
            else if (accept && selected < ps2x_controls::ButtonCount)
            {
                waiting = true;
                waitStart = t;
                while (GetKeyPressed()) {}
            }
            else if (accept && selected == kCtlReset)
            {
                ctlMap = ps2x_controls::defaults();
                ps2x_controls::save(ctlMap);
            }
            else if (clear && selected < ps2x_controls::ButtonCount)
            {
                ctlMap.b[selected] = ps2x_controls::Binding{};
                ps2x_controls::save(ctlMap);
            }
            else if (back || (accept && selected == kCtlBack))
                leave();
        }
        else if (page == Achievements || page == StatsPage)
        {
            if (change != 0)
                page = page == Achievements ? StatsPage : Achievements;
            if (back || accept)
                leave();
        }
        else if (page == RestorePage)
        {
            if (accept && selected < count - 1)
            {
                if (restoreArmed == selected)
                {
                    restoreNote = restoreBackup(backups[selected]);
                    restoreArmed = -1;
                    load(s); // a restored launcher.cfg takes effect at once
                    ctlMap = ps2x_controls::load();
                    loadAchievements(achWhen, achWins);
                    stats = loadStats();
                    backups = listBackups();
                    selected = std::min(selected, static_cast<int>(backups.size()));
                }
                else
                {
                    restoreArmed = selected;
                    restoreNote.clear();
                }
            }
            else if (back || accept)
                leave();
        }
        else
        {
            const Item cur = kItems[page][selected];
            if (isAction(cur) && cur != OpenFolder)
                change = 0;
            else if (accept && !clicked && change == 0 && cur != OpenFolder)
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
                case HdTex: s.texhd ^= 1; break;
                case HdMovies: s.moviehd ^= 1; break;
                case Smooth: s.movie60 ^= 1; break;
                case MusicVol: s.musicvol = std::max(0, std::min(100, s.musicvol + 10 * change)); break;
                case SfxVol: s.sfxvol = std::max(0, std::min(100, s.sfxvol + 10 * change)); break;
                case SfxFilter: s.sfxgauss ^= 1; break;
                case KeyboardRow: s.keyboardplayer = 3 - s.keyboardplayer; break;
                case Prompts: s.prompts = (s.prompts + change + 3) % 3; break;
                case Rumble: s.vibration = std::max(0, std::min(3, s.vibration + change)); break;
                case SkipIntro: s.skipintro ^= 1; break;
                case FocusPause: s.focuspause ^= 1; break;
                case HideCursor: s.hidecursor ^= 1; break;
                case Fps: s.fps ^= 1; break;
                case AchToasts: s.achtoasts ^= 1; break;
                case RecordingRow: s.recording ^= 1; break;
                case Unlock: s.unlock ^= 1; break;
                case OpenFolder: folderPick = (folderPick + change + 3) % 3; break;
                case UpdateCheckRow: s.updatecheck ^= 1; break;
                case Backdrop: s.backdrop ^= 1; break;
                case Capture: s.capture ^= 1; break;
                case Perf: s.perf ^= 1; break;
                default: break;
                }
                save(s);
            }
            if (accept)
                switch (cur)
                {
                case Play:
                    if (selfTest || setupBusy)
                        break;
                    if (ready)
                        playAt = t;
                    else if (!needDisc)
#if defined(_WIN32)
                    {
                        // the Windows package carries the game program; nothing to fetch, so only say what is wrong
                        std::lock_guard<std::mutex> g(setup.lock);
                        setup.note = "ps2EntryRunner.exe is missing";
                    }
#else
                        startInstall(setup, ""); // disc is here, the game program is not
#endif
                    else if (!foundDisc.empty())
                        startInstall(setup, foundDisc);
                    else
                        startChooser(setup);
                    break;
                case GoPicture: open(Picture, 0); break;
                case GoSound: open(Sound, 0); break;
                case GoControls: open(ControlsPage, 0); break;
                case GoGame: open(Game, 0); break;
                case GoRecord:
                    loadAchievements(achWhen, achWins);
                    stats = loadStats();
                    open(Achievements, 0);
                    break;
                case GoExtras: open(Extras, 0); break;
                case Quit: quit = true; break;
                case MapButtons: ctlMap = ps2x_controls::load(); open(Mapping, 0); break;
                case RestoreRow: backups = listBackups(); open(RestorePage, 0); break;
                case OpenFolder:
                    if (!selfTest)
                        openFolder(dir, kFolderSubs[folderPick]);
                    break;
                case Handheld: applyHandheld(s); save(s); handheldDone = true; break;
                case Report:
                {
                    const std::string zip = makeProblemReport();
                    reportNote = zip.empty() ? "Could not write the zip" : "Saved " + zip;
                    if (!zip.empty() && !selfTest)
                        OpenURL("https://github.com/mechplaysgames/Def-Jam-Vendetta-Remix-Public/issues/new/choose");
                    break;
                }
                case Back: leave(); break;
                default: break;
                }
            else if (back)
            {
                if (page == Home)
                    quit = true;
                else
                    leave();
            }
        }
        // ---- drawing ----
        pageIn = std::min(1.0f, pageIn + dt * 5.0f);
        const float slide = selfTest ? 0.0f : (1.0f - pageIn) * (1.0f - pageIn) * -26.0f;
        const float playing = frozen ? static_cast<float>((t - playAt) / kPlaySeconds) : 0.0f; // 0 to 1 after Play
        const float blaze = std::min(1.0f, playing * 1.5f), shown = frozen ? 1.0f - std::max(0.0f, playing - 0.72f) / 0.28f : 1.0f;
        const float menu = frozen ? std::max(0.0f, 1.0f - playing * 4.0f) : 1.0f; // the menu goes, the ring stays
        BeginDrawing();
        BeginMode2D(uiCam);
        const bool wide = !list;
        const bool useCover = hasCover && s.backdrop == 1;
        if (scene.ok && !useCover)
        {
            arena::Mood m; // every page has its own light
            if (page == Home) m = {0.85f, 1.0f, 0.85f, 1.0f, 0.80f, 0.40f};
            else if (page == Picture) m = {0.8f, 1.15f, 0.45f, 1.0f, 0.93f, 0.62f};
            else if (page == Sound) m = {0.5f, 0.55f, 1.35f, 0.7f, 0.93f, 0.62f};
            else if (page == ControlsPage) m = {1.0f, 0.9f, 0.6f, 1.0f, 0.93f, 0.62f};
            else if (page == Game) m = {0.7f, 1.0f, 1.0f, 1.0f, 0.93f, 0.62f};
            else if (page == Extras) m = {1.7f, 0.55f, 0.45f, 0.8f, 0.93f, 0.62f};
            else m = {0.35f, 0.3f, 0.4f, 0.5f, 0.6f, 0.4f};
            if (!ready) // no disc yet: only moonlight; the ring's light warms up while the disc is set up
                m.ring *= setupBusy ? 0.35f + 0.15f * (float)std::sin(t * 2.0) : 0.10f, m.red *= setupBusy ? 0.5f : 0.22f, m.house *= 1.25f;
            if (frozen)
                m = {0.8f, 1.35f, 1.5f, 1.3f, 0.0f, 0.3f};
            scene.draw(W, H, m, ready || setupBusy ? unlocked() * scene.lampCount() / kAchCount : 0, blaze, shown, t, dt);
        }
        else
        {
            if (useCover)
                coverBackdrop(cover, W, H, t);
            else
                plainBackdrop(W, H, t);
            DrawRectangleGradientV(0, (int)H - 110, (int)W, 110, Color{0, 0, 0, 0}, Color{0, 0, 0, 220});
            if (frozen)
                DrawRectangle(0, 0, (int)W, (int)H, Color{0, 0, 0, (unsigned char)(255 * (1.0f - shown))});
        }
        if (list && menu > 0.0f) // a calm ground for the text
        {
            const int solid = page == Home ? 180 : 600, fade = page == Home ? 330 : 190;
            const Color dark = ui::alpha(ui::kNight, (page == Home ? 0.55f : 0.72f) * menu);
            DrawRectangle(0, 0, solid, (int)H, dark);
            DrawRectangleGradientH(solid, 0, fade, (int)H, dark, Color{dark.r, dark.g, dark.b, 0});
        }
        if (wide && menu > 0.0f)
            DrawRectangleRec(Rectangle{0.0f, 0.0f, W, H}, ui::alpha(ui::kNight, 0.84f * menu));

        // the red bar glides to the chosen line
        const auto barTo = [&](const Rectangle &r, float w)
        {
            const float k = slabY < 0.0f || selfTest ? 1.0f : arena::glideStep(dt, 22.0f);
            slabY = slabY < 0.0f ? r.y : slabY + (r.y - slabY) * k;
            slabW = k == 1.0f ? w : slabW + (w - slabW) * k;
        };
        const char *okKey = padLast ? "A" : "Enter", *backKey = padLast ? "B" : "Esc";

        if (page == Home && menu > 0.0f)
        {
            // the title, sprayed on: a dark edge first, then the letters
            const auto spray = [&](const char *word, float x, float y, float size, float turn, Color c)
            {
                const Font &f = tag.at(size);
                for (int i = 0; i < 12; ++i)
                    DrawTextPro(f, word, Vector2{x + 4.0f * std::cos(i * PI / 6.0f) + 2.0f, y + 4.0f * std::sin(i * PI / 6.0f) + 3.0f}, Vector2{0, 0}, turn, size, 0.0f, ui::alpha(Color{8, 5, 6, 255}, menu));
                DrawTextPro(f, word, Vector2{x, y}, Vector2{0, 0}, turn, size, 0.0f, ui::alpha(c, menu));
            };
            ui::say(head, "DEF JAM", rowX + 4.0f + slide, 46.0f, 46.0f, ui::alpha(ui::kInk, menu), 1.5f);
            spray("VENDETTA", rowX - 6.0f + slide, 99.0f, 112.0f, -3.0f, Color{226, 28, 34, 255});
            const float rx = rowX + 10.0f + slide;
            ui::say(head, "REMIX", rx, 198.0f, 30.0f, ui::alpha(ui::kInk, menu), 2.0f);
            ui::say(bold, kSubtitle, rx + ui::width(head, "REMIX", 30.0f, 2.0f) + 14.0f, 208.0f, 12.0f, ui::alpha(ui::kMuted, menu), 1.6f);

            static const char *kNames[] = {"PLAY", "PICTURE", "SOUND", "CONTROLS", "GAME", "RECORD", "EXTRAS", "QUIT"};
            std::string play = "PLAY";
            if (!ready)
                play = setupBusy ? "SETTING UP" : !needDisc ? "GET THE GAME" : !foundDisc.empty() ? "USE THIS DISC" : setup.searching ? "FINDING DISC" : "ADD YOUR DISC";
            const auto name = [&](int i) { return i == 0 ? play : std::string(kNames[i]); };
            const auto size = [&](int i) { return i == 0 ? (ready ? 60.0f : 46.0f) : 34.0f; };
            barTo(rows[selected], ui::width(head, name(selected), size(selected), 1.0f) + 44.0f);
            ui::slab(rowX - 18.0f + slide, slabY, slabW, rows[selected].height, ui::alpha(ui::kRed, menu * (0.92f + 0.08f * (float)std::sin(t * 4.0))));
            for (int i = 0; i < count; ++i)
            {
                const float sz = size(i);
                ui::say(head, name(i), rowX + 6.0f + slide + (i == selected ? 4.0f : 0.0f), rows[i].y + (rows[i].height - sz) / 2.0f, sz,
                        ui::alpha(i == selected ? Color{255, 250, 240, 255} : i == 0 ? ui::kInk : ui::kMuted, menu), 1.0f);
            }
            static const char *kSays[] = {"In the game: F1 or L3+R3 opens the settings, F11 switches full screen, F12 saves a screenshot.",
                                          "Resolution, screen shape, sharpening, and the hi-res pictures and movies.",
                                          "Volume of the music and the sound effects.",
                                          "Your keys and buttons, vibration, button letters, and who plays the keyboard.",
                                          "Skipping the intro, pausing, the FPS counter, pop-ups and unlocking.",
                                          "Your 24 achievements and your stats. Each achievement lights a lamp over the ring.",
                                          "Folders, backups, problem reports, updates and tools.",
                                          "Close the launcher. Your settings are saved."};
            if (ready || selected != 0)
            {
                const std::vector<std::string> lines = ui::wrap(body, kSays[selected], 14.5f, 330.0f);
                for (size_t i = 0; i < lines.size(); ++i)
                    ui::say(body, lines[i], rowX + slide, 639.0f + (i - (lines.size() - 1.0f) * 0.5f) * 18.0f, 14.5f, ui::alpha(ui::kMuted, menu));
            }

            if (!ready) // the disc: what was found, how far it is, or what went wrong
            {
                std::string title, line1, line2;
                Color c = ui::kInk;
                if (setupBusy)
                {
                    title = "SETTING UP YOUR DISC";
                    line1 = setupNote.empty() ? "Working..." : setupNote;
                    line2 = "This takes a few minutes. Details go to install.log.";
                }
                else if (setup.failed)
                {
                    title = "SETUP STOPPED";
                    line1 = setupNote;
                    line2 = std::string("See install.log in the game folder. Press ") + okKey + " to try again.";
                    c = ui::kBad;
                }
                else if (!needDisc)
                {
                    title = "THE GAME PROGRAM IS MISSING";
                    line1 = setupNote.empty() ? "Your disc is ready." : setupNote;
#if defined(_WIN32)
                    line2 = "Download the Windows package again: ps2EntryRunner.exe belongs next to DefJamLauncher.exe.";
#else
                    line2 = std::string("Press ") + okKey + " to download it, or build it if this system needs that.";
#endif
                }
                else if (!foundDisc.empty())
                {
                    title = "FOUND YOUR DISC";
                    line1 = foundDisc;
                    line2 = std::string("Press ") + okKey + " to use this file or O to pick another one, or drag an " + kDiscTypes + " file onto this window.";
                }
                else
                {
                    title = setup.searching ? "LOOKING FOR YOUR DISC" : "NO DISC FILE FOUND";
                    line1 = !setupNote.empty() ? setupNote : setup.searching ? "Searching this computer for your Def Jam Vendetta disc file..."
                                                                             : "You need your own copy of the game (USA, SLUS-20639).";
                    line2 = std::string("Drag your ") + kDiscTypes + " file onto this window, or press " + okKey + " to choose it.";
                }
                const Rectangle card{468.0f, 262.0f, 560.0f, 168.0f};
                DrawRectangleRounded(card, 0.05f, 6, ui::alpha(ui::kNight, 0.90f));
                DrawRectangleRec(Rectangle{card.x, card.y + 14.0f, 4.0f, card.height - 28.0f}, setup.failed ? ui::kBad : ui::kGold);
                ui::say(head, title, card.x + 26.0f, card.y + 16.0f, 30.0f, ui::kInk, 0.8f);
                const float tw = card.width - 52.0f;
                std::vector<std::string> l1 = ui::wrap(body, line1, 15.0f, tw);
                for (std::string &l : l1) // one long word, such as a path: keep its end, the file name
                    while (l.size() > 12 && ui::width(body, l, 15.0f) > tw)
                        l = "..." + l.substr(l.compare(0, 3, "...") == 0 ? 6 : 3);
                float y = card.y + 58.0f;
                for (size_t i = 0; i < l1.size() && i < 2; ++i, y += 21.0f)
                    ui::say(body, l1[i], card.x + 26.0f, y, 15.0f, c);
                y += 6.0f;
                if (setupBusy) // a bar that runs while it works; the disc's own steps are in the line above
                {
                    ui::slab(card.x + 26.0f, card.y + 118.0f, tw - 6.0f, 6.0f, ui::kTrack);
                    const float p = std::fmod((float)t * 0.35f, 1.0f), a = std::max(0.0f, p * 1.3f - 0.3f), b = std::min(1.0f, p * 1.3f);
                    ui::slab(card.x + 26.0f + a * (tw - 6.0f), card.y + 118.0f, (b - a) * (tw - 6.0f), 6.0f, ui::kGold);
                    y = card.y + 134.0f;
                }
                for (const std::string &l : ui::wrap(body, line2, 14.0f, tw))
                {
                    ui::say(body, l, card.x + 26.0f, y, 14.0f, ui::kGold);
                    y += 19.0f;
                }
            }
        }
        else if (list && page != Home)
        {
            ui::say(head, kPageNames[page], rowX + slide, 92.0f, 62.0f, ui::kInk, 1.0f);
            barTo(rows[selected], rowW + 24.0f);
            const Item chosen = kItems[page][selected];
            ui::slab(rowX - 18.0f + slide, slabY, chosen == Back ? 108.0f : slabW, rows[selected].height, ui::alpha(ui::kRed, 0.92f));
            for (int i = 0; i < count; ++i)
            {
                const Item item = kItems[page][i];
                const Rectangle &r = rows[i];
                const bool on = i == selected;
                enum { Text, Meter, Toggle, Levels, Segments, Arrow } kind = Text;
                int number = 0;
                std::string label, value;
                const auto files = [](bool use, int n, const char *what) { return use ? (n > 0 ? "On  \xC2\xB7  " + std::to_string(n) + " " + what : std::string("On  \xC2\xB7  none made yet")) : std::string("Off"); };
                switch (item)
                {
                case Resolution: label = "Resolution"; value = s.renderer == 0 ? scaleName(s.scale) : "PS2 original (software)"; break;
                case Display: label = "Display"; value = s.fullscreen ? "Full screen" : "Window"; break;
                case Aspect: label = "Screen shape"; value = ps2x_aspect::kShapes[s.aspect].name; break;
                case Sharpen: label = "Sharpening"; kind = Levels; number = s.sharp; value = kSharpNames[s.sharp]; break;
                case Renderer: label = "Renderer"; value = s.renderer ? "Software" : "GPU"; break;
                case HdTex: label = "Hi-res images"; value = files(s.texhd, nTex, "files"); break;
                case HdMovies: label = "Hi-res movies"; value = files(s.moviehd, nMovies, "movies"); break;
                case Smooth: label = "60 fps movies"; value = files(s.movie60, nSmooth, "movies"); break;
                case MusicVol: label = "Music and movies"; kind = Meter; number = s.musicvol; break;
                case SfxVol: label = "Sound effects"; kind = Meter; number = s.sfxvol; break;
                case SfxFilter: label = "Sound effect filter"; value = s.sfxgauss ? "Like the console" : "Standard"; break;
                case MapButtons: label = "Keys and buttons"; kind = Arrow; value = "Change"; break;
                case Prompts:
                    label = "Button letters";
                    value = kPromptNames[s.prompts];
                    if (nPrompts[s.prompts] == 0)
                        value += "  \xC2\xB7  made at first start";
                    break;
                case Rumble: label = "Vibration"; kind = Segments; number = s.vibration; break;
                case KeyboardRow: label = "Keyboard plays"; value = s.keyboardplayer == 2 ? "Player 2" : "Player 1"; break;
                case SkipIntro: label = "Skip intro movies"; kind = Toggle; number = s.skipintro; break;
                case FocusPause: label = "Pause in the background"; kind = Toggle; number = s.focuspause; break;
                case HideCursor: label = "Hide the mouse in full screen"; kind = Toggle; number = s.hidecursor; break;
                case Fps: label = "FPS counter"; kind = Toggle; number = s.fps; break;
                case AchToasts: label = "Achievement pop-ups"; kind = Toggle; number = s.achtoasts; break;
                case RecordingRow: label = "Recording mode"; kind = Toggle; number = s.recording; break;
                case Unlock: label = "Unlock everything"; kind = Toggle; number = s.unlock; break;
                case OpenFolder: label = "Open folder"; value = kFolderNames[folderPick]; break;
                case RestoreRow: label = "Restore a backup"; kind = Arrow; value = backups.empty() ? "None yet" : std::to_string(backups.size()) + " kept"; break;
                case Report: label = "Report a problem"; kind = Arrow; value = reportNote.empty() ? "Makes a zip" : "Done"; break;
                case UpdateCheckRow: label = "Check for updates"; kind = Toggle; number = s.updatecheck; break;
                case Backdrop: label = "Backdrop"; value = s.backdrop ? "Your cover picture" : "The arena"; break;
                case Handheld: label = "Handheld settings"; kind = Arrow; value = handheldDone ? "Applied" : isSteamDeck() ? "For this Steam Deck" : "Steam Deck"; break;
                case Capture: label = "Capture game images"; value = s.capture ? "Next run only" : "Off"; break;
                case Perf: label = "Speed log"; kind = Toggle; number = s.perf; break;
                default: label = "BACK"; break;
                }
                if (item == Back)
                {
                    ui::say(head, label, rowX + 6.0f + slide, r.y + 6.0f, 26.0f, on ? Color{255, 250, 240, 255} : ui::kMuted, 0.8f);
                    continue;
                }
                if (!on)
                    DrawRectangleRec(Rectangle{rowX + slide, r.y + r.height + 1.0f, rowW, 1.0f}, Color{255, 240, 225, 26});
                const Color ink = on ? Color{255, 250, 240, 255} : ui::kInk, soft = on ? Color{255, 236, 214, 255} : ui::kMuted;
                ui::say(on ? bold : body, label, rowX + 6.0f + slide, r.y + 10.5f, 18.0f, ink);
                const float right = valueRight + slide, cy = r.y + r.height / 2.0f;
                switch (kind)
                {
                case Meter:
                    ui::meter(meterX + slide, cy - 5.0f, meterW, number, on ? ui::kInk : ui::kGold);
                    ui::sayRight(body, std::to_string(number) + "%", right, r.y + 11.5f, 16.0f, soft);
                    break;
                case Toggle:
                    if (on && number) // red on the red bar would not be seen
                        DrawRectangleRounded(Rectangle{right - 42.0f, cy - 12.0f, 44.0f, 24.0f}, 1.0f, 10, Color{90, 6, 10, 255});
                    ui::toggle(right - 40.0f, cy - 10.0f, number != 0);
                    ui::sayRight(body, number ? "On" : "Off", right - 52.0f, r.y + 11.5f, 16.0f, soft);
                    break;
                case Segments:
                {
                    static const char *kLevelNames[] = {"Off", "Low", "Med", "Full"};
                    for (int k = 0; k < 4; ++k)
                    {
                        const float x = right - (4 - k) * 58.0f;
                        if (k == number)
                            ui::slab(x, cy - 13.0f, 52.0f, 26.0f, ui::kInk);
                        const float w = ui::width(body, kLevelNames[k], 15.0f);
                        ui::say(body, kLevelNames[k], x + 29.0f - w / 2.0f, cy - 7.5f, 15.0f, k == number ? ui::kNight : soft);
                    }
                    break;
                }
                case Levels:
                    for (int k = 0; k < 4; ++k)
                        ui::slab(right - (4 - k) * 26.0f - (on ? 18.0f : 0.0f), cy - 5.0f, 21.0f, 10.0f, k < number ? (on ? ui::kInk : ui::kGold) : ui::kTrack);
                    ui::sayRight(body, value, right - 114.0f - (on ? 18.0f : 0.0f), r.y + 11.5f, 16.0f, soft);
                    if (on)
                    {
                        ui::sayRight(bold, "\xE2\x80\xBA", right, r.y + 7.0f, 22.0f, ink);
                        ui::sayRight(bold, "\xE2\x80\xB9", right - 124.0f - ui::width(body, value, 16.0f) - 18.0f, r.y + 7.0f, 22.0f, ink);
                    }
                    break;
                case Arrow:
                    ui::sayRight(body, value, right - 16.0f, r.y + 11.5f, 16.0f, soft);
                    ui::sayRight(bold, "\xE2\x80\xBA", right, r.y + 7.0f, 22.0f, soft);
                    break;
                case Text:
                    ui::sayRight(body, value, right - (on ? 16.0f : 0.0f), r.y + 11.5f, 16.0f, soft);
                    if (on)
                    {
                        ui::sayRight(bold, "\xE2\x80\xBA", right, r.y + 7.0f, 22.0f, ink);
                        ui::sayRight(bold, "\xE2\x80\xB9", right - 26.0f - ui::width(body, value, 16.0f), r.y + 7.0f, 22.0f, ink);
                    }
                    break;
                }
            }
            std::string help;
            switch (chosen)
            {
            case Resolution: help = "How sharp the game is drawn. The top steps need a strong graphics card; on Grimeyville use \"4K + smoother edges\"."; break;
            case Display: help = "Full screen or a window. F11 switches while you play."; break;
            case Aspect: help = "Wider shapes show more of the arena. Pick the one that matches your screen. 4:3 is the original picture."; break;
            case Sharpen: help = "Crisper crowd, floor and clothing textures when the game is drawn larger than the PS2 did."; break;
            case Renderer: help = "GPU draws on your graphics card and allows the higher resolutions. Software is the fallback."; break;
            case HdTex: help = "Sharper menu text, icons and fighter textures from textures_hd/. Off shows the original ones."; break;
            case HdMovies: help = "Plays the re-made 2560 x 1792 movies from movies_hd/. Off plays the movies on the disc."; break;
            case Smooth: help = "Plays the 60 fps versions where they exist. Off plays the re-made movies at 30 fps."; break;
            case MusicVol: help = "Volume of the music and the movies. Also in the in-game settings (F1), where it changes at once."; break;
            case SfxVol: help = "Volume of the fighting, crowd and menu sounds. Also in the in-game settings (F1)."; break;
            case SfxFilter: help = "Blends sound effects the way the PS2's sound chip did. Music and movie sound are not affected."; break;
            case MapButtons: help = "Choose the key and the controller button for each PS2 button."; break;
            case Prompts: help = "Shows Xbox or Switch button letters in the game's menus instead of the PlayStation symbols."; break;
            case Rumble: help = "How hard your controller shakes when the game would shake a DualShock 2."; break;
            case KeyboardRow:
                help = s.keyboardplayer == 2 ? "Player 1 uses the controller, player 2 the keyboard. Without a controller the keyboard is player 1."
                                             : "The keyboard plays player 1, together with the first controller. Choose Player 2 to share the game with one controller.";
                break;
            case SkipIntro: help = "Starts at the title screen: the EA logo and the intro movie are skipped."; break;
            case FocusPause: help = "Pauses the game and its sound while another window is in front (alt-tab), and carries on when you come back."; break;
            case HideCursor: help = "No mouse pointer over the game in full screen. Moving the mouse shows it for 2 seconds."; break;
            case Fps: help = "Shows frames per second in the top-left corner while you play."; break;
            case AchToasts: help = "The gold pop-up in the game when you unlock an achievement. They are still earned when this is off."; break;
            case RecordingRow: help = "For videos and streams: no FPS counter, pop-ups, notes or mouse over the game. Achievements still count."; break;
            case Unlock: help = "Every fighter, stage and gallery picture is unlocked. A user record saved while this is on keeps them."; break;
            case OpenFolder: help = "Opens the folder in your file manager. Left / right: the game folder, screenshots (F12) or your saves."; break;
            case RestoreRow: help = "Put back an earlier copy of your saves or settings. The game keeps the last 5 of each."; break;
            case Report:
                help = reportNote.empty() ? "Zips the game's logs, your settings and a description of your PC (no game files), then opens the bug report page."
                                          : reportNote + ". Attach it to your report; no game files are in it.";
                break;
            case UpdateCheckRow: help = "When the launcher opens, asks GitHub whether a newer version is out and offers its download page. Nothing is installed by itself."; break;
            case Backdrop:
                help = hasCover ? "The arena, with your cover picture as the poster beside the ring, or your cover picture over the whole window."
                                : "Put a cover picture in launcher_art/ as cover.png or cover.jpg: it hangs beside the ring as the poster, or fills the window.";
                break;
            case Handheld: help = "Steam Deck and other small screens: 720p detail, full screen, 16:9, medium sharpening, Xbox button letters."; break;
            case Capture: help = "Saves every image the game draws to textures_dump/ for upscaling. Slower. Switches itself off after one run."; break;
            case Perf: help = "Writes speed measurements to run.log once a second."; break;
            default: help = "Back to the main page."; break;
            }
            float y = 618.0f;
            for (const std::string &l : ui::wrap(body, help, 15.0f, rowW))
            {
                ui::say(body, l, rowX + slide, y, 15.0f, chosen == Report && !reportNote.empty() ? ui::kGood : ui::kMuted);
                y += 20.0f;
            }
        }
        else if (page == Mapping)
        {
            ui::say(head, "KEYS AND BUTTONS", wideX, 48.0f, 50.0f, ui::kInk, 1.0f);
            const float colKeys = wideX + 300.0f, colPad = wideX + 720.0f;
            ui::say(bold, "PS2 BUTTON", wideX + 14.0f, mapY0 - 24.0f, 12.0f, ui::kDim, 1.6f);
            ui::say(bold, "KEYBOARD", colKeys, mapY0 - 24.0f, 12.0f, ui::kDim, 1.6f);
            ui::say(bold, "CONTROLLER", colPad, mapY0 - 24.0f, 12.0f, ui::kDim, 1.6f);
            barTo(rows[selected], wideW);
            ui::slab(wideX, slabY, wideW - 6.0f, mapH - 2.0f, ui::alpha(waiting ? Color{150, 90, 12, 255} : ui::kRed, 0.92f));
            for (int i = 0; i < kCtlRows; ++i)
            {
                const bool on = i == selected;
                const float y = rows[i].y + 4.5f;
                const Color ink = on ? Color{255, 250, 240, 255} : ui::kInk, soft = on ? ink : ui::kMuted;
                if (i >= ps2x_controls::ButtonCount)
                {
                    ui::say(head, i == kCtlReset ? "RESET TO DEFAULTS" : "BACK", wideX + 14.0f, y - 2.0f, 21.0f, on ? ink : ui::kMuted, 0.6f);
                    continue;
                }
                const ps2x_controls::Binding &b = ctlMap.b[i];
                ui::say(on ? bold : body, ps2x_controls::kButtonLabel[i], wideX + 14.0f, y, 16.0f, ink);
                if (on && waiting)
                    ui::say(bold, "Press a key or controller button...  (" + std::to_string(5 - (int)(t - waitStart)) + ")", colKeys, y, 16.0f, ink);
                else
                {
                    ui::say(body, ps2x_controls::keysText(b), colKeys, y, 16.0f, soft);
                    ui::say(body, ps2x_controls::padText(b), colPad, y, 16.0f, soft);
                }
            }
            const std::string help = padLast ? "A: change, then press the new key or button. Y: clear. Saved to controls.cfg; also in the in-game settings."
                                             : "Enter: change, then press the new key or button. Delete: clear. Saved to controls.cfg; also in the in-game settings (F1).";
            ui::sayRight(body, help, wideX + wideW, 646.0f, 14.0f, ui::kDim);
        }
        else if (page == Achievements || page == StatsPage)
        {
            const bool ach = page == Achievements;
            const char *kTabs[2] = {"ACHIEVEMENTS", "STATS"};
            for (int k = 0; k < 2; ++k)
            {
                const bool on = (k == 0) == ach;
                if (on)
                    ui::slab(tabs[k].x, tabs[k].y, tabs[k].width - 10.0f, tabs[k].height, ui::kRed);
                else if (CheckCollisionPointRec(mouse, tabs[k]) && !padLast)
                    ui::slab(tabs[k].x, tabs[k].y, tabs[k].width - 10.0f, tabs[k].height, ui::kTrack);
                const float w = ui::width(head, kTabs[k], 32.0f, 0.8f);
                ui::say(head, kTabs[k], tabs[k].x + tabs[k].width / 2.0f - w / 2.0f, tabs[k].y + 5.0f, 32.0f, on ? Color{255, 250, 240, 255} : ui::kMuted, 0.8f);
            }
            ui::say(head, "YOUR RECORD", wideX, 40.0f, 44.0f, ui::kInk, 1.0f);
            const int got = unlocked();
            if (ach)
            {
                ui::sayRight(body, std::to_string(got) + " of " + std::to_string(kAchCount) + " unlocked, and as many lamps lit over the ring", wideX + wideW, 110.0f, 15.0f, ui::kGold);
                // three columns of cards: a lamp that is lit once you have it, the name, what to do, and when you did
                const int perCol = (kAchCount + 2) / 3;
                const float colW = 354.0f, cardH = 54.0f, y0 = 154.0f;
                for (int i = 0; i < kAchCount; ++i)
                {
                    const float x = wideX + (i / perCol) * (colW + 13.0f), y = y0 + (i % perCol) * (cardH + 5.0f);
                    const bool have = achWhen[i] != 0;
                    DrawRectangleRounded(Rectangle{x, y, colW, cardH}, 0.12f, 6, have ? Color{62, 40, 14, 235} : ui::kCard);
                    const Vector2 lamp{x + 20.0f, y + 18.0f};
                    if (have)
                        DrawCircleGradient((int)lamp.x, (int)lamp.y, 15.0f, Color{255, 190, 84, 150}, Color{255, 170, 60, 0});
                    DrawCircleV(lamp, 6.0f, have ? Color{255, 226, 160, 255} : Color{62, 52, 52, 255});
                    ui::say(bold, kAchievements[i].name, x + 38.0f, y + 9.0f, 14.0f, have ? Color{255, 222, 150, 255} : ui::kMuted);
                    std::string when;
                    if (have && achWhen[i] > 1)
                    {
                        char buf[32];
                        const std::time_t tt = static_cast<std::time_t>(achWhen[i]);
                        std::strftime(buf, sizeof(buf), "%b %d %Y", std::localtime(&tt));
                        when = buf;
                    }
                    else if (have)
                        when = "Unlocked";
                    ui::sayRight(body, when, x + colW - 12.0f, y + 10.5f, 11.5f, ui::kGold);
                    const std::vector<std::string> what = ui::wrap(body, kAchievements[i].desc, 12.0f, colW - 48.0f);
                    for (size_t k = 0; k < what.size() && k < 2; ++k)
                        ui::say(body, what[k], x + 38.0f, y + (what.size() > 1 ? 24.5f + k * 13.5f : 29.0f), 12.0f, have ? ui::kInk : ui::kDim);
                }
            }
            else
            {
                // left: the record; right: wins with each fighter
                const int fights = stats.wins + stats.losses;
                char timeText[32];
                std::snprintf(timeText, sizeof(timeText), "%lldh %02lldm", stats.secs / 3600, (stats.secs / 60) % 60);
                const std::pair<const char *, std::string> lines[] = {
                    {"Fights won", std::to_string(stats.wins)}, {"Fights lost", std::to_string(stats.losses)},
                    {"Win rate", std::to_string(fights ? (stats.wins * 100 + fights / 2) / fights : 0) + "%"},
                    {"Winning streak now", std::to_string(stats.streak)}, {"Best winning streak", std::to_string(stats.best)},
                    {"Wins by pin", std::to_string(stats.pins)}, {"Wins by knockout", std::to_string(stats.kos)},
                    {"Wins by submission", std::to_string(stats.subs)}, {"Blazin' moves landed", std::to_string(stats.blazin)}, {"Time fought", timeText}};
                float y = 178.0f;
                for (const auto &l : lines)
                {
                    ui::say(body, l.first, wideX + 6.0f, y + 6.0f, 17.0f, ui::kMuted);
                    ui::sayRight(head, l.second, wideX + 440.0f, y + 1.0f, 28.0f, ui::kInk, 0.6f);
                    DrawRectangleRec(Rectangle{wideX, y + 36.0f, 446.0f, 1.0f}, Color{255, 240, 225, 26});
                    y += 43.0f;
                }
                const float fx = wideX + 520.0f;
                ui::say(bold, "WINS WITH EACH FIGHTER", fx, 160.0f, 12.0f, ui::kDim, 1.6f);
                if (stats.winsWith.empty())
                    ui::say(body, "None yet. Win a fight and it shows here.", fx, 188.0f, 16.0f, ui::kMuted);
                const int topN = std::min<int>(static_cast<int>(stats.winsWith.size()), 12), most = topN ? std::max(1, stats.winsWith[0].first) : 1;
                for (int i = 0; i < topN; ++i)
                {
                    const float ry = 186.0f + i * 35.0f;
                    const auto &w = stats.winsWith[i];
                    ui::say(body, fighterName(w.second), fx, ry + 2.0f, 16.0f, ui::kInk);
                    ui::slab(fx + 160.0f, ry + 4.0f, std::max(4.0f, 330.0f * w.first / most), 15.0f, i == 0 ? ui::kRed : Color{128, 40, 40, 255});
                    ui::sayRight(bold, std::to_string(w.first), wideX + wideW, ry + 2.0f, 16.0f, ui::kInk);
                }
            }
            ui::slab(rows[0].x, rows[0].y, 84.0f, 30.0f, CheckCollisionPointRec(mouse, rows[0]) && !padLast ? ui::kRed : ui::kTrack);
            ui::say(head, "BACK", rows[0].x + 22.0f, rows[0].y + 3.0f, 24.0f, ui::kInk, 0.6f);
            ui::sayRight(body, "Counted from player 1's side. Fights with the health or momentum cheats on do not count.", wideX + wideW, 646.0f, 13.0f, ui::kDim);
        }
        else if (page == RestorePage)
        {
            ui::say(head, "RESTORE A BACKUP", wideX, 48.0f, 50.0f, ui::kInk, 1.0f);
            ui::say(body, backups.empty() ? "No backups yet. The game makes one at every start when your saves or settings have changed."
                                          : "Saves are your memory cards. Settings are launcher.cfg, controls.cfg and achievements.cfg.",
                    wideX + 2.0f, 116.0f, 15.0f, ui::kMuted);
            if (!restoreNote.empty())
                ui::say(body, restoreNote, wideX + 2.0f, 140.0f, 15.0f, restoreNote.compare(0, 8, "Restored") == 0 ? ui::kGood : ui::kBad);
            barTo(rows[selected], wideW);
            ui::slab(wideX, slabY, selected == count - 1 ? 100.0f : wideW - 8.0f, bakH - 3.0f, ui::alpha(restoreArmed >= 0 ? Color{150, 90, 12, 255} : ui::kRed, 0.92f));
            for (int i = 0; i < count; ++i)
            {
                const bool on = i == selected;
                const Color ink = on ? Color{255, 250, 240, 255} : ui::kInk;
                if (i == count - 1)
                {
                    ui::say(head, "BACK", wideX + 14.0f, rows[i].y + 4.0f, 25.0f, on ? ink : ui::kMuted, 0.6f);
                    continue;
                }
                ui::say(on ? bold : body, backups[i].label, wideX + 14.0f, rows[i].y + 7.0f, 17.0f, ink);
                if (on)
                    ui::sayRight(bold, std::string(okKey) + (restoreArmed == i ? " again to restore" : ": restore"), wideX + wideW - 20.0f, rows[i].y + 7.5f, 16.0f, ink);
            }
            ui::sayRight(body, "What is there now is kept as a new backup first, so a restore can be undone.", wideX + wideW, 646.0f, 14.0f, ui::kDim);
        }

        // a newer release: a bar at the top; a click or U opens its page
        {
            std::string tagName, url;
            {
                std::lock_guard<std::mutex> g(updates.lock);
                tagName = updates.tag;
                url = updates.url;
            }
            if (!tagName.empty() && list && !frozen)
            {
                const Rectangle bar{W - 480.0f, 22.0f, 452.0f, 38.0f};
                const bool hover = CheckCollisionPointRec(mouse, bar);
                ui::slab(bar.x, bar.y, bar.width - 8.0f, bar.height, hover ? Color{255, 214, 130, 255} : ui::kGold);
                ui::say(head, "NEW VERSION " + tagName, bar.x + 22.0f, bar.y + 6.0f, 25.0f, ui::kNight, 0.5f);
                ui::sayRight(body, "Click or press U to download", bar.x + bar.width - 24.0f, bar.y + 12.0f, 14.0f, Color{60, 34, 8, 255});
                if (!selfTest && ((hover && click) || IsKeyPressed(KEY_U)))
                    OpenURL(url.c_str());
            }
        }

        // the status line: disc, controller, lamps, version, and the keys
        if (menu > 0.0f)
        {
            const float y = ui::kFootY, size = 14.0f;
            float x = rowX;
            DrawCircleV(Vector2{x + 4.0f, y + 8.0f}, 4.5f, ui::alpha(ready ? ui::kGood : setupBusy ? ui::kWarn : ui::kBad, menu));
            x += 16.0f;
            const auto part = [&](const std::string &text, Color c)
            {
                ui::say(body, text, x, y, size, ui::alpha(c, menu));
                x += ui::width(body, text, size) + 26.0f;
            };
            part(ready ? "Disc ready" : setupBusy ? "Setting up" : "Disc not set up", ui::kMuted);
            std::string pad = "No controller";
            int pads = 0;
            for (int p = 0; p < 4; ++p)
                if (IsGamepadAvailable(p) && glfwJoystickIsGamepad(p) && ++pads == 1)
                {
                    const char *name = glfwGetJoystickName(p);
                    pad = name && name[0] ? name : "Controller connected";
                }
            if (pads > 1)
                pad = std::to_string(pads) + " controllers";
            if (pad.size() > 44)
                pad = pad.substr(0, 42) + "...";
            part(pad, ui::kMuted);
            part(std::to_string(unlocked()) + " of " + std::to_string(kAchCount) + " achievements", ui::kMuted);
            part(DJV_VERSION, ui::kDim);

            struct Hint { const char *key, *what; };
            std::vector<Hint> hints;
            if (page == Achievements || page == StatsPage)
                hints = {{"\xE2\x86\x90\xE2\x86\x92", "switch"}, {backKey, "back"}};
            else if (list && page != Home)
                hints = {{"\xE2\x86\x90\xE2\x86\x92", "change"}, {backKey, "back"}};
            else
                hints = {{okKey, "select"}, {backKey, page == Home ? "quit" : "back"}};
            float hx = W - 40.0f;
            for (auto h = hints.rbegin(); h != hints.rend(); ++h)
            {
                hx -= ui::width(body, h->what, size);
                ui::say(body, h->what, hx, y, size, ui::alpha(ui::kMuted, menu));
                hx -= 8.0f + ui::width(bold, h->key, size - 2.0f) + 12.0f;
                if (menu > 0.5f)
                    ui::keycap(bold, h->key, hx, y - 2.0f, size - 2.0f);
                hx -= 22.0f;
            }
        }
        EndMode2D();
        EndDrawing();

        if (playing >= 1.0f)
            start = true;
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
