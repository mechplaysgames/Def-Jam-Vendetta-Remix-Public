#include <cstdio>
#include <cstring>
#include <vector>
#include <string>
#include <glob.h>
#define private public
#define protected public
#include "runtime/ps2_vu1.h"
#include "runtime/gs/gs_frontend.h"
#include "runtime/ps2_memory.h"
#undef private
#undef protected

static std::vector<std::vector<uint8_t>> *g_packets = nullptr;
FILE *g_jrLog = nullptr;
void GS::processGIFPacket(const uint8_t *data, uint32_t sizeBytes)
{
    if (g_packets) g_packets->emplace_back(data, data + sizeBytes);
}
bool ps2xVu1AotRun(VU1Interpreter &vu, uint8_t *code, uint32_t codeSize, uint8_t *data, uint32_t dataSize,
                   uint64_t generation, uint32_t pc, bool *ranNative);

static std::vector<uint8_t> readFile(const std::string &p)
{
    FILE *f = fopen(p.c_str(), "rb"); std::vector<uint8_t> v;
    if (!f) return v;
    fseek(f, 0, SEEK_END); v.resize(ftell(f)); fseek(f, 0, SEEK_SET);
    if (fread(v.data(), 1, v.size(), f)) {}
    fclose(f); return v;
}

int main()
{
    alignas(64) static unsigned char gsbuf[sizeof(GS)];
    GS &gs = *reinterpret_cast<GS *>(gsbuf);
    glob_t g; glob("dump/ctx_*.bin", 0, nullptr, &g);
    int bad = 0, total = 0;
    for (size_t i = 0; i < g.gl_pathc; ++i)
    {
        std::string path = g.gl_pathv[i];
        std::string base = path.substr(path.find("ctx_") + 4);
        std::string hash = base.substr(0, 16);
        uint32_t pc = std::stoul(base.substr(17, 4), nullptr, 16);
        auto ctx = readFile(path);
        auto img = readFile("dump/img_" + hash + ".bin");
        uint32_t hdr[4]; memcpy(hdr, ctx.data(), 16);
        if (hdr[1] != sizeof(VU1State)) { printf("state size mismatch\n"); return 1; }
        VU1State st; memcpy(&st, ctx.data() + 16, sizeof st);
        std::vector<uint8_t> dataA(ctx.begin() + 16 + sizeof st, ctx.end()), dataB = dataA;
        std::vector<uint8_t> codeA = img, codeB = img;
        std::vector<std::vector<uint8_t>> pA, pB;

        VU1Interpreter A(VU1Interpreter::Unit::VU1), B(VU1Interpreter::Unit::VU1);
        A.m_state = st; A.m_workingClip = hdr[3];
        B.m_state = st; B.m_workingClip = hdr[3];
        g_packets = &pA;
        g_jrLog = fopen(("jr_" + hash + ".txt").c_str(), "a");
        A.execute(codeA.data(), 16384, dataA.data(), (uint32_t)dataA.size(), gs, nullptr, pc, st.top, st.itop, 1u << 24);
        if (g_jrLog) { fclose(g_jrLog); g_jrLog = nullptr; }
        g_packets = &pB;
        B.m_activeVuData = dataB.data(); B.m_activeVuDataSize = dataB.size(); B.m_activeGs = &gs; B.m_activeMemory = nullptr;
        B.m_state.pc = pc; B.m_state.ebit = false;
        B.m_state.vf[0][0]=0;B.m_state.vf[0][1]=0;B.m_state.vf[0][2]=0;B.m_state.vf[0][3]=1;
        bool ran = false;
        bool done = ps2xVu1AotRun(B, codeB.data(), 16384, dataB.data(), (uint32_t)dataB.size(), 1000 + i, pc, &ran);
        if (!done) { B.m_state.stoppedByD = false; B.run(codeB.data(), 16384, dataB.data(), (uint32_t)dataB.size(), gs, nullptr, 1u << 24); }
        ++total;
        int diffs = 0;
        auto rep = [&](const char *what, const std::string &detail) { if (diffs++ < 6) printf("  %s %s\n", what, detail.c_str()); };
        for (int r = 0; r < 32; ++r) for (int c = 0; c < 4; ++c)
            if (memcmp(&A.m_state.vf[r][c], &B.m_state.vf[r][c], 4)) rep("vf", std::to_string(r) + "." + std::to_string(c) + " " + std::to_string(A.m_state.vf[r][c]) + " vs " + std::to_string(B.m_state.vf[r][c]));
        for (int r = 0; r < 16; ++r) if (A.m_state.vi[r] != B.m_state.vi[r]) rep("vi", std::to_string(r) + " " + std::to_string(A.m_state.vi[r]) + " vs " + std::to_string(B.m_state.vi[r]));
        for (int c = 0; c < 4; ++c) if (memcmp(&A.m_state.acc[c], &B.m_state.acc[c], 4)) rep("acc", std::to_string(c));
        if (memcmp(&A.m_state.q, &B.m_state.q, 4)) rep("q", std::to_string(A.m_state.q) + " vs " + std::to_string(B.m_state.q));
        if (A.m_state.clip != B.m_state.clip) rep("clip", "");
        if (A.m_state.pc != B.m_state.pc) rep("pc", std::to_string(A.m_state.pc) + " vs " + std::to_string(B.m_state.pc));
        size_t memd = 0; for (size_t k = 0; k < dataA.size(); ++k) if (dataA[k] != dataB[k]) ++memd;
        if (memd) rep("mem bytes differ:", std::to_string(memd));
        if (pA.size() != pB.size()) rep("gif packets", std::to_string(pA.size()) + " vs " + std::to_string(pB.size()));
        else for (size_t k = 0; k < pA.size(); ++k) if (pA[k] != pB[k]) { rep("gif packet differs", std::to_string(k)); }
        printf("%s pc=%04x native=%d done=%d packets=%zu cycles A=%llu : %s\n", base.c_str(), pc, ran, done, pA.size(),
               (unsigned long long)A.m_state.cycles, diffs ? "MISMATCH" : "ok");
        if (diffs) ++bad;
    }
    printf("%d/%d mismatched\n", bad, total);
}
void PS2Memory::submitGifPacket(GifPathId, const uint8_t *data, uint32_t sizeBytes, bool, bool)
{
    if (g_packets) g_packets->emplace_back(data, data + sizeBytes);
}
