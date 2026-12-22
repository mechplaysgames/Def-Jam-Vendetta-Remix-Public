// Controller rumble for the game's DualShock 2 motors (tools/input/ps2x_rumble.cpp, copied into the runtime by
// tools/scripts/rumble_patch.py).
//
// The game drives the pad's two motors with scePadSetActDirect: a small one that is on or off and a large one
// with a strength of 0-255. Pad.cpp passes those values here for each player, and they go to that player's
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
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#elif defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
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
    struct Motors // one player's controller
    {
        uint8_t small = 0, large = 0; // what it is doing now
        double lastPlay = 0.0;        // when the running command was last sent
        double stopUntil = 0.0;       // keep repeating "stop" until then: a wireless pad can miss one
        std::string wanted;           // the joystick name GLFW gives it ("": any)
        int rank = 0;                 // how many like it come before it
        double nextScan = 0.0;
#if defined(__linux__)
        int fd = -1;
        int effect = -1;
        std::string name, path;
#elif defined(_WIN32)
        int user = -1;
#endif
    };
    constexpr int kPlayers = 4;
    Motors g_motors[kPlayers];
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
    bool hasRumble(int fd)
    {
        unsigned long ff[(FF_MAX + 8 * sizeof(unsigned long)) / (8 * sizeof(unsigned long))] = {};
        if (ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ff)), ff) < 0)
            return false;
        const size_t bits = 8 * sizeof(unsigned long);
        return (ff[FF_RUMBLE / bits] >> (FF_RUMBLE % bits)) & 1ul;
    }

    // The player's event device: of the rumble-capable devices with the name GLFW reports, the one `rank` places
    // in (GLFW lists joysticks in the order of their paths, so that tells two pads of one model apart unless they
    // were plugged in again). Player 1 falls back on the first rumble-capable device nobody else is using.
    void openDevice(int player, double now)
    {
        Motors &m = g_motors[player];
        if (m.fd >= 0 || now < m.nextScan)
            return;
        m.nextScan = now + 5.0; // do not rescan /dev/input every frame when there is nothing to find
        DIR *d = opendir("/dev/input");
        if (!d)
            return;
        std::vector<std::string> paths;
        while (const dirent *e = readdir(d))
            if (std::strncmp(e->d_name, "event", 5) == 0)
                paths.push_back(std::string("/dev/input/") + e->d_name);
        closedir(d);
        std::sort(paths.begin(), paths.end());
        struct Found { int fd; std::string name, path; bool match; };
        std::vector<Found> found;
        for (const std::string &path : paths)
        {
            const int fd = open(path.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
            char name[256] = "";
            if (fd < 0)
            {
                if (traceOn())
                {
                    const int err = errno;
                    const int ro = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
                    if (ro >= 0)
                    {
                        ioctl(ro, EVIOCGNAME(sizeof(name)), name);
                        close(ro);
                    }
                    std::fprintf(stderr, "[rumble] %s \"%s\": cannot open for writing (%s)\n", path.c_str(), name, std::strerror(err));
                }
                continue;
            }
            ioctl(fd, EVIOCGNAME(sizeof(name)), name);
            const bool can = hasRumble(fd);
            if (traceOn())
                std::fprintf(stderr, "[rumble] %s \"%s\": rumble %s\n", path.c_str(), name, can ? "yes" : "no");
            if (can)
                found.push_back({fd, name, path, !m.wanted.empty() && m.wanted == name});
            else
                close(fd);
        }
        int best = -1, last = -1, seen = 0;
        for (int i = 0; i < static_cast<int>(found.size()); ++i)
            if (found[i].match)
            {
                last = i;
                if (seen++ == m.rank)
                    best = i;
            }
        if (best < 0)
            best = last;
        const auto taken = [](const std::string &path) {
            return std::any_of(g_motors, g_motors + kPlayers, [&](const Motors &o) { return o.fd >= 0 && o.path == path; });
        };
        for (int i = 0; i < static_cast<int>(found.size()) && best < 0 && player == 0; ++i)
            if (!taken(found[i].path))
                best = i;
        for (int i = 0; i < static_cast<int>(found.size()); ++i)
            if (i != best)
                close(found[i].fd);
        if (best >= 0)
        {
            m.fd = found[best].fd;
            m.effect = -1;
            m.name = found[best].name;
            m.path = found[best].path;
            std::fprintf(stderr, "[rumble] player %d: using \"%s\"\n", player + 1, m.name.c_str());
            static bool registered = false;
            if (!registered)
                registered = std::atexit(stopAtExit) == 0;
        }
    }

    bool hasDevice(const Motors &m) { return m.fd >= 0; }
    void closeDevice(Motors &m)
    {
        if (m.fd >= 0)
            close(m.fd); // the kernel stops and drops its effects
        m.fd = m.effect = -1;
    }

    void apply(Motors &m, uint8_t small, uint8_t large)
    {
        if (m.fd < 0)
            return;
        ff_effect fx{};
        fx.type = FF_RUMBLE;
        fx.id = static_cast<int16_t>(m.effect);
        fx.u.rumble.strong_magnitude = strongOf(large);
        fx.u.rumble.weak_magnitude = weakOf(small);
        fx.replay.length = static_cast<uint16_t>((small || large) ? kHoldSeconds * 1000 : 50); // renewed by ps2xRumbleTick
        if (ioctl(m.fd, EVIOCSFF, &fx) < 0)
        {
            std::fprintf(stderr, "[rumble] \"%s\" stopped answering; looking again\n", m.name.c_str());
            close(m.fd);
            m.fd = -1;
            return;
        }
        m.effect = fx.id;
        input_event ev{};
        ev.type = EV_FF;
        ev.code = static_cast<uint16_t>(m.effect);
        // Always "play": a stop is a short silent effect. The kernel only sends the pad a "motors off" packet when
        // an effect starts or ends, so a plain stop for an effect it thinks is already stopped would send nothing.
        ev.value = 1;
        if (write(m.fd, &ev, sizeof(ev)) < 0)
        {
            close(m.fd);
            m.fd = -1;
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

    // The player's XInput controller: the connected one `rank` places in (GLFW lists them in XInput's order).
    void openDevice(int player, double now)
    {
        Motors &m = g_motors[player];
        if (!g_set)
        {
            static bool tried = false;
            if (tried)
                return;
            tried = true;
            HMODULE dll = LoadLibraryA("xinput1_4.dll");
            if (!dll)
                dll = LoadLibraryA("xinput9_1_0.dll");
            if (!dll)
                return;
            g_set = reinterpret_cast<XInputSetStateFn>(GetProcAddress(dll, "XInputSetState"));
            g_get = reinterpret_cast<XInputGetStateFn>(GetProcAddress(dll, "XInputGetState"));
        }
        if (m.user >= 0 || !g_get || now < m.nextScan)
            return;
        m.nextScan = now + 5.0;
        int seen = 0;
        unsigned char state[16];
        for (DWORD i = 0; i < 4; ++i)
            if (g_get(i, state) == 0 && seen++ == m.rank)
            {
                m.user = static_cast<int>(i);
                std::fprintf(stderr, "[rumble] player %d: using XInput controller %d\n", player + 1, m.user);
                static bool registered = false;
                if (!registered)
                    registered = std::atexit(stopAtExit) == 0;
                return;
            }
    }

    bool hasDevice(const Motors &m) { return m.user >= 0; }
    void closeDevice(Motors &m) { m.user = -1; }

    void apply(Motors &m, uint8_t small, uint8_t large)
    {
        if (m.user < 0 || !g_set)
            return;
        XInputVibration v{strongOf(large), weakOf(small)};
        if (g_set(static_cast<DWORD>(m.user), &v) != 0)
            m.user = -1; // unplugged
    }
#else
    void openDevice(int, double) {}
    bool hasDevice(const Motors &) { return false; }
    void closeDevice(Motors &) {}
    void apply(Motors &, uint8_t, uint8_t) {}
#endif

    void stopAtExit()
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (Motors &m : g_motors)
        {
            m.small = m.large = 0;
            apply(m, 0, 0);
        }
    }

    void setLocked(int player, uint8_t small, uint8_t large, double now)
    {
        Motors &m = g_motors[player];
        if (small || large)
            openDevice(player, now);
        if (small == m.small && large == m.large)
            return;
        m.small = small;
        m.large = large;
        if (traceOn())
            std::fprintf(stderr, "[rumble] %.2f player %d small=%u large=%u device=%s\n", now, player + 1, small, large,
                         hasDevice(m) ? "yes" : "none");
        apply(m, small, large);
        m.lastPlay = now;
        if (!small && !large)
            m.stopUntil = now + 0.6;
    }
}

// Motor values for one player (0 to 3). `joystickName`: the name GLFW gives their controller (null: none known, player
// 1 then gets the first one that can rumble). `rank`: how many controllers of that name come before it (Linux), or how
// many XInput ones (Windows). `now`: seconds, for rate-limiting device searches.
void ps2xRumblePlayer(int player, uint8_t small, uint8_t large, const char *joystickName, int rank, double now)
{
    if (player < 0 || player >= kPlayers)
        return;
    if (!enabled() || (player > 0 && !joystickName))
        small = large = 0;
    std::lock_guard<std::mutex> lock(g_lock);
    Motors &m = g_motors[player];
    const std::string wanted = joystickName ? joystickName : "";
    if ((small || large) && (wanted != m.wanted || rank != m.rank))
    {
        // another controller: stop the old one and look for the new one now
        apply(m, 0, 0);
        closeDevice(m);
        m.wanted = wanted;
        m.rank = rank;
        m.nextScan = 0.0;
    }
    setLocked(player, small, large, now);
}

// All players' controllers at once (the settings panel stops them with this).
void ps2xRumbleSet(uint8_t small, uint8_t large, const char *, double now)
{
    if (!enabled())
        small = large = 0;
    std::lock_guard<std::mutex> lock(g_lock);
    for (int p = 0; p < kPlayers; ++p)
        if ((!small && !large) || p == 0 || hasDevice(g_motors[p]))
            setLocked(p, small, large, now);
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
    for (Motors &m : g_motors)
        if ((m.small || m.large || now < m.stopUntil) && now - m.lastPlay >= 0.1)
        {
            apply(m, m.small, m.large); // renews a running command, or repeats "stop"
            m.lastPlay = now;
        }
}

void ps2xRumbleSetLevel(int lvl)
{
    lvl = lvl < 0 ? 0 : (lvl > 3 ? 3 : lvl);
    g_level.store(lvl, std::memory_order_relaxed);
    if (lvl == 0)
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (Motors &m : g_motors)
            if (m.small || m.large)
            {
                m.small = m.large = 0;
                apply(m, 0, 0);
            }
    }
}

int ps2xRumbleLevel() { return level(); }
void ps2xRumbleEnable(bool on) { ps2xRumbleSetLevel(on ? 3 : 0); }
bool ps2xRumbleEnabled() { return enabled(); }
