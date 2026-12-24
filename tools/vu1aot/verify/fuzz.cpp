// Runs the translated VU1 programs on recorded snapshots with awkward numbers mixed in (infinities, NaNs, denormals,
// the ends of the range, random bits) and prints one line with a checksum of everything they leave behind per case.
// Build it once with the generated file of the old generator and once with the new one: the outputs must be the same.
//   FUZZ=3000 ./fuzz_old > old.txt; FUZZ=3000 ./fuzz_new > new.txt; diff old.txt new.txt
// "done 0": the program ran away or left the native code, which the two versions may do at different moments.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <glob.h>
#include <random>
#include <string>
#include <vector>
#include <xmmintrin.h>
#define private public
#define protected public
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#undef private
#undef protected

FILE *g_jrLog = nullptr;
static std::vector<std::vector<uint8_t>> g_packets;
void GS::processGIFPacket(const uint8_t *data, uint32_t size) { g_packets.emplace_back(data, data + size); }
void PS2Memory::submitGifPacket(GifPathId, const uint8_t *data, uint32_t size, bool, bool) { g_packets.emplace_back(data, data + size); }
bool ps2xVu1AotRun(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                   uint64_t generation, uint32_t pc, bool *ranNative);

static std::vector<uint8_t> readFile(const std::string &path)
{
    std::vector<uint8_t> v;
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f)
        return v;
    std::fseek(f, 0, SEEK_END);
    v.resize(static_cast<size_t>(std::ftell(f)));
    std::fseek(f, 0, SEEK_SET);
    if (std::fread(v.data(), 1, v.size(), f) != v.size())
        v.clear();
    std::fclose(f);
    return v;
}

static uint32_t awkward(std::mt19937 &r)
{
    static const uint32_t k[16] = {0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFFFFFFFu, 0x7F800001u, 0x00000001u, 0x807FFFFFu, 0x00800000u,
                                   0x80800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x00000000u, 0x80000000u, 0x4F000000u, 0xCF000000u, 0x4EFFFFFFu};
    return r() % 3u ? k[r() % 16u] : r();
}

int main()
{
    _mm_setcsr(0xFFC0u); // the game thread runs like this (eeround_patch.py)
    const int rounds = std::getenv("FUZZ") ? std::atoi(std::getenv("FUZZ")) : 0;
    alignas(64) static unsigned char gsbuf[sizeof(GS)];
    GS &gs = *reinterpret_cast<GS *>(gsbuf);
    glob_t g;
    glob("dump/ctx_*.bin", 0, nullptr, &g);
    for (size_t i = 0; i < g.gl_pathc; ++i)
    {
        const std::string path = g.gl_pathv[i], base = path.substr(path.find("ctx_") + 4), hash = base.substr(0, 16);
        const uint32_t pc = static_cast<uint32_t>(std::stoul(base.substr(17, 4), nullptr, 16));
        const std::vector<uint8_t> ctx = readFile(path), img = readFile("dump/img_" + hash + ".bin");
        uint32_t hdr[4];
        std::memcpy(hdr, ctx.data(), 16);
        if (hdr[1] != sizeof(VU1State))
        {
            std::printf("state size mismatch\n");
            return 1;
        }
        for (int round = 0; round <= rounds; ++round)
        {
            VU1State st;
            std::memcpy(&st, ctx.data() + 16, sizeof st);
            std::vector<uint8_t> data(ctx.begin() + 16 + sizeof st, ctx.end()), code = img;
            std::mt19937 rng(static_cast<uint32_t>(i * 7919u + static_cast<size_t>(round)));
            if (round)
            {
                for (uint32_t k = 0, n = 1u + rng() % 4000u; k < n; ++k)
                {
                    // only words that are plain decimals: counters, addresses and GIF tags stay
                    const uint32_t v = awkward(rng);
                    const size_t at = (rng() % (data.size() / 4u)) * 4u;
                    float old;
                    std::memcpy(&old, &data[at], 4);
                    if (at >= 128u && std::isfinite(old) && std::fabs(old) > 1e-4f && std::fabs(old) < 1e6f)
                        std::memcpy(&data[at], &v, 4);
                }
                for (int k = 0; k < 6; ++k)
                {
                    const uint32_t v = awkward(rng);
                    const uint32_t reg = 1u + rng() % 31u, lane = rng() % 4u;
                    std::memcpy(&st.vf[reg][lane], &v, 4);
                }
            }
            VU1Interpreter vu(VU1Interpreter::Unit::VU1);
            vu.m_state = st;
            vu.m_workingClip = hdr[3];
            vu.m_activeVuData = data.data();
            vu.m_activeVuDataSize = static_cast<uint32_t>(data.size());
            vu.m_activeGs = &gs;
            vu.m_activeMemory = nullptr;
            vu.m_state.pc = pc;
            vu.m_state.ebit = false;
            const float vf0[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            std::memcpy(vu.m_state.vf[0], vf0, 16);
            g_packets.clear();
            bool native = false;
            const bool done = ps2xVu1AotRun(vu, code.data(), 16384u, data.data(), static_cast<uint32_t>(data.size()), 1000u + i, pc, &native);
            uint64_t h = 1469598103934665603ull;
            auto add = [&h](const void *p, size_t n) {
                for (size_t k = 0; k < n; ++k)
                    h = (h ^ static_cast<const uint8_t *>(p)[k]) * 1099511628211ull;
            };
            const VU1State &s = vu.m_state;
            add(s.vf, sizeof s.vf); add(s.vi, sizeof s.vi); add(s.acc, sizeof s.acc);
            add(&s.q, 4); add(&s.i, 4); add(&s.clip, 4); add(&s.pc, 4);
            add(&vu.m_cycle, sizeof vu.m_cycle); add(&vu.m_workingClip, 4);
            add(data.data(), data.size());
            for (const auto &p : g_packets)
                add(p.data(), p.size());
            std::printf("%s %d done %d packets %zu %016llx\n", base.c_str(), round, done, g_packets.size(),
                        static_cast<unsigned long long>(done ? h : 0u));
        }
    }
    return 0;
}
