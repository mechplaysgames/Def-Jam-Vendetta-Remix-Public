#!/usr/bin/env python3
"""Re-made movies, part 2: tell apart movies that start with the same 256 KiB.

The story cutscenes come in four versions (one per hero) and some open with the same shot, so their
256 KiB fingerprints are equal and the wrong re-made file could play. The stream hash is now carried on
past 256 KiB and looked up in the index every 64 KiB; tools/movies/index_refine.py adds a line for each
such movie under the hash at the first point where it differs from the others. Until then every movie of
the group shows the same pictures, so the file picked first is right; at that point the player moves to
the exact file, starting from the key picture before the current one (no decode from the beginning).

usage: moviehd2_patch.py <PS2Recomp root>   (idempotent; after moviehd_patch.py)
"""
import sys, pathlib
p = pathlib.Path(sys.argv[1]) / "ps2xRuntime/src/lib/Kernel/Stubs/MPEG.cpp"
s = p.read_text()
if "ps2xMovieHdKnownFp" in s:
    print("[moviehd2] already patched"); sys.exit(0)
def rep(old, new):
    global s
    if s.count(old) != 1:
        sys.exit(f"[moviehd2] anchor not found/unique: {old[:70]!r}")
    s = s.replace(old, new)

rep("std::atomic<int64_t> g_ps2xMovieFrame{-1}; // index of the picture last handed to the game",
    "std::atomic<int64_t> g_ps2xMovieFrame{-1}; // index of the picture last handed to the game\n"
    "std::atomic<uint64_t> g_ps2xMovieGroup{0}; // its 256 KiB fingerprint (g_ps2xMovieFp may be the exact one)\n"
    "bool ps2xMovieHdKnownFp(uint64_t fp);")
rep("            uint32_t fpBytes = 0u;\n",
    "            uint32_t fpBytes = 0u;\n"
    "            uint64_t runHash = 1469598103934665603ull; // the same hash over everything fed so far\n"
    "            uint64_t runBytes = 0ull;\n"
    "            uint64_t resolved = 0ull; // exact fingerprint, once the stream differs from its look-alikes\n")
rep("                for (size_t i = 0; i < size && playback.fpBytes < kMovieFpBytes; ++i, ++playback.fpBytes)\n",
    "                for (size_t i = 0; i < size; ++i)\n"
    "                {\n"
    "                    playback.runHash = (playback.runHash ^ data[i]) * 1099511628211ull;\n"
    "                    if ((++playback.runBytes & 0xFFFFull) == 0ull && playback.runBytes > kMovieFpBytes &&\n"
    "                        playback.resolved != playback.runHash && ps2xMovieHdKnownFp(playback.runHash))\n"
    "                    {\n"
    "                        playback.resolved = playback.runHash;\n"
    "                        std::fprintf(stderr, \"[moviehd] exact fingerprint %016llx at %llu bytes\\n\",\n"
    "                                     static_cast<unsigned long long>(playback.runHash), static_cast<unsigned long long>(playback.runBytes));\n"
    "                    }\n"
    "                }\n"
    "                for (size_t i = 0; i < size && playback.fpBytes < kMovieFpBytes; ++i, ++playback.fpBytes)\n")
rep("                g_ps2xMovieFp.store(playback.fpBytes > 262144u ? playback.fpHash : 0ull, std::memory_order_relaxed);\n",
    "                g_ps2xMovieGroup.store(playback.fpBytes > 262144u ? playback.fpHash : 0ull, std::memory_order_relaxed);\n"
    "                g_ps2xMovieFp.store(playback.fpBytes > 262144u ? (playback.resolved != 0ull ? playback.resolved : playback.fpHash) : 0ull,\n"
    "                                    std::memory_order_relaxed);\n")
rep("""            if (fp != m_fp || want + 2 < m_haveIndex || m_failed)
            {
                if (m_failed && fp == m_fp)
                    return false;
                stopWorker();
                m_fp = fp;
                m_entry = it->second;
                m_haveIndex = -1;
""", """            const uint64_t group = g_ps2xMovieGroup.load(std::memory_order_relaxed);
            // the exact fingerprint of the movie already playing: the same pictures so far
            const bool refine = fp != m_fp && group == m_group && group != 0ull && !m_failed && want + 2 >= m_haveIndex;
            if (refine && it->second.path == m_entry.path)
                m_fp = fp; // and the same file: carry on
            if (fp != m_fp || want + 2 < m_haveIndex || m_failed)
            {
                if (m_failed && fp == m_fp)
                    return false;
                stopWorker();
                m_fp = fp;
                m_group = group;
                m_entry = it->second;
                if (!refine) // moving to the exact file keeps the current picture up until its first one arrives
                    m_haveIndex = -1;
""")
rep("""            int64_t index = 0;
            auto drain = [&]() -> bool
""", """            int64_t index = 0;
            if (ok && !m_failed && !mpeg2 && m_want.load() > 45)
            {
                // Started in the middle (the exact file of a look-alike group): begin at the last access unit
                // before the wanted picture that carries the parameter sets and an IDR slice. Each picture is
                // one slice (first_mb_in_slice == 0 marks a new one) and pictures are stored in display order.
                const int64_t target = m_want.load();
                std::vector<uint8_t> sb((1u << 20) + 8u);
                long long base = 0, auStart = -1, bestOff = 0;
                int64_t frames = 0, bestFrame = 0;
                bool auSps = false, done = false;
                size_t carry = 0;
                while (!done)
                {
                    const size_t got = std::fread(sb.data() + carry, 1, 1u << 20, f);
                    const size_t n = carry + got;
                    if (got == 0 || n < 5)
                        break;
                    size_t i = 0;
                    for (; i + 4 < n && !done; ++i)
                    {
                        if (sb[i] != 0 || sb[i + 1] != 0 || sb[i + 2] != 1)
                            continue;
                        const int type = sb[i + 3] & 31;
                        const long long off = base + static_cast<long long>(i) - ((i > 0 && sb[i - 1] == 0) ? 1 : 0);
                        if (type == 7)
                            auSps = true;
                        if ((type >= 6 && type <= 9) && auStart < 0)
                            auStart = off;
                        if ((type == 1 || type == 5) && (sb[i + 4] & 0x80) != 0)
                        {
                            if (frames > target)
                            {
                                done = true;
                                break;
                            }
                            if (type == 5 && auSps)
                            {
                                bestOff = auStart >= 0 ? auStart : off;
                                bestFrame = frames;
                            }
                            ++frames;
                            auStart = -1;
                            auSps = false;
                        }
                        i += 2;
                    }
                    carry = n - i;
                    std::memmove(sb.data(), sb.data() + i, carry);
                    base += static_cast<long long>(i);
                }
                std::fseek(f, static_cast<long>(bestOff), SEEK_SET);
                index = bestFrame;
                std::fprintf(stderr, "[moviehd] starting at picture %lld (wanted %lld)\\n", static_cast<long long>(bestFrame),
                             static_cast<long long>(target));
            }
            auto drain = [&]() -> bool
""")
rep("        uint64_t m_fp = 0;\n", "        uint64_t m_fp = 0;\n        uint64_t m_group = 0;\n")
rep("bool ps2xMovieHdKnown()\n", "bool ps2xMovieHdKnownFp(uint64_t fp)\n{\n    return ps2xMovieHd().known(fp);\n}\n\nbool ps2xMovieHdKnown()\n")
p.write_text(s)
print("[moviehd2] MPEG.cpp patched")
