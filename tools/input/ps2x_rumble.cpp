// Controller rumble for the game's DualShock 2 motors (tools/input/ps2x_rumble.cpp, copied into the runtime by
// tools/scripts/rumble_patch.py).
//
// The game drives the pad's two motors with scePadSetActDirect: a small one that is on or off and a large one
// with a strength of 0-255. Pad.cpp passes those values here for the first pad, and they go to the first
// controller: on Linux through the kernel's force-feedback interface (/dev/input/event*, FF_RUMBLE), on Windows
// through XInput. Small motor -> the controller's weak (high-frequency) motor at full strength, large motor ->
// its strong motor. No extra library: both are part of the system.
// Strength: PS2X_RUMBLE=0 off, 1 low, 2 medium, 3 full (the default); ps2xRumbleSetLevel() changes it while
// running (settings panel). ps2xRumbleEnable / ps2xRumbleEnabled are the on/off view of the same setting.
//
// The motors must never be left running. On Linux each command lasts kHoldSeconds and ps2xRumbleTick (called
// from scePadRead every frame) renews it, so the motors stop by themselves when the game stops reading the pad
// or closes. "Stop" is sent again every 0.1 s for 0.6 s, because a pad on a wireless dongle can miss a single
// one and keep buzzing. Both systems also stop the motors at a normal exit.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>

#if defined(__linux__)
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace
{
    std::atomic<int> g_level{-1}; // 0-3; -1: not read from PS2X_RUMBLE yet
    std::mutex g_lock;
    bool traceOn()
    {
        static const bool on = [] { const char *v = std::getenv("PS2X_RUMBLE_TRACE"); return v && v[0] == '1'; }();
        return on;
    }
    uint8_t g_small = 0, g_large = 0; // what the controller is doing now
    double g_lastPlay = 0.0;           // when the running command was last sent
    double g_stopUntil = 0.0;          // keep repeating "stop" until then: a wireless pad can miss one
    constexpr double kHoldSeconds = 0.3;
    void stopAtExit();

    int level()
    {
        int e = g_level.load(std::memory_order_relaxed);
        if (e < 0)
        {
            const char *v = std::getenv("PS2X_RUMBLE");
            e = (v && v[0] >= '0' && v[0] <= '3' && v[1] == 0) ? v[0] - '0' : 3;
            g_level.store(e, std::memory_order_relaxed);
        }
        return e;
    }
    bool enabled() { return level() != 0; }

    // Motor strengths for the controller: the game's values scaled by the strength setting.
    uint16_t strongOf(uint8_t large)
    {
        static const unsigned kPct[4] = {0, 35, 65, 100};
        return static_cast<uint16_t>(large * 257u * kPct[level()] / 100u);
    }
    uint16_t weakOf(uint8_t small)
    {
        static const unsigned kPct[4] = {0, 35, 65, 100};
        return static_cast<uint16_t>(small ? 0xFFFFu * kPct[level()] / 100u : 0u);
    }

#if defined(__linux__)
    int g_fd = -1;
    int g_effect = -1;
    double g_nextScan = 0.0;
    std::string g_name;

    bool hasRumble(int fd)
    {
        unsigned long ff[(FF_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = {};
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff)), ff) < 0)
            return false;
        const size_t bits = 8 * sizeof(unsigned long);
        return (ff[FF_RUMBLE / bits] >> (FF_RUMBLE % bits)) & 1ul;
    }

    // The event device of the controller in use: the rumble-capable device whose name matches the controller
    // GLFW reports, else the first rumble-capable one.
    void openDevice(const char *wanted, double now)
    {
        if (g_fd >= 0 || now < g_nextScan)
            return;
        g_nextScan = now + 5.0; // do not rescan /dev/input every frame when there is nothing to find
        DIR *d = opendir("/dev/input");
        if (!d)
            return;
        int best = -1;
        bool bestMatch = false;
        std::string bestName;
        while (const dirent *e = readdir(d))
        {
            if (std::strncmp(e->d_name, "event", 5) != 0)
                continue;
            const std::string path = std::string("/dev/input/") + e->d_name;
            const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
            if (fd < 0)
            {
                if (traceOn())
                {
                    const int err = errno;
                    char name[256] = "";
                    const int ro = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
                    if (ro >= 0)
                    {
                        ioctl(ro, EVIOCGNAME(sizeof(name)), name);
                        close(ro);
                    }
                    std::fprintf(stderr, "[rumble] %s \"%s\": cannot open for writing (%s)\n", e->d_name, name, std::strerror(err));
                }
                continue;
            }
            char name[256] = "";
            ioctl(fd, EVIOCGNAME(sizeof(name)), name);
            if (traceOn())
                std::fprintf(stderr, "[rumble] %s \"%s\": rumble %s\n", e->d_name, name, hasRumble(fd) ? "yes" : "no");
            const bool match = wanted && wanted[0] && std::strstr(name, wanted) != nullptr;
            if (hasRumble(fd) && (best < 0 || (match && !bestMatch)))
            {
                if (best >= 0)
                    close(best);
                best = fd;
                bestMatch = match;
                bestName = name;
            }
            else
                close(fd);
        }
        closedir(d);
        if (best >= 0)
        {
            g_fd = best;
            g_effect = -1;
            g_name = bestName;
            std::fprintf(stderr, "[rumble] using \"%s\"\n", g_name.c_str());
            static bool registered = false;
            if (!registered)
                registered = std::atexit(stopAtExit) == 0;
        }
    }

    bool hasDevice() { return g_fd >= 0; }

    void apply(uint8_t small, uint8_t large)
    {
        if (g_fd < 0)
            return;
        ff_effect fx{};
        fx.type = FF_RUMBLE;
        fx.id = static_cast<int16_t>(g_effect);
        fx.u.rumble.strong_magnitude = strongOf(large);
        fx.u.rumble.weak_magnitude = weakOf(small);
        fx.replay.length = static_cast<uint16_t>((small || large) ? kHoldSeconds * 1000 : 50); // renewed by ps2xRumbleTick
        if (ioctl(g_fd, EVIOCSFF, &fx) < 0)
        {
            std::fprintf(stderr, "[rumble] \"%s\" stopped answering; looking again\n", g_name.c_str());
            close(g_fd);
            g_fd = -1;
            return;
        }
        g_effect = fx.id;
        input_event ev{};
        ev.type = EV_FF;
        ev.code = static_cast<uint16_t>(g_effect);
        // Always "play": a stop is a short silent effect. The kernel only sends the pad a "motors off" packet when
        // an effect starts or ends, so a plain stop for an effect it thinks is already stopped would send nothing.
        ev.value = 1;
        if (write(g_fd, &ev, sizeof(ev)) < 0)
        {
            close(g_fd);
            g_fd = -1;
        }
    }
