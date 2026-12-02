#!/usr/bin/env python3
"""Re-made (AI-upscaled) movies: play movies_hd/<name>.h264 in place of a movie's own picture.

MPEG.cpp:
* fingerprints each movie (FNV-1a of the first 256 KiB of its video stream) and publishes it with the
  index of the picture last handed to the game (g_ps2xMovieFp / g_ps2xMovieFrame);
* ps2xMovieHdFrame(): a worker thread decodes the matching file listed in movies_hd/index.txt
  ("<fingerprint> <width> <height> <frames> <file>") with libavcodec and hands out the frame with
  the wanted index. The original movie keeps driving timing and sound.
The GPU renderer shows that frame instead of the copied-in picture (see gs_gpu_renderer.cpp).
PS2X_MOVIE_HD=0 turns it off.

usage: moviehd_patch.py <PS2Recomp root>   (idempotent)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = p.read_text()
if "g_ps2xMovieFp" in s:
    print("[moviehd] already patched"); sys.exit(0)

def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[moviehd] anchor not found/unique: {old[:70]!r}")
    s = s.replace(old, new)

rep("std::atomic<uint64_t> g_ps2xMpegPicturesShown{0};",
    "std::atomic<uint64_t> g_ps2xMpegPicturesShown{0};\n"
    "std::atomic<uint64_t> g_ps2xMovieFp{0};    // fingerprint of the movie being shown (0: not known yet)\n"
    "std::atomic<int64_t> g_ps2xMovieFrame{-1}; // index of the picture last handed to the game")
rep("            uint32_t picturesServed = 0u;\n",
    "            uint32_t picturesServed = 0u;\n"
    "            uint64_t fpHash = 1469598103934665603ull; // FNV-1a of the first kMovieFpBytes of video stream\n"
    "            uint32_t fpBytes = 0u;\n")
rep("""            if (!data || size == 0)
            {
                return;
            }

            const uint32_t feedEsIdx = g_mpeg_stub_state.feedEsTraceCount++;""",
"""            if (!data || size == 0)
            {
                return;
            }
            {
                constexpr uint32_t kMovieFpBytes = 262144u;
                for (size_t i = 0; i < size && playback.fpBytes < kMovieFpBytes; ++i, ++playback.fpBytes)
                    playback.fpHash = (playback.fpHash ^ data[i]) * 1099511628211ull;
                if (playback.fpBytes == kMovieFpBytes)
                {
                    ++playback.fpBytes; // report once
                    std::fprintf(stderr, "[moviehd] movie fingerprint %016llx\\n", static_cast<unsigned long long>(playback.fpHash));
                }
            }

            const uint32_t feedEsIdx = g_mpeg_stub_state.feedEsTraceCount++;""")
rep("                g_ps2xMpegPicturesShown.fetch_add(1);\n",
    "                g_ps2xMpegPicturesShown.fetch_add(1);\n"
    "                g_ps2xMovieFp.store(playback.fpBytes > 262144u ? playback.fpHash : 0ull, std::memory_order_relaxed);\n"
    "                g_ps2xMovieFrame.store(static_cast<int64_t>(frameCount), std::memory_order_relaxed);\n")

s += r'''

// ---- re-made movies (movies_hd) ------------------------------------------------------------------------
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

namespace
{
    struct Ps2xHdEntry
    {
        int width = 0, height = 0, frames = 0;
        std::string path;
    };

    class Ps2xMovieHd
    {
    public:
        Ps2xMovieHd()
        {
            const char *off = std::getenv("PS2X_MOVIE_HD");
            if (off && off[0] == '0')
                return;
            std::ifstream in("movies_hd/index.txt");
            std::string line;
            while (std::getline(in, line))
            {
                std::istringstream ls(line);
                std::string fp;
                Ps2xHdEntry e;
                if (!(ls >> fp >> e.width >> e.height >> e.frames >> e.path) || fp.empty() || fp[0] == '#')
                    continue;
                if (e.width < 16 || e.height < 16 || e.width > 8192 || e.height > 8192)
                    continue;
                e.path = "movies_hd/" + e.path;
                m_index[std::strtoull(fp.c_str(), nullptr, 16)] = e;
            }
            if (!m_index.empty())
                std::fprintf(stderr, "[moviehd] %zu re-made movies listed in movies_hd/index.txt\n", m_index.size());
        }

        ~Ps2xMovieHd() { stopWorker(); }

        bool known(uint64_t fp) const { return fp != 0ull && m_index.find(fp) != m_index.end(); }

        // Render thread. The returned pixels stay valid until the next call.
        bool frame(int64_t want, const uint8_t **rgba, int *w, int *h, uint64_t *serial)
        {
#if PS2X_HAS_FFMPEG
            const uint64_t fp = g_ps2xMovieFp.load(std::memory_order_relaxed);
            auto it = m_index.find(fp);
            if (fp == 0ull || it == m_index.end() || want < 0)
                return false;
            if (fp != m_fp || want + 2 < m_haveIndex || m_failed)
            {
                if (m_failed && fp == m_fp)
                    return false;
                stopWorker();
                m_fp = fp;
                m_entry = it->second;
                m_haveIndex = -1;
                m_failed = false;
                m_stop = false;
                m_want.store(want);
                m_worker = std::thread([this] { work(); });
            }
            m_want.store(want);
            {
                std::unique_lock<std::mutex> lock(m_mutex);
                // newest decoded frame that is not ahead of the wanted one
                while (!m_queue.empty() && m_queue.front().index <= want)
                {
                    m_current = std::move(m_queue.front());
                    m_queue.pop_front();
                    m_haveIndex = m_current.index;
                    ++m_serial;
                }
            }
            m_space.notify_one();
            if (m_haveIndex < 0 || m_current.rgba.empty())
                return false;
            *rgba = m_current.rgba.data();
            *w = m_entry.width;
            *h = m_entry.height;
            *serial = m_serial;
            return true;
#else
            (void)want; (void)rgba; (void)w; (void)h; (void)serial;
            return false;
#endif
        }

    private:
        struct Frame
        {
            int64_t index = -1;
            std::vector<uint8_t> rgba;
        };

        void stopWorker()
        {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_stop = true;
            }
            m_space.notify_all();
            if (m_worker.joinable())
                m_worker.join();
            std::lock_guard<std::mutex> lock(m_mutex);
            m_queue.clear();
        }

#if PS2X_HAS_FFMPEG
        void work()
        {
            const Ps2xHdEntry entry = m_entry;
            const bool mpeg2 = entry.path.size() > 4 && entry.path.compare(entry.path.size() - 4, 4, ".m2v") == 0;
            const AVCodecID id = mpeg2 ? AV_CODEC_ID_MPEG2VIDEO : AV_CODEC_ID_H264;
            const AVCodec *codec = avcodec_find_decoder(id);
            AVCodecParserContext *parser = codec ? av_parser_init(id) : nullptr;
            AVCodecContext *cc = codec ? avcodec_alloc_context3(codec) : nullptr;
            AVFrame *fr = av_frame_alloc();
            AVPacket *pkt = av_packet_alloc();
            FILE *f = std::fopen(entry.path.c_str(), "rb");
            SwsContext *sws = nullptr;
            bool ok = codec && parser && cc && fr && pkt && f;
            if (ok)
            {
                cc->thread_count = 6;
                ok = avcodec_open2(cc, codec, nullptr) >= 0;
            }
            if (!ok)
            {
                std::fprintf(stderr, "[moviehd] cannot play %s (%s)\n", entry.path.c_str(),
                             !f ? "file missing" : (!codec ? "decoder missing in libavcodec" : "decoder setup failed"));
                m_failed = true;
            }
            else
                std::fprintf(stderr, "[moviehd] playing %s (%dx%d)\n", entry.path.c_str(), entry.width, entry.height);

            int64_t index = 0;
            auto drain = [&]() -> bool
            {
                for (;;)
                {
                    const int r = avcodec_receive_frame(cc, fr);
                    if (r < 0)
                        return r == AVERROR(EAGAIN) || r == AVERROR_EOF;
                    const int64_t mine = index++;
                    if (mine + 1 < m_want.load()) // far behind what is being shown: skip the conversion
                    {
                        av_frame_unref(fr);
                        continue;
                    }
                    Frame out;
                    out.index = mine;
                    out.rgba.resize(static_cast<size_t>(entry.width) * entry.height * 4u);
                    sws = sws_getCachedContext(sws, fr->width, fr->height, static_cast<AVPixelFormat>(fr->format), entry.width,
                                               entry.height, AV_PIX_FMT_RGBA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                    if (!sws)
                        return false;
                    uint8_t *dst[4] = {out.rgba.data(), nullptr, nullptr, nullptr};
                    int stride[4] = {entry.width * 4, 0, 0, 0};
                    sws_scale(sws, fr->data, fr->linesize, 0, fr->height, dst, stride);
                    av_frame_unref(fr);
                    std::unique_lock<std::mutex> lock(m_mutex);
                    m_space.wait(lock, [&] { return m_stop || m_queue.size() < 3u || m_queue.front().index + 1 < m_want.load(); });
                    if (m_stop)
                        return false;
                    while (m_queue.size() >= 3u)
                        m_queue.pop_front();
                    m_queue.push_back(std::move(out));
                }
            };

            std::vector<uint8_t> buf(1u << 20);
            while (ok && !m_failed)
            {
                {
                    std::lock_guard<std::mutex> lock(m_mutex);
                    if (m_stop)
                        break;
                }
                const size_t got = std::fread(buf.data(), 1, buf.size() - AV_INPUT_BUFFER_PADDING_SIZE, f);
                const uint8_t *cur = buf.data();
                size_t left = got;
                bool more = true;
                while (more)
                {
                    uint8_t *pd = nullptr;
                    int ps = 0;
                    const int used = av_parser_parse2(parser, cc, &pd, &ps, cur, static_cast<int>(left), AV_NOPTS_VALUE, AV_NOPTS_VALUE, 0);
                    if (used < 0)
                    {
                        ok = false;
                        break;
                    }
                    cur += used;
                    left -= static_cast<size_t>(used);
                    if (ps > 0)
                    {
                        pkt->data = pd;
                        pkt->size = ps;
                        if (avcodec_send_packet(cc, pkt) < 0 || !drain())
                        {
                            ok = false;
                            break;
                        }
                    }
                    more = left > 0 || (got == 0 && ps > 0);
                }
                if (got == 0)
                {
                    avcodec_send_packet(cc, nullptr);
                    drain();
                    break;
                }
            }
            if (sws)
                sws_freeContext(sws);
            if (f)
                std::fclose(f);
            if (parser)
                av_parser_close(parser);
            if (cc)
                avcodec_free_context(&cc);
            av_frame_free(&fr);
            av_packet_free(&pkt);
        }
#else
        void work() {}
#endif

        std::unordered_map<uint64_t, Ps2xHdEntry> m_index;
        std::thread m_worker;
        std::mutex m_mutex;
        std::condition_variable m_space;
        std::deque<Frame> m_queue;
        Frame m_current;
        Ps2xHdEntry m_entry;
        uint64_t m_fp = 0;
        uint64_t m_serial = 0;
        int64_t m_haveIndex = -1;
        std::atomic<int64_t> m_want{0};
        std::atomic<bool> m_failed{false};
        bool m_stop = false;
    };

    Ps2xMovieHd &ps2xMovieHd()
    {
        static Ps2xMovieHd instance;
        return instance;
    }
}

bool ps2xMovieHdKnown()
{
    return ps2xMovieHd().known(g_ps2xMovieFp.load(std::memory_order_relaxed));
}

bool ps2xMovieHdFrame(int64_t want, const uint8_t **rgba, int *w, int *h, uint64_t *serial)
{
    return ps2xMovieHd().frame(want, rgba, w, h, serial);
}
'''
p.write_text(s)
print("[moviehd] MPEG.cpp patched")
