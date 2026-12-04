// chd2iso_native: .chd -> .iso without Python, for the Windows package (tools/chd2iso/chd2iso.py does the same on
// Linux). Built against libchdr (BSD-3-Clause, https://github.com/rtissera/libchdr), whose single-file build
// (unity.c) brings its own LZMA, zlib (miniz), zstd and FLAC decoders; libchdr checks every hunk's checksum.
//
// Handles a CD image with one data track (TYPE:MODE1 = 2048 bytes per sector, MODE1_RAW = 2352 with the user
// data at 16, MODE2_RAW = 2352 with Form 1 user data at 24) and a DVD image (2048-byte units).
// Writes OUT.iso.part and renames it when complete, so a failed run leaves no broken ISO.
//
// usage: chd2iso_native IN.chd OUT.iso
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "libchdr/chd.h"

namespace
{
    int fail(const char *what, chd_error err = CHDERR_NONE)
    {
        if (err != CHDERR_NONE)
            std::printf("ERROR: %s: %s\n", what, chd_error_string(err));
        else
            std::printf("ERROR: %s\n", what);
        std::fflush(stdout);
        return 1;
    }
}

int main(int argc, char **argv)
{
    if (argc != 3)
    {
        std::printf("usage: chd2iso_native IN.chd OUT.iso\n");
        return 2;
    }
    chd_file *chd = nullptr;
    chd_error err = chd_open(argv[1], CHD_OPEN_READ, nullptr, &chd);
    if (err != CHDERR_NONE)
        return fail("cannot open the .chd", err);
    const chd_header *h = chd_get_header(chd);
    const uint32_t hunkBytes = h->hunkbytes, hunks = h->totalhunks;

    // What kind of image: a CD track list, or a DVD.
    char meta[512] = "";
    uint32_t metaLen = 0, metaTag = 0;
    uint64_t sectors = 0;
    uint32_t frameBytes = 0, userOffset = 0;
    bool dvd = false;
    if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, 0, meta, sizeof(meta) - 1, &metaLen, &metaTag, nullptr) == CHDERR_NONE ||
        chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, 0, meta, sizeof(meta) - 1, &metaLen, &metaTag, nullptr) == CHDERR_NONE)
    {
        meta[metaLen < sizeof(meta) ? metaLen : sizeof(meta) - 1] = 0;
        std::printf("track: %s\n", meta);
        char second[512];
        if (chd_get_metadata(chd, CDROM_TRACK_METADATA2_TAG, 1, second, sizeof(second), &metaLen, &metaTag, nullptr) == CHDERR_NONE ||
            chd_get_metadata(chd, CDROM_TRACK_METADATA_TAG, 1, second, sizeof(second), &metaLen, &metaTag, nullptr) == CHDERR_NONE)
            return fail("this .chd has more than one track; only single-track data discs are supported");
        const char *type = std::strstr(meta, "TYPE:");
        const char *frames = std::strstr(meta, "FRAMES:");
        if (!type || !frames)
            return fail("unexpected track description in the .chd");
        sectors = std::strtoull(frames + 7, nullptr, 10);
        frameBytes = 2448; // 2352 + 96 subcode per frame
        if (!std::strncmp(type + 5, "MODE1_RAW", 9))
            userOffset = 16;
        else if (!std::strncmp(type + 5, "MODE2_RAW", 9))
            userOffset = 24;
        else if (!std::strncmp(type + 5, "MODE1", 5))
            userOffset = 0;
        else
            return fail("the .chd's track is not a data track this tool knows (MODE1, MODE1_RAW or MODE2_RAW)");
    }
    else if (h->unitbytes == 2048)
    {
        dvd = true;
        frameBytes = 2048;
        sectors = h->logicalbytes / 2048;
        std::printf("dvd image\n");
    }
    else
        return fail("this .chd is neither a CD nor a DVD image");

    const uint32_t perHunk = hunkBytes / frameBytes;
    if (perHunk == 0)
        return fail("unexpected hunk size in the .chd");
    const std::string part = std::string(argv[2]) + ".part";
    FILE *out = std::fopen(part.c_str(), "wb");
    if (!out)
        return fail("cannot write the .iso (is there enough free space?)");
    std::vector<uint8_t> hunk(hunkBytes);
    uint64_t written = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (uint32_t i = 0; i < hunks && written < sectors; ++i)
    {
        err = chd_read(chd, i, hunk.data());
        if (err != CHDERR_NONE)
        {
            std::fclose(out);
            std::remove(part.c_str());
            char what[96];
            std::snprintf(what, sizeof(what), "part %u of the .chd could not be read (the file may be damaged)", i);
            return fail(what, err);
        }
        if (dvd)
        {
            const uint64_t n = std::min<uint64_t>(perHunk, sectors - written);
            if (std::fwrite(hunk.data(), 2048, n, out) != n)
                return fail("writing the .iso failed (is there enough free space?)");
            written += n;
        }
        else
            for (uint32_t f = 0; f < perHunk && written < sectors; ++f, ++written)
                if (std::fwrite(hunk.data() + f * frameBytes + userOffset, 2048, 1, out) != 1)
                    return fail("writing the .iso failed (is there enough free space?)");
        if (i % 4000 == 0 || written == sectors)
        {
            const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            std::printf("Converting the .chd: %d%%  (%.0f s)\n", static_cast<int>(written * 100 / (sectors ? sectors : 1)), s);
            std::fflush(stdout);
        }
    }
    std::fclose(out);
    chd_close(chd);
    if (written != sectors)
    {
        std::remove(part.c_str());
        return fail("the .chd ended early");
    }
    std::remove(argv[2]);
    if (std::rename(part.c_str(), argv[2]) != 0)
        return fail("could not rename the finished .iso");
    std::printf("DONE sectors=%llu bytes=%llu\n", static_cast<unsigned long long>(written),
                static_cast<unsigned long long>(written * 2048ull));
    return 0;
}
