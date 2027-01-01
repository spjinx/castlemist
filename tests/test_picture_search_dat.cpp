/// @file
/// @brief Search by picture on a sample of the archive's real textures: changed copies of them are found.
///
/// Skips without a Gw2.dat (GW2_TEST_DAT). Nothing is written.

#include "test_framework.h"

#include "castlemist/extract/picture_search.h"
#include "castlemist/ui/shell_picture_search.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {
using namespace castlemist::extract;
using castlemist::ui::shell::picture_decoder;
using castlemist::ui::shell::read_texture;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

struct Sample {
    Gw2Dat dat;
    PicturePrints prints;
    bool ok = false;
};
// Every 400th file, and the descriptions of the pictures among them.
const Sample& sample() {
    static Sample s;
    static bool tried = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = env && *env ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                load_dat_file(s.dat, path);
            }
        }
        if (!s.dat.mft_data_list.empty()) {
            std::vector<uint32_t> some;
            for (uint32_t base = 17; base <= s.dat.mft_data_list.size(); base += 400)
                if (const MftData& e = s.dat.mft_data_list[base - 1]; e.size > 300 && e.size < 8u << 20) some.push_back(base);
            DescribeInput in{s.dat.file_info.file_path, s.dat.mft_data_list, keep_current(s.prints, s.dat.mft_data_list, some), picture_decoder()};
            const std::atomic<bool> stop{false};
            std::string error;
            s.ok = describe_archive(in, s.prints, stop, error);
        }
    }
    if (!s.ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return s;
}
} // namespace

CM_TEST(picture_search_dat, changed_copies_of_real_textures_are_found) {
    const Sample& s = sample();
    std::printf("    %zu pictures\n", s.prints.ready());
    CHECK(s.prints.ready() > 300);
    size_t asked = 0, first = 0, ten = 0;
    for (size_t i = 0; i < s.prints.rows.size() && asked < 60 * 3; i += 3) {
        const PicturePrints::Row& r = s.prints.rows[i];
        if (r.state != PrintState::Ready) continue;
        PicturePixels p = read_texture(s.dat.file_info.file_path, s.dat.mft_data_list[r.base - 1], picture_decoder(), 256);
        CHECK(!p.rgba.empty());
        PicturePixels dark = p;
        for (size_t k = 0; k < dark.rgba.size(); ++k)
            if (k % 4 != 3) dark.rgba[k] = static_cast<uint8_t>(dark.rgba[k] * 7 / 10);
        for (const PicturePixels& q : {p, dark, crop_picture(p.view(), {0.03, 0.02, 0.98, 0.97})}) {
            const PictureAnswer a = find_picture(s.prints, q.view());
            ++asked;
            for (size_t g = 0; g < a.groups.size() && g < 10; ++g)
                if (std::ranges::any_of(a.groups[g].files, [&](const PictureHit& h) { return s.prints.rows[h.row].base == r.base; })) {
                    first += g == 0;
                    ++ten;
                    break;
                }
        }
    }
    std::printf("    of %zu copies %zu first, %zu in the first ten\n", asked, first, ten);
    CHECK(asked >= 150);
    CHECK(first * 100 >= asked * 95);
    CHECK(ten * 100 >= asked * 97);
}
