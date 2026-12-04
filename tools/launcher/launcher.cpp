// Launcher for the recompiled game: pick display options, then start ps2EntryRunner.
// Original artwork only (drawn with shapes and a system font); no game assets are used.
// Build: tools/launcher/build_launcher.sh (inside the ps2dev distrobox). Run on the host: ./DefJamLauncher
#include "raylib.h"
#include "../input/ps2x_controls.h"
#include <algorithm>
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
        int vibration = 3;  // controller vibration: 0 off, 1 low, 2 medium, 3 full (PS2X_RUMBLE)
        int musicvol = 100; // music and movie sound, percent (PS2X_VOL_MUSIC)
        int sfxvol = 100;   // sound effects, percent (PS2X_VOL_SFX)
        int fps = 0;        // frame-rate counter in the corner (PS2X_FPS_COUNTER)
        int focuspause = 1; // pause while the game window is in the background (PS2X_FOCUS_PAUSE)
        int skipintro = 0;  // skip the EA logo and the intro movie (PS2X_SKIP_INTRO)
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
        if (!haveVibration && oldRumble >= 0)
            s.vibration = oldRumble ? 3 : 0;
        s.vibration = s.vibration < 0 || s.vibration > 3 ? 3 : s.vibration;
        s.musicvol = (s.musicvol < 0 ? 0 : (s.musicvol > 100 ? 100 : s.musicvol)) / 10 * 10;
        s.sfxvol = (s.sfxvol < 0 ? 0 : (s.sfxvol > 100 ? 100 : s.sfxvol)) / 10 * 10;
        s.fps = s.fps ? 1 : 0;
        s.focuspause = s.focuspause ? 1 : 0;
        s.skipintro = s.skipintro ? 1 : 0;
    }

    void save(const Settings &s)
    {
        if (FILE *f = std::fopen("launcher.cfg", "w"))
        {
            std::fprintf(f, "scale=%d\nfullscreen=%d\naspect=%d\nrenderer=%d\nperf=%d\nsharp=%d\n", s.scale, s.fullscreen,
                         s.aspect, s.renderer, s.perf, s.sharp);
            std::fprintf(f, "texhd=%d\nmoviehd=%d\nmovie60=%d\nsfxgauss=%d\nprompts=%d\nunlock=%d\n", s.texhd, s.moviehd, s.movie60, s.sfxgauss, s.prompts, s.unlock);
            std::fprintf(f, "vibration=%d\nmusicvol=%d\nsfxvol=%d\nfps=%d\nfocuspause=%d\nskipintro=%d\n", s.vibration, s.musicvol, s.sfxvol, s.fps, s.focuspause, s.skipintro);
            std::fclose(f);
        }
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
    std::string makeProblemReport()
    {
        char stamp[32];
        const std::time_t now = std::time(nullptr);
        std::strftime(stamp, sizeof(stamp), "%Y-%m-%d_%H-%M-%S", std::localtime(&now));
        const std::string name = std::string("problem_report_") + stamp + ".zip";
        std::vector<std::pair<std::string, std::string>> files;
        files.emplace_back("system.txt", systemDescription());
        for (const char *path : {"run.log", "crash.log", "install.log", "launcher.cfg", "controls.cfg"})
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
        setenv("PS2X_RUMBLE", std::to_string(s.vibration).c_str(), 1);
        setenv("PS2X_VOL_MUSIC", std::to_string(s.musicvol).c_str(), 1);
        setenv("PS2X_VOL_SFX", std::to_string(s.sfxvol).c_str(), 1);
        setenv("PS2X_FPS_COUNTER", s.fps ? "1" : "0", 1);
        setenv("PS2X_FOCUS_PAUSE", s.focuspause ? "1" : "0", 1);
        setenv("PS2X_SKIP_INTRO", s.skipintro ? "1" : "0", 1);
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

    enum Item { Play, Resolution, Display, Aspect, Sharpen, Renderer, Controls, Options, Extras, Quit, HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Handheld, Report,
                Rumble, MusicVol, SfxVol, Fps, FocusPause, SkipIntro, Back };
    static const Item kMainPage[] = {Play, Resolution, Display, Aspect, Sharpen, Renderer, Controls, Options, Extras, Quit};
    static const Item kExtrasPage[] = {HdTex, HdMovies, Smooth, Prompts, SfxFilter, Unlock, Capture, Perf, Handheld, Report, Back};
    static const Item kOptionsPage[] = {Rumble, MusicVol, SfxVol, Fps, FocusPause, SkipIntro, Back};
    const int kMainCount = static_cast<int>(sizeof(kMainPage) / sizeof(kMainPage[0]));
    const int kExtrasCount = static_cast<int>(sizeof(kExtrasPage) / sizeof(kExtrasPage[0]));
    const int kOptionsCount = static_cast<int>(sizeof(kOptionsPage) / sizeof(kOptionsPage[0]));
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
            background(W, H, t);
            DrawRectangle(0, 0, W, H, Color{0, 0, 0, 110});
            const char *title = "CONTROLS";
            text(titleFont, title, 480.0f - textWidth(titleFont, title, 44.0f) / 2.0f, 18.0f, 44.0f, Color{240, 200, 60, 255});
            const float rowX = 110.0f, rowW = 740.0f, rowY0 = 104.0f, rowH = 24.0f;
            const float colKeys = rowX + 190.0f, colPad = rowX + 500.0f;
            text(uiFont, "PS2 BUTTON", rowX + 18.0f, rowY0 - 24.0f, 15.0f, Color{240, 200, 60, 230});
            text(uiFont, "KEYBOARD", colKeys, rowY0 - 24.0f, 15.0f, Color{240, 200, 60, 230});
            text(uiFont, "CONTROLLER", colPad, rowY0 - 24.0f, 15.0f, Color{240, 200, 60, 230});
            for (int i = 0; i < kCtlRows; ++i)
            {
                const float y = rowY0 + i * rowH;
                const bool on = i == ctlSelected;
                const float pulse = on ? 0.5f + 0.5f * std::sin(t * 6.0) : 0.0f;
                if (on)
                    slab(rowX - 10.0f, y - 1.0f, rowW + 20.0f, rowH - 1.0f, 8.0f, Color{(unsigned char)(200 + 40 * pulse), 24, 30, 255}, Color{120, 8, 12, 255});
                else
                    slab(rowX, y, rowW, rowH - 4.0f, 7.0f, Color{0, 0, 0, 150}, Color{0, 0, 0, 200});
                const Color fg = on ? Color{255, 255, 255, 255} : Color{215, 215, 220, 255};
                if (i < ps2x_controls::ButtonCount)
                {
                    const ps2x_controls::Binding &b = ctlMap.b[i];
                    text(uiFont, ps2x_controls::kButtonLabel[i], rowX + 18.0f, y + 3.0f, 16.0f, fg);
                    const Color vc = on ? Color{255, 230, 120, 255} : Color{200, 200, 205, 255};
                    if (on && waiting)
                    {
                        char wait[80];
                        std::snprintf(wait, sizeof(wait), "Press a key or controller button...  (%d)", 5 - (int)(t - waitStart));
                        text(uiFont, wait, colKeys, y + 3.0f, 16.0f, vc);
                    }
                    else
                    {
                        text(uiFont, ps2x_controls::keysText(b).c_str(), colKeys, y + 3.0f, 16.0f, vc);
                        text(uiFont, ps2x_controls::padText(b), colPad, y + 3.0f, 16.0f, vc);
                    }
                }
                else
                    text(uiFont, i == kCtlReset ? "RESET TO DEFAULTS" : "<  BACK", rowX + 18.0f, y + 3.0f, 16.0f, fg);
            }
            const char *help1 = "Enter / Cross: change, then press the new key or button     Delete / Triangle: clear     Esc / Circle: back";
            const char *help2 = "Saved to controls.cfg. Also on the Controls page of the in-game settings panel (F1 or L3+R3).";
            text(uiFont, help1, 480.0f - textWidth(uiFont, help1, 14.0f) / 2.0f, 552.0f, 14.0f, Color{215, 215, 220, 230});
            text(uiFont, help2, 480.0f - textWidth(uiFont, help2, 14.0f) / 2.0f, 574.0f, 14.0f, Color{230, 220, 190, 220});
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
        const auto isAction = [](Item it) { return it == Play || it == Quit || it == Extras || it == Options || it == Back || it == Controls || it == Handheld || it == Report; };

        const float rowX = hasCover ? 548.0f : 150.0f, rowY0 = hasCover ? 176.0f : 228.0f, rowH = std::fmin(40.0f, (540.0f - rowY0) / static_cast<float>(std::max(kMainCount, std::max(kExtrasCount, kOptionsCount)))), rowW = hasCover ? 372.0f : 660.0f;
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
            case Rumble: s.vibration = (s.vibration + change + 4) % 4; break;
            case MusicVol: s.musicvol = std::max(0, std::min(100, s.musicvol + 10 * change)); break;
            case SfxVol: s.sfxvol = std::max(0, std::min(100, s.sfxvol + 10 * change)); break;
            case Fps: s.fps ^= 1; break;
            case FocusPause: s.focuspause ^= 1; break;
            case SkipIntro: s.skipintro ^= 1; break;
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
        if (accept && cur == Controls) { controlsPage = true; ctlSelected = 0; ctlMap = ps2x_controls::load(); back = false; }
        else if (accept && cur == Extras) { extras = true; selected = 0; }
        else if (accept && cur == Options) { options = true; selected = 0; }
        else if (extras && (back || (accept && cur == Back))) { extras = false; selected = 8; handheldDone = false; reportNote.clear(); }
        else if (options && (back || (accept && cur == Back))) { options = false; selected = 7; }
        else if (back) quit = true;
        items = options ? kOptionsPage : (extras ? kExtrasPage : kMainPage);
        const int rows = options ? kOptionsCount : (extras ? kExtrasCount : kMainCount);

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
        const char *sub = kSubtitle;
        text(uiFont, sub, 480.0f - textWidth(uiFont, sub, 20.0f) / 2.0f, 192.0f, 20.0f, Color{240, 200, 60, 255});
        }
        else
        {
            const char *sub = kSubtitle;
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
            case Controls: label = "CONTROLS  >"; break;
            case Extras: label = hasCover ? "EXTRAS  >" : "EXTRAS AND HI-RES  >"; break;
            case Back: label = "<  BACK"; break;
            case Options: label = "OPTIONS  >"; break;
            case Rumble:
            {
                static const char *kLevels[] = {"Off", "Low", "Medium", "Full"};
                label = "VIBRATION";
                std::snprintf(value, sizeof(value), "%s", kLevels[s.vibration]);
                break;
            }
            case MusicVol: label = hasCover ? "MUSIC VOLUME" : "MUSIC AND MOVIES VOLUME"; std::snprintf(value, sizeof(value), "%d%%", s.musicvol); break;
            case SfxVol: label = hasCover ? "EFFECTS VOLUME" : "SOUND EFFECTS VOLUME"; std::snprintf(value, sizeof(value), "%d%%", s.sfxvol); break;
            case Fps: label = "FPS COUNTER"; std::snprintf(value, sizeof(value), "%s", s.fps ? "On" : "Off"); break;
            case FocusPause: label = hasCover ? "BACKGROUND PAUSE" : "PAUSE IN THE BACKGROUND"; std::snprintf(value, sizeof(value), "%s", s.focuspause ? "On" : "Off"); break;
            case SkipIntro: label = hasCover ? "SKIP INTRO" : "SKIP INTRO MOVIES"; std::snprintf(value, sizeof(value), "%s", s.skipintro ? "On" : "Off"); break;
            case Report:
                label = hasCover ? "REPORT PROBLEM" : "REPORT A PROBLEM";
                std::snprintf(value, sizeof(value), "%s", reportNote.empty() ? "Make zip" : (reportNote.size() > 4 && reportNote[0] == 'S' ? "Saved" : "Failed"));
                break;
            case Handheld:
                label = hasCover ? "HANDHELD" : "HANDHELD SETTINGS";
                std::snprintf(value, sizeof(value), "%s", handheldDone ? "Applied" : (isSteamDeck() ? "Steam Deck" : "Apply"));
                break;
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
#if defined(_WIN32)
                line2 = "Download the Windows package again: ps2EntryRunner.exe belongs next to DefJamLauncher.exe";
#else
                line2 = "Enter: download it (or build it if this system needs that)";
#endif
            }
            else if (!foundDisc.empty())
            {
                line1 = "Found: " + foundDisc;
                line2 = std::string("Enter: use this file     O: choose another     or drag an ") + kDiscTypes + " file onto this window";
            }
            else
            {
                line1 = !setupNote.empty() ? setupNote : (setup.searching ? "Looking for your Def Jam Vendetta disc file on this computer..."
                                                                          : "No disc file found on this computer.");
                line2 = std::string("Drag your ") + kDiscTypes + " file onto this window, or press Enter to choose it";
            }
            while (line1.size() > 24 && textWidth(uiFont, line1.c_str(), 16.0f) > 920.0f) // keep the end: the file name
                line1 = "..." + line1.substr(line1.size() > 12 ? 9 : 0);
            text(uiFont, line1.c_str(), 480.0f - textWidth(uiFont, line1.c_str(), 16.0f) / 2.0f, 550.0f, 16.0f, c1);
            text(uiFont, line2.c_str(), 480.0f - textWidth(uiFont, line2.c_str(), 14.0f) / 2.0f, 574.0f, 14.0f, Color{240, 200, 60, 235});
        }
        else if (extras || options)
        {
            const char *help = "";
            std::string helpBuf;
            switch (items[selected])
            {
            case HdTex: help = "Sharper menu text, icons and fighter textures from textures_hd/. Off shows the original ones."; break;
            case HdMovies: help = "Plays the re-made 2560 x 1792 movies from movies_hd/. Off plays the movies on the disc."; break;
            case Smooth: help = "Plays the 60 fps versions where they exist. Off plays the re-made movies at their original 30 fps."; break;
            case Prompts: help = "Shows Xbox or Switch button letters in menus instead of the PlayStation symbols. Matched by button position."; break;
            case SfxFilter: help = "Blends sound effects the way the PS2's sound chip did. Music and movie sound are not affected."; break;
            case Unlock: help = "Every fighter, stage and gallery picture is unlocked. A user record saved while this is on keeps them."; break;
            case Capture: help = "Saves every image the game draws to textures_dump/ for upscaling. Slower. Switches itself off after one run."; break;
            case Rumble: help = "How hard your controller shakes when the game would shake a DualShock 2 (if the game's own vibration option is on)."; break;
            case MusicVol: help = "Volume of the music and the movies. Also in the in-game settings panel (F1), where it changes at once."; break;
            case SfxVol: help = "Volume of the fighting, crowd and menu sounds. Also in the in-game settings panel (F1)."; break;
            case Fps: help = "Shows frames per second in the top-left corner while you play. F12 in the game saves a screenshot."; break;
            case FocusPause: help = "Pauses the game and its sound while another window is in front (alt-tab), and carries on when you come back."; break;
            case SkipIntro: help = "Starts at the title screen: the EA logo and the intro movie are skipped."; break;
            case Report:
                helpBuf = reportNote.empty() ? "Zips the game's logs and settings and a description of your PC (no game files), then opens the bug report page."
                                             : reportNote + "  -  attach it to your report. No game files are in it.";
                help = helpBuf.c_str();
                break;
            case Handheld: help = "Steam Deck and other small screens: 720p detail, fullscreen, 16:9, medium sharpening, Xbox button letters."; break;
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
        const char *keys = ready ? "In game:  F1 or L3+R3 settings   F11 fullscreen   Buttons: see Controls" : "";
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