#elif defined(_WIN32)
    struct XInputVibration
    {
        WORD left, right;
    };
    using XInputSetStateFn = DWORD(WINAPI *)(DWORD, XInputVibration *);
    using XInputGetStateFn = DWORD(WINAPI *)(DWORD, void *);
    XInputSetStateFn g_set = nullptr;
    XInputGetStateFn g_get = nullptr;
    int g_user = -1;
    double g_nextScan = 0.0;

    void openDevice(const char *, double now)
    {
        if (!g_set)
        {
            static bool tried = false;
            if (tried)
                return;
            tried = true;
            HMODULE m = LoadLibraryA("xinput1_4.dll");
            if (!m)
                m = LoadLibraryA("xinput9_1_0.dll");
            if (!m)
                return;
            g_set = reinterpret_cast<XInputSetStateFn>(GetProcAddress(m, "XInputSetState"));
            g_get = reinterpret_cast<XInputGetStateFn>(GetProcAddress(m, "XInputGetState"));
        }
        if (g_user >= 0 || !g_get || now < g_nextScan)
            return;
        g_nextScan = now + 5.0;
        unsigned char state[16];
        for (DWORD i = 0; i < 4; ++i)
            if (g_get(i, state) == 0)
            {
                g_user = static_cast<int>(i);
                std::fprintf(stderr, "[rumble] using XInput controller %d\n", g_user);
                static bool registered = false;
                if (!registered)
                    registered = std::atexit(stopAtExit) == 0;
                return;
            }
    }

    bool hasDevice() { return g_user >= 0; }

    void apply(uint8_t small, uint8_t large)
    {
        if (g_user < 0 || !g_set)
            return;
        XInputVibration v{strongOf(large), weakOf(small)};
        if (g_set(static_cast<DWORD>(g_user), &v) != 0)
            g_user = -1; // unplugged
    }
#else
    void openDevice(const char *, double) {}
    bool hasDevice() { return false; }
    void apply(uint8_t, uint8_t) {}
#endif

    void stopAtExit()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        g_small = g_large = 0;
        apply(0, 0);
    }
}

// Motor values for the first pad. `controllerName`: the name GLFW gives the controller in use (may be null).
// `now`: seconds, for rate-limiting device searches.
void ps2xRumbleSet(uint8_t small, uint8_t large, const char *controllerName, double now)
{
    if (!enabled())
        small = large = 0;
    std::lock_guard<std::mutex> lock(g_lock);
    if (small || large)
        openDevice(controllerName, now);
    if (small == g_small && large == g_large)
        return;
    g_small = small;
    g_large = large;
    if (traceOn())
        std::fprintf(stderr, "[rumble] %.2f small=%u large=%u device=%s\n", now, small, large, hasDevice() ? "yes" : "none");
    apply(small, large);
    g_lastPlay = now;
    if (!small && !large)
        g_stopUntil = now + 0.6;
}

// Called every frame the game reads the first pad: renews a running motor command before it runs out.
// PS2X_RUMBLE_TEST=1: from the first pad read, buzz three times (1 s full strength, 1 s off) to check a controller.
void ps2xRumbleTick(double now)
{
    static const bool test = [] { const char *v = std::getenv("PS2X_RUMBLE_TEST"); return v && v[0] == '1'; }();
    if (test)
    {
        static double start = -1.0;
        if (start < 0.0)
        {
            start = now;
            std::fprintf(stderr, "[rumble] test: three 1-second buzzes\n");
        }
        const double t = now - start;
        if (t < 6.5)
        {
            const bool on = t < 6.0 && static_cast<int>(t) % 2 == 0;
            ps2xRumbleSet(0, on ? 255 : 0, nullptr, now);
        }
    }
    std::lock_guard<std::mutex> lock(g_lock);
    const bool running = g_small || g_large;
    if ((running || now < g_stopUntil) && now - g_lastPlay >= 0.1)
    {
        apply(g_small, g_large); // renews a running command, or repeats "stop"
        g_lastPlay = now;
    }
}

void ps2xRumbleSetLevel(int lvl)
{
    lvl = lvl < 0 ? 0 : (lvl > 3 ? 3 : lvl);
    g_level.store(lvl, std::memory_order_relaxed);
    if (lvl == 0)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (g_small || g_large)
        {
            g_small = g_large = 0;
            apply(0, 0);
        }
    }
}

int ps2xRumbleLevel() { return level(); }
void ps2xRumbleEnable(bool on) { ps2xRumbleSetLevel(on ? 3 : 0); }
bool ps2xRumbleEnabled() { return enabled(); }
