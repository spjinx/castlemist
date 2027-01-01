/// @file
/// @brief Made-up pictures and an archive of them, for castlemist/extract/picture_search.h.
#pragma once

#include "test_framework.h"

#include "castlemist/extract/picture_search.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <random>
#include <vector>

namespace cm_test_picture {

namespace fs = std::filesystem;
using namespace castlemist::extract;

// A picture of soft coloured spots on a colour, the same for the same number at any size. @p round:
// nothing is there outside a circle.
inline PicturePixels spots(uint32_t number, int w, int h, bool round = false) {
    std::mt19937 rnd(number * 7919 + 13);
    const auto part = [&] { return static_cast<double>(rnd() % 10000) / 10000; };
    double ground[3], spot[7][6];
    for (double& c : ground) c = 40 + 120 * part();
    for (auto& s : spot) {
        s[0] = part(), s[1] = part(), s[2] = 0.08 + 0.2 * part();
        for (int c = 3; c < 6; ++c) s[c] = 230 * part();
    }
    PicturePixels p{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4)};
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const double u = (x + 0.5) / w, v = (y + 0.5) / h;
            double at[3] = {ground[0], ground[1], ground[2]};
            for (const auto& s : spot) {
                const double much = std::exp(-((u - s[0]) * (u - s[0]) + (v - s[1]) * (v - s[1])) / (s[2] * s[2]));
                for (int c = 0; c < 3; ++c) at[c] += (s[c + 3] - at[c]) * much;
            }
            uint8_t* to = &p.rgba[(static_cast<size_t>(y) * w + x) * 4];
            for (int c = 0; c < 3; ++c) to[c] = static_cast<uint8_t>(at[c]);
            to[3] = round && std::hypot(u - 0.5, v - 0.5) > 0.42 ? 0 : 255;
        }
    return p;
}
inline PicturePixels flat(int w, int h, uint8_t level) {
    PicturePixels p{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4, level)};
    for (size_t i = 3; i < p.rgba.size(); i += 4) p.rgba[i] = 255;
    return p;
}
template <class F>
PicturePixels changed(PicturePixels p, F f) {
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x) f(x, y, &p.rgba[(static_cast<size_t>(y) * p.width + x) * 4]);
    return p;
}
// An archive of made-up textures, in a folder of its own.
struct Archive {
    fs::path root = fs::current_path() / ("cm_picture_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::path dat = root / "Gw2.dat";
    std::vector<MftData> entries;
    std::vector<uint32_t> textures;
    std::vector<uint8_t> bytes = std::vector<uint8_t>(64);

    Archive() { CHECK(fs::create_directory(root)); }
    ~Archive() {
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(root, ec)) fs::remove(e.path(), ec);
        fs::remove(root, ec);
    }
    static std::vector<uint8_t> texture(const PicturePixels& p, const char* format = "DXT5") {
        std::vector<uint8_t> f{'A', 'T', 'E', 'X'};
        f.insert(f.end(), format, format + 4);
        for (int v : {p.width, p.height}) f.push_back(static_cast<uint8_t>(v)), f.push_back(static_cast<uint8_t>(v >> 8));
        f.insert(f.end(), p.rgba.begin(), p.rgba.end());
        return f;
    }
    // Puts a file into the archive, as entry @p base or as a new one. Unpacked; the last four bytes of each
    // 64 KB are its checksum there.
    void put(const std::vector<uint8_t>& file, uint32_t base = 0) {
        if (!base) {
            entries.emplace_back();
            base = static_cast<uint32_t>(entries.size());
            textures.push_back(base);
        }
        MftData& e = entries[base - 1];
        e = {};
        e.offset = bytes.size();
        for (size_t at = 0; at < file.size(); at += 0xFFFC) {
            bytes.insert(bytes.end(), file.begin() + at, file.begin() + std::min(file.size(), at + 0xFFFC));
            bytes.insert(bytes.end(), 4, 0);
        }
        e.size = static_cast<uint32_t>(bytes.size() - e.offset);
        e.crc = base * 31;
    }
    DescribeInput input(PicturePrints& p, std::atomic<int>* reads = nullptr) {
        std::ofstream(dat, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        DescribeInput in;
        in.dat_path = dat.string();
        in.entries = entries;
        in.todo = keep_current(p, entries, textures);
        in.decode = [reads](std::vector<uint8_t> f, int, PicturePixels& out) {
            if (reads) ++*reads;
            if (f.size() < 12) return false;
            out.width = f[8] | f[9] << 8;
            out.height = f[10] | f[11] << 8;
            if (f.size() < 12 + static_cast<size_t>(out.width) * out.height * 4) return false;
            out.rgba.assign(f.begin() + 12, f.end());
            return true;
        };
        return in;
    }
};

} // namespace cm_test_picture
