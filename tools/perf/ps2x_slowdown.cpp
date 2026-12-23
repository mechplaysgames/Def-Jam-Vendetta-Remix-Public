// Slowdown notes (slowdowns.log): when a fight drops frames, the game writes down the stage, the time, how many
// pictures it made and what it was waiting for, so a slowdown nobody can reproduce still leaves a trace.
// PS2X_SLOWDOWN_LOG=0 switches it off. Copied into the runtime as src/lib/ps2_slowdown.cpp.
//
// Two places feed it: the GS thread reports every picture (ps2xSlowPicture), and the window's loop calls ps2xSlowTick
// once a frame, which looks at each second of a fight. Everything slow (the file, the driver's own readings) happens
// on a thread of its own, and the graphics card is only asked when there is something to write down.

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

extern std::atomic<uint64_t> g_ps2xGsWaitNanos; // gs_cpu_backend.cpp: the game's thread waiting for the GS thread
extern std::atomic<uint64_t> g_ps2xVu1Nanos;    // ps2_runtime.cpp: geometry (VU1) work on the game's thread
std::atomic<uint64_t> g_ps2xCardWaitNanos{0};   // gs_gpu_renderer.cpp: the GS thread waiting for the graphics card
std::atomic<uint64_t> g_ps2xImageLoadNanos{0};  // gs_gpu_renderer.cpp: the GS thread reading hi-res pictures from the disk
std::atomic<int> g_ps2xStage{-1};               // Pad.cpp: the stage of the fight

namespace
{
    // of 60: this many or fewer new pictures in a second is a slowdown (PS2X_SLOWDOWN_BELOW, for tests on slow computers)
    const int kSlowPictures = [] { const char *v = std::getenv("PS2X_SLOWDOWN_BELOW"); return v && v[0] != '\0' ? std::atoi(v) : 54; }();
    constexpr double kLongGapMs = 100.0;     // or one picture that stays this long
    constexpr int kLinesPerFight = 40;       // slow seconds written down per fight
    constexpr uintmax_t kMaxFile = 200 * 1024; // the older half goes when the file gets bigger than this
    const char *const kFile = "slowdowns.log";

    std::atomic<uint32_t> g_vsyncs{0};    // pictures the GS thread was asked to show (60 a second at full speed)
    std::atomic<uint32_t> g_pictures{0};  // those that were new
    std::atomic<uint32_t> g_longestGapUs{0};

    struct Second
    {
        bool fightOver = false; // no numbers, just the end of the fight
        bool slow = false;
        bool hud = true; // the health bars were on screen
        std::time_t when = 0;
        int stage = -1, matchType = 0, fighters = 2, blazin = 0, intoFight = 0;
        int width = 0, height = 0;
        int pictures = 0, vsyncs = 0, windowFrames = 0;                  // per second
        double gapMs = 0.0, windowGapMs = 0.0;                           // the longest of each
        double cardWaitMs = 0.0, rendererWaitMs = 0.0, geometryMs = 0.0, imageLoadMs = 0.0; // per second
        std::string machine;                                            // the card and the processor (the writer fills it in)
    };

    // ---- the processor: how busy the whole computer is, and how much of that is the game -----------------------
    struct CpuTimes
    {
        double busy = 0.0, total = 0.0, own = 0.0; // seconds, summed over all cores
        bool ok = false;
    };

    CpuTimes readCpu()
    {
        CpuTimes c;
#if defined(_WIN32)
        FILETIME idle, kernel, user, made, ended, ownKernel, ownUser;
        const auto secs = [](const FILETIME &f)
        { return static_cast<double>((static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime) / 1e7; };
        if (GetSystemTimes(&idle, &kernel, &user) && GetProcessTimes(GetCurrentProcess(), &made, &ended, &ownKernel, &ownUser))
        {
            c.total = secs(kernel) + secs(user); // the kernel time includes the idle time
            c.busy = c.total - secs(idle);
            c.own = secs(ownKernel) + secs(ownUser);
            c.ok = true;
        }
#else
        const double tick = static_cast<double>(sysconf(_SC_CLK_TCK));
        std::ifstream all("/proc/stat"), own("/proc/self/stat");
        std::string word, text((std::istreambuf_iterator<char>(own)), std::istreambuf_iterator<char>());
        all >> word;
        double v[8] = {}; // user, nice, system, idle, iowait, irq, softirq, steal
        for (double &x : v)
            all >> x;
        const size_t close = text.rfind(')');
        if (all && close != std::string::npos && close + 2 < text.size())
        {
            for (double x : v)
                c.total += x / tick;
            c.busy = c.total - (v[3] + v[4]) / tick;
            std::istringstream rest(text.substr(close + 2));
            for (int i = 3; i <= 15 && rest >> word; ++i)
                if (i >= 14)
                    c.own += std::strtod(word.c_str(), nullptr) / tick;
            c.ok = true;
        }
#endif
        return c;
    }

    // ---- the graphics card, as its driver reports it: NVIDIA's management library, or Linux's file for AMD ------
    class Card
    {
    public:
        // "" when the driver says nothing
        std::string read()
        {
            if (!m_tried)
            {
                m_tried = true;
                open();
            }
            return m_devices.empty() ? readSysfs() : readNvidia();
        }

    private:
        using Device = void *;
        struct Rates
        {
            unsigned gpu = 0, memory = 0;
        };
        struct ProcessSample
        {
            unsigned pid;
            unsigned long long time;
            unsigned gpu, memory, encoder, decoder;
        };

        void *symbol(const char *name)
        {
#if defined(_WIN32)
            return reinterpret_cast<void *>(GetProcAddress(static_cast<HMODULE>(m_library), name));
#else
            return dlsym(m_library, name);
#endif
        }

        void open()
        {
#if defined(_WIN32)
            m_library = LoadLibraryExA("nvml.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
#else
            m_library = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
            if (!m_library)
                return;
            const auto init = reinterpret_cast<int (*)()>(symbol("nvmlInit_v2"));
            const auto count = reinterpret_cast<int (*)(unsigned *)>(symbol("nvmlDeviceGetCount_v2"));
            const auto handle = reinterpret_cast<int (*)(unsigned, Device *)>(symbol("nvmlDeviceGetHandleByIndex_v2"));
            m_rates = reinterpret_cast<int (*)(Device, Rates *)>(symbol("nvmlDeviceGetUtilizationRates"));
            m_decoder = reinterpret_cast<int (*)(Device, unsigned *, unsigned *)>(symbol("nvmlDeviceGetDecoderUtilization"));
            m_encoder = reinterpret_cast<int (*)(Device, unsigned *, unsigned *)>(symbol("nvmlDeviceGetEncoderUtilization"));
            m_clock = reinterpret_cast<int (*)(Device, int, unsigned *)>(symbol("nvmlDeviceGetClockInfo"));
            m_heat = reinterpret_cast<int (*)(Device, int, unsigned *)>(symbol("nvmlDeviceGetTemperature"));
            m_limits = reinterpret_cast<int (*)(Device, unsigned long long *)>(symbol("nvmlDeviceGetCurrentClocksThrottleReasons"));
            m_processes = reinterpret_cast<int (*)(Device, ProcessSample *, unsigned *, unsigned long long)>(symbol("nvmlDeviceGetProcessUtilization"));
            unsigned n = 0;
            if (!init || !count || !handle || !m_rates || init() != 0 || count(&n) != 0)
                return;
            for (unsigned i = 0; i < n; ++i)
            {
                Device d = nullptr;
                if (handle(i, &d) == 0)
                    m_devices.push_back(d);
            }
        }

        std::string readNvidia()
        {
            // with several cards, the busiest one
            Device card = nullptr;
            Rates best;
            for (Device d : m_devices)
            {
                Rates r;
                if (m_rates(d, &r) == 0 && (!card || r.gpu > best.gpu))
                {
                    card = d;
                    best = r;
                }
            }
            if (!card)
                return {};
            std::string s = "graphics card " + std::to_string(best.gpu) + "% busy";
            unsigned v = 0, period = 0;
            if (m_processes)
            {
                // how much of that is other programs (their names are not written down)
                ProcessSample samples[128];
                unsigned n = 128;
                const unsigned long long since = static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::microseconds>(
                                                     std::chrono::system_clock::now().time_since_epoch()).count()) - 1500000ull;
                if (m_processes(card, samples, &n, since) == 0)
                {
#if defined(_WIN32)
                    const unsigned self = GetCurrentProcessId();
#else
                    const unsigned self = static_cast<unsigned>(getpid());
#endif
                    unsigned own = 0, others = 0;
                    bool seen = false;
                    for (unsigned i = 0; i < std::min(n, 128u); ++i)
                    {
                        if (samples[i].gpu > 100u)
                            continue;
                        if (samples[i].pid == self)
                        {
                            own = std::max(own, samples[i].gpu);
                            seen = true;
                        }
                        else
                            others += samples[i].gpu;
                    }
                    if (seen)
                        s += " (the game " + std::to_string(own) + "%, other programs " + std::to_string(others) + "%)";
                }
            }
            if (m_clock && m_clock(card, 0, &v) == 0)
                s += ", " + std::to_string(v) + " MHz";
            if (m_heat && m_heat(card, 0, &v) == 0)
                s += ", " + std::to_string(v) + " C";
            unsigned long long limits = 0;
            if (m_limits && m_limits(card, &limits) == 0)
            {
                if (limits & (0x20ull | 0x40ull))
                    s += ", slowed down by heat";
                if (limits & (0x04ull | 0x80ull))
                    s += ", at its power limit";
            }
            if (m_decoder && m_decoder(card, &v, &period) == 0)
                s += ", playing video " + std::to_string(v) + "%";
            if (m_encoder && m_encoder(card, &v, &period) == 0)
                s += ", recording video " + std::to_string(v) + "%";
            return s;
        }

        static std::string readSysfs()
        {
            int best = -1;
#if defined(__linux__)
            for (int i = 0; i < 8; ++i)
            {
                std::ifstream f("/sys/class/drm/card" + std::to_string(i) + "/device/gpu_busy_percent");
                int v = -1;
                if (f >> v)
                    best = std::max(best, v);
            }
#endif
            return best < 0 ? std::string() : "graphics card " + std::to_string(best) + "% busy";
        }

        bool m_tried = false;
        void *m_library = nullptr;
        std::vector<Device> m_devices;
        int (*m_rates)(Device, Rates *) = nullptr;
        int (*m_decoder)(Device, unsigned *, unsigned *) = nullptr;
        int (*m_encoder)(Device, unsigned *, unsigned *) = nullptr;
        int (*m_clock)(Device, int, unsigned *) = nullptr;
        int (*m_heat)(Device, int, unsigned *) = nullptr;
        int (*m_limits)(Device, unsigned long long *) = nullptr;
        int (*m_processes)(Device, ProcessSample *, unsigned *, unsigned long long) = nullptr;
    };

    // ---- the thread that writes ---------------------------------------------------------------------------------
    std::string format(const char *fmt, ...)
#if defined(__GNUC__)
        __attribute__((format(printf, 1, 2)))
#endif
        ;
    std::string format(const char *fmt, ...)
    {
        char buf[512];
        va_list args;
        va_start(args, fmt);
        std::vsnprintf(buf, sizeof(buf), fmt, args);
        va_end(args);
        return buf;
    }

    std::string stageName(int stage)
    {
        // the game's own numbers, read at each stage of the stage select
        static const char *const kNames[] = {"The Bounty Club", "The Junkyard", "The Warehouse", "Grimeyville", "The Dragon House", "Da Bridge",
                                             "Club Luda", "The Face Club", "The Face Club After Hours", "Sanctuary", "Def Jam", "Def Jam Vendetta"};
        if (stage >= 0 && stage < static_cast<int>(sizeof(kNames) / sizeof(kNames[0])))
            return kNames[stage];
        return "stage " + std::to_string(stage);
    }

    const char *env(const char *name, const char *otherwise)
    {
        const char *v = std::getenv(name);
        return v && v[0] != '\0' ? v : otherwise;
    }

    class Writer
    {
    public:
        void add(const Second &s)
        {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_queue.size() >= 120u)
                    return; // the disk is stuck: lose notes, not memory
                m_queue.push_back(s);
                if (!m_started)
                {
                    m_started = true;
                    std::thread([this] { run(); }).detach();
                }
            }
            m_wake.notify_one();
        }

    private:
        void run()
        {
            shorten();
            for (;;)
            {
                Second s;
                {
                    std::unique_lock<std::mutex> lock(m_mutex);
                    m_wake.wait(lock, [this] { return !m_queue.empty(); });
                    s = m_queue.front();
                    m_queue.pop_front();
                }
                note(s);
            }
        }

        static void shorten()
        {
            std::error_code ec;
            const uintmax_t size = std::filesystem::file_size(kFile, ec);
            if (ec || size <= kMaxFile)
                return;
            std::ifstream in(kFile, std::ios::binary);
            in.seekg(static_cast<std::streamoff>(size - kMaxFile / 2));
            std::string rest((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            in.close();
            const size_t next = rest.find("\n\n"); // notes are separated by an empty line
            std::ofstream(kFile, std::ios::binary | std::ios::trunc) << (next == std::string::npos ? std::string() : rest.substr(next + 2));
        }

        // "processor 31% busy (the game 12%)", over the time since the last call
        std::string processor()
        {
            const CpuTimes now = readCpu();
            std::string s;
            if (now.ok && m_cpu.ok && now.total > m_cpu.total)
            {
                const double span = now.total - m_cpu.total;
                s = format("processor %.0f%% busy (the game %.0f%%)", 100.0 * (now.busy - m_cpu.busy) / span, 100.0 * (now.own - m_cpu.own) / span);
            }
            m_cpu = now;
            return s;
        }

        static std::string cause(const Second &s, const Second &normal)
        {
            // each compared with this fight's good seconds: some waiting and work is part of every frame (geometry takes
            // about 0.3 s of every second at full speed)
            const double card = s.cardWaitMs - normal.cardWaitMs, drawing = s.rendererWaitMs - normal.rendererWaitMs;
            const double geometry = s.geometryMs - (normal.geometryMs > 0.0 ? normal.geometryMs : 400.0);
            if (s.imageLoadMs >= 30.0 && s.imageLoadMs >= 0.5 * std::max({card, drawing, geometry})) // the drawing thread reads them
                return format("a hi-res picture was read from the disk (%.0f ms)", s.imageLoadMs);
            if (card >= 50.0 && card >= geometry)
                return format("the graphics card was behind (the game waited %.0f ms for it)", s.cardWaitMs);
            if (drawing >= 50.0 && drawing >= geometry)
                return format("the game's drawing thread was behind (waited %.0f ms for it)", s.rendererWaitMs);
            if (geometry >= 50.0)
                return format("the processor was behind with the game's geometry (%.0f ms of work)", s.geometryMs);
            if (s.pictures <= kSlowPictures || s.gapMs >= kLongGapMs)
                return s.vsyncs < 57 ? "the game's main thread was behind (processor)" : "the game itself skipped pictures";
            return "the pictures were ready, but the window showed them late";
        }

        void note(Second s)
        {
            if (s.fightOver)
            {
                m_held.clear();
                m_lines = 0;
                m_normalSeconds = 0;
                m_normal = Second{};
                m_cpu = CpuTimes{};
                return;
            }
            // the driver is asked at a slow second, and once a fight at a good one to compare with
            s.machine = processor();
            if (s.slow ? m_lines < kLinesPerFight : m_normalSeconds == 0)
                s.machine = join(m_card.read(), s.machine);
            // Seconds wait for two more of the same fight: the game also stops while it leaves one (a win, a quit), a
            // moment before it says so, and that is no slowdown. Close-ups without the health bars wait for those too.
            m_held.push_back(s);
            if (m_held.size() > 60u)
                m_held.pop_front();
            while (s.hud && m_held.size() > 2u)
            {
                write(m_held.front());
                m_held.pop_front();
            }
        }

        void write(const Second &s)
        {
            if (!s.slow)
            {
                const double k = 1.0 / ++m_normalSeconds;
                m_normal.cardWaitMs += (s.cardWaitMs - m_normal.cardWaitMs) * k;
                m_normal.rendererWaitMs += (s.rendererWaitMs - m_normal.rendererWaitMs) * k;
                m_normal.geometryMs += (s.geometryMs - m_normal.geometryMs) * k;
                if (m_normalSeconds == 1)
                    m_normal.machine = s.machine;
                return;
            }
            if (m_lines >= kLinesPerFight)
                return;
            FILE *f = std::fopen(kFile, "a");
            if (!f)
                return;
            char date[32], clock[16];
            const std::tm *tm = std::localtime(&s.when);
            std::strftime(date, sizeof(date), "%Y-%m-%d %H:%M:%S", tm);
            std::strftime(clock, sizeof(clock), "%H:%M:%S", tm);
            if (m_lines == 0)
            {
                std::fprintf(f, "%s%s  %s, %s, %d fighters, %d s into the fight\n", needsGap() ? "\n" : "", date, stageName(s.stage).c_str(),
                             s.matchType == 2 ? "Story" : "Battle", s.fighters, s.intoFight);
                std::fprintf(f, "  settings: resolution %sx, sharpening %s, HD pictures %s, window %d x %d\n", env("PS2X_GPU_SCALE", "?"),
                             env("PS2X_GPU_TEXSHARP", "off"), std::strcmp(env("PS2X_TEX_HD", "1"), "0") == 0 ? "off" : "on", s.width, s.height);
                if (m_normalSeconds > 0)
                    std::fprintf(f, "  before it: %d good seconds, waits per second: card %.0f ms, drawing %.0f ms, geometry work %.0f ms%s%s\n",
                                 m_normalSeconds, m_normal.cardWaitMs, m_normal.rendererWaitMs, m_normal.geometryMs,
                                 m_normal.machine.empty() ? "" : "; ", m_normal.machine.c_str());
            }
            std::fprintf(f, "  %s  %d of 60 pictures, longest wait for one %.0f ms: %s\n", clock, s.pictures, s.gapMs, cause(s, m_normal).c_str());
            std::fprintf(f, "            waits: card %.0f ms, drawing %.0f ms, geometry work %.0f ms, reading pictures %.0f ms; vsyncs %d, window %d (longest %.0f ms)%s\n",
                         s.cardWaitMs, s.rendererWaitMs, s.geometryMs, s.imageLoadMs, s.vsyncs, s.windowFrames, s.windowGapMs, s.blazin == 2 ? "; Blazin' on" : "");
            if (!s.machine.empty())
                std::fprintf(f, "            %s\n", s.machine.c_str());
            if (++m_lines == kLinesPerFight)
                std::fprintf(f, "  (no more notes for this fight)\n");
            std::fclose(f);
        }

        static bool needsGap()
        {
            std::error_code ec;
            return std::filesystem::file_size(kFile, ec) > 0 && !ec;
        }

        static std::string join(const std::string &a, const std::string &b)
        {
            return a.empty() || b.empty() ? a + b : a + "; " + b;
        }

        std::mutex m_mutex;
        std::condition_variable m_wake;
        std::deque<Second> m_queue;
        bool m_started = false;
        // the writing thread's own
        Card m_card;
        CpuTimes m_cpu;
        Second m_normal; // the average of this fight's good seconds
        int m_normalSeconds = 0;
        std::deque<Second> m_held;
        int m_lines = 0;
    };

    Writer &writer()
    {
        static Writer *w = new Writer; // never destroyed: its thread may still be in it when the game closes
        return *w;
    }
}

// GS thread, for every vsync that is shown; `fresh` when the game has finished a new picture since the last one
void ps2xSlowPicture(bool fresh)
{
    static auto s_last = std::chrono::steady_clock::now();
    g_vsyncs.fetch_add(1u, std::memory_order_relaxed);
    if (!fresh)
        return;
    const auto now = std::chrono::steady_clock::now();
    const uint32_t us = static_cast<uint32_t>(std::min<int64_t>(std::chrono::duration_cast<std::chrono::microseconds>(now - s_last).count(), 60000000));
    s_last = now;
    g_pictures.fetch_add(1u, std::memory_order_relaxed);
    uint32_t seen = g_longestGapUs.load(std::memory_order_relaxed);
    while (us > seen && !g_longestGapUs.compare_exchange_weak(seen, us, std::memory_order_relaxed))
    {
    }
}

// The window's loop, once a frame. `fighting`: the fight is on (after the first hit, before the result) and nothing is
// paused; `inFight`: still the same fight, though maybe paused; `hud`: the health bars are on screen. fight[]: match type, fighters, player 1's Blazin' state.
void ps2xSlowTick(double t, bool inFight, bool fighting, bool hud, double fightSeconds, const int fight[3], int width, int height)
{
    static const bool s_on = std::strcmp(env("PS2X_SLOWDOWN_LOG", "1"), "0") != 0;
    if (!s_on)
        return;
    struct Counters
    {
        uint32_t vsyncs, pictures;
        uint64_t card, renderer, geometry, images;
    };
    const auto read = []
    {
        return Counters{g_vsyncs.load(std::memory_order_relaxed), g_pictures.load(std::memory_order_relaxed),
                        g_ps2xCardWaitNanos.load(std::memory_order_relaxed), g_ps2xGsWaitNanos.load(std::memory_order_relaxed),
                        g_ps2xVu1Nanos.load(std::memory_order_relaxed), g_ps2xImageLoadNanos.load(std::memory_order_relaxed)};
    };
    static double s_since = -1.0, s_last = -1.0, s_quietUntil = 0.0, s_windowGap = 0.0;
    static int s_frames = 0;
    static bool s_open = false; // the writer has had seconds of this fight
    static Counters s_from{};
    if (!inFight && s_open)
    {
        s_open = false;
        Second over;
        over.fightOver = true;
        writer().add(over);
    }
    if (!fighting)
    {
        s_since = -1.0;
        s_quietUntil = t + 2.0; // coming back from a pause or the settings is not a slowdown
        return;
    }
    if (t < s_quietUntil)
        return;
    if (s_since < 0.0)
    {
        s_since = s_last = t;
        s_frames = 0;
        s_windowGap = 0.0;
        s_from = read();
        g_longestGapUs.store(0u, std::memory_order_relaxed);
        return;
    }
    ++s_frames;
    s_windowGap = std::max(s_windowGap, t - s_last);
    s_last = t;
    const double span = t - s_since;
    if (span < 1.0)
        return;
    const Counters now = read();
    const auto rate = [span](double n) { return static_cast<int>(n / span + 0.5); };
    const auto ms = [span](uint64_t ns) { return static_cast<double>(ns) / 1e6 / span; };
    Second s;
    s.when = std::time(nullptr);
    s.stage = g_ps2xStage.load(std::memory_order_relaxed);
    s.matchType = fight[0];
    s.fighters = fight[1];
    s.blazin = fight[2];
    s.intoFight = static_cast<int>(fightSeconds);
    s.width = width;
    s.height = height;
    s.hud = hud;
    s.vsyncs = rate(now.vsyncs - s_from.vsyncs);
    s.pictures = rate(now.pictures - s_from.pictures);
    s.windowFrames = rate(s_frames);
    s.windowGapMs = s_windowGap * 1000.0;
    s.gapMs = g_longestGapUs.exchange(0u, std::memory_order_relaxed) / 1000.0;
    s.cardWaitMs = ms(now.card - s_from.card);
    s.rendererWaitMs = ms(now.renderer - s_from.renderer);
    s.geometryMs = std::max(0.0, ms(now.geometry - s_from.geometry) - s.rendererWaitMs); // most of the waiting is inside it
    s.imageLoadMs = ms(now.images - s_from.images);
    s.slow = s.pictures <= kSlowPictures || s.gapMs >= kLongGapMs || s.windowFrames <= kSlowPictures || s.windowGapMs >= kLongGapMs;
    s_since = t;
    s_frames = 0;
    s_windowGap = 0.0;
    s_from = now;
    if (now.vsyncs == 0u)
        return; // the software renderer, which does not report its pictures
    s_open = true;
    writer().add(s);
}
