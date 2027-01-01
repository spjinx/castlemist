/// @file
/// @brief Compare with my screenshot: the folder of new pictures (detail/picture_folder.h), a pair, its nudges
///        and its files (detail/compare_pair.h). The pictures are made here, in a scratch folder.

#include "test_framework.h"

#include "castlemist/ui/shell_map_compare.h"
#include "castlemist/world/live_moments.h"
#include "detail/compare_pair.h"
#include "detail/picture_folder.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>

namespace cu = castlemist::ui;
namespace cm = castlemist::ui::shell;
namespace img = castlemist::img;
namespace fs = std::filesystem;

namespace {

struct Scratch {
    fs::path at;
    explicit Scratch(const char* what) : at(fs::temp_directory_path() / ("cm-compare-" + std::string(what) + "-" + std::to_string(GetCurrentProcessId()))) {
        fs::remove_all(at);
        fs::create_directories(at);
    }
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(at, ec);
    }
};

img::Image picture(uint32_t w, uint32_t h, uint8_t shade) {
    img::Image i;
    i.width = w, i.height = h;
    i.rgba.assign(static_cast<size_t>(w) * h * 4, 255);
    for (size_t k = 0; k < i.rgba.size(); k += 4) i.rgba[k] = shade, i.rgba[k + 1] = static_cast<uint8_t>(k), i.rgba[k + 2] = static_cast<uint8_t>(k / w);
    return i;
}

/// A 24-bit BMP, as the game writes one with -bmp.
std::string bmp(int w, int h) {
    const int row = (w * 3 + 3) / 4 * 4, size = 54 + row * h;
    std::string s(static_cast<size_t>(size), '\x40');
    BITMAPFILEHEADER f{0x4D42, static_cast<DWORD>(size), 0, 0, 54};
    BITMAPINFOHEADER b{sizeof b, w, h, 1, 24, 0, static_cast<DWORD>(row * h), 0, 0, 0, 0};
    std::memcpy(s.data(), &f, sizeof f);
    std::memcpy(s.data() + 14, &b, sizeof b);
    return s;
}

void write(const fs::path& to, const std::string& what, bool more = false) { std::ofstream(to, more ? std::ios::binary | std::ios::app : std::ios::binary) << what; }

/// The new pictures within two seconds.
std::vector<cu::NewPicture> wait(cu::PictureFolder& f, size_t want = 1) {
    std::vector<cu::NewPicture> out;
    for (int k = 0; k < 40 && out.size() < want; ++k) {
        for (auto& p : f.poll(k * 0.05)) out.push_back(std::move(p));
        Sleep(50);
    }
    return out;
}

cu::ComparePair pair() {
    cu::ComparePair p;
    p.app = "0.6.4";
    p.map_file = 192711, p.map_id = 15;
    p.map_name = "Queensdale: \"east\"";
    p.camera = {{-9000.25f, 512.5f, -1234.125f}, {0.6f, 0.64f, 0.48f}, 0.873f};
    p.from_game = p.still = p.game_angle = true;
    p.nudge.by = {1, -2, 0, 0.5f, 0, -0.1f};
    p.picture = "gw042.jpg";
    p.taken = 1766966400.25;
    p.width = 64, p.height = 27;
    p.part = "dusk", p.hour = 20.5;
    p.sky = "Day", p.look = "In-game";
    p.on = {"Fog", "Terrain"};
    p.complete = true;
    p.first = {true, 1.5, -0.25, 0.1, 0, 2, 30, 48};
    return p;
}

} // namespace

CM_TEST(compare_pair, only_new_pictures_come) {
    Scratch s("new");
    write(s.at / "gw001.jpg", "old");
    cu::PictureFolder f(s.at);
    CHECK(f.there());
    CHECK(f.poll(0).empty());
    write(s.at / "notes.txt", "no picture");
    const double before = castlemist::world::unix_now();
    write(s.at / "gw002.bmp", bmp(16, 9));
    const auto got = wait(f);
    CHECK_EQ(got.size(), size_t{1});
    CHECK(got[0].path.filename() == "gw002.bmp");
    CHECK_EQ(got[0].bytes.size(), bmp(16, 9).size());
    CHECK_NEAR(got[0].time, before, 0.5);
    CHECK(f.poll(5).empty());   // once
    Sleep(100);
    CHECK(f.poll(6).empty());
}

CM_TEST(compare_pair, a_file_still_being_written_waits) {
    Scratch s("half");
    cu::PictureFolder f(s.at);
    const std::string all = bmp(64, 36);
    write(s.at / "gw001.bmp", all.substr(0, all.size() / 2));   // closed, but half
    for (int k = 0; k < 6; ++k) {
        CHECK(f.poll(k * 0.1).empty());
        Sleep(20);
    }
    {
        std::ofstream open(s.at / "gw001.bmp", std::ios::binary | std::ios::app);   // whole, but the game still has it
        open << all.substr(all.size() / 2) << std::flush;
        Sleep(50);
        CHECK(f.poll(1).empty());
    }
    const auto got = wait(f);
    CHECK_EQ(got.size(), size_t{1});
    CHECK_EQ(got[0].bytes.size(), all.size());
    Sleep(100);
    CHECK(f.poll(3).empty());   // its last write is no second picture
}

CM_TEST(compare_pair, a_file_never_finished_is_said) {
    Scratch s("never");
    cu::PictureFolder f(s.at);
    write(s.at / "gw001.jpg", "\xff\xd8\xff");
    Sleep(50);
    CHECK(f.poll(10).empty());
    CHECK(f.poll(10 + cu::kPictureGiveUp - 1).empty());
    const auto got = f.poll(10 + cu::kPictureGiveUp + 1);
    CHECK_EQ(got.size(), size_t{1});
    CHECK(got[0].bytes.empty());
    CHECK(f.poll(100).empty());
}

CM_TEST(compare_pair, the_games_folder_can_come_later) {
    Scratch s("later");
    const fs::path screens = s.at / "Screens";
    cu::PictureFolder f(screens);
    CHECK_FALSE(f.there());
    CHECK(f.poll(0).empty());
    fs::create_directories(screens);
    write(screens / "gw001.bmp", bmp(8, 8));
    CHECK_EQ(wait(f).size(), size_t{1});
    CHECK(f.there());
}

CM_TEST(compare_pair, a_pair_comes_back_as_it_was) {
    std::string error;
    const cu::ComparePair a = pair();
    const auto b = cu::parse_compare_pair(cu::compare_pair_text(a), error);
    CHECK(b.has_value());
    CHECK_EQ(b->map_name, a.map_name);
    CHECK_EQ(b->map_file, a.map_file);
    CHECK_EQ(b->map_id, a.map_id);
    for (int k = 0; k < 3; ++k) {
        CHECK_EQ(b->camera.pos[k], a.camera.pos[k]);
        CHECK_EQ(b->camera.dir[k], a.camera.dir[k]);
    }
    CHECK_EQ(b->camera.fov, a.camera.fov);
    CHECK(b->nudge.by == a.nudge.by);
    CHECK_EQ(b->taken, a.taken);
    CHECK_EQ(b->picture, a.picture);
    CHECK_EQ(b->part, a.part);
    CHECK_EQ(b->hour, a.hour);
    CHECK(b->from_game && b->still && b->game_angle && b->complete && !b->part_by_you && !b->just_started);
    CHECK(b->on == a.on);
    CHECK_EQ(b->app, a.app);
    CHECK(b->first.known);
    CHECK_EQ(b->first.right, 1.5);
    CHECK_FALSE(cu::parse_compare_pair("{\"other\":1}", error).has_value());
    CHECK_FALSE(error.empty());
    CHECK_FALSE(cu::parse_compare_pair("not json", error).has_value());
}

CM_TEST(compare_pair, saved_listed_and_opened_again) {
    Scratch s("save");
    const fs::path folder = s.at / "Castlemist" / "Compare";   // made when first saved
    const img::Image game = picture(64, 27, 10), ours = picture(64, 27, 200);
    fs::path first, second, again;
    CHECK_EQ(cu::save_compare_pair(folder, {}, pair(), game, ours, first), std::string());
    cu::ComparePair later = pair();
    CHECK_EQ(cu::save_compare_pair(folder, {}, later, game, ours, second), std::string());   // the same second: no file is lost
    CHECK(first != second);
    later.taken += 60;
    CHECK_EQ(cu::save_compare_pair(folder, second, later, ours, game, again), std::string());   // over itself
    write(folder / "other.json", "{}");
    const auto list = cu::list_compare_pairs(folder);
    CHECK_EQ(list.size(), size_t{2});
    CHECK_EQ(list[0].pair.taken, later.taken);   // newest first
    img::Image a, b;
    CHECK_EQ(cu::load_compare_pictures(list[1], a, b), std::string());
    CHECK_EQ(a.width, 64u);
    CHECK_EQ(a.height, 27u);
    CHECK(a.rgba == game.rgba);
    CHECK(b.rgba == ours.rgba);
    fs::path png = list[1].file;
    fs::remove(png.replace_extension(".png"));
    CHECK_FALSE(cu::load_compare_pictures(list[1], a, b).empty());
}

CM_TEST(compare_pair, a_nudge_and_back) {
    cu::CompareCamera c{{100, 200, -300}, {0, 1, 0}, 0.873f};   // north, level
    cu::CompareNudge n;
    CHECK(n.none());
    n.by = {5, 0, 0, 0, 0, 0};
    CHECK_NEAR(cu::nudged(c, n).pos[0], 105, 1e-3);   // its right is east
    n.by = {0, 5, 0, 0, 0, 0};
    CHECK_NEAR(cu::nudged(c, n).pos[2], -305, 1e-3);  // up is -Z
    n.by = {0, 0, 5, 0, 0, 0};
    CHECK_NEAR(cu::nudged(c, n).pos[1], 205, 1e-3);
    n.by = {0, 0, 0, 90, 0, 0};
    CHECK_NEAR(cu::nudged(c, n).dir[0], 1, 1e-5);     // turned right: east
    n.by = {0, 0, 0, 0, 30, 0};
    CHECK_NEAR(cu::nudged(c, n).dir[2], -0.5, 1e-5);  // tilted up
    n.by = {0, 0, 0, 0, 0, 1};
    CHECK_NEAR(cu::nudged(c, n).fov, 0.873 + 1 / 57.29578, 1e-5);
    n.by = {3, -4, 5, 6, -7, 0.5f};
    const cu::CompareNudge back = cu::nudge_between(c, cu::nudged(c, n));
    for (size_t k = 0; k < 6; ++k) CHECK_NEAR(back.by[k], n.by[k], 2e-3);
}

CM_TEST(compare_pair, one_shift_in_all_pictures_is_seen) {
    using Shift = std::array<double, 2>;
    const Shift limit = {0.3, 0.3};
    CHECK_FALSE(cu::steady_offset<2>({{2, 0}, {2, 0}}, limit).has_value());             // two are no proof
    const auto m = cu::steady_offset<2>({{2, 0}, {2.1, 0.1}, {1.9, -0.1}}, limit);
    CHECK(m.has_value());
    CHECK_NEAR((*m)[0], 2, 1e-9);
    CHECK_FALSE(cu::steady_offset<2>({{2, 0}, {-2, 0}, {2, 0}}, limit).has_value());    // they differ
    CHECK_FALSE(cu::steady_offset<2>({{0.1, 0}, {0.1, 0}, {0.1, 0}}, limit).has_value());   // nothing to see
}

CM_TEST(compare_pair, the_boxs_words) {
    const cm::CompareBox b = cm::compare_box(picture(10, 10, 200), picture(10, 10, 100), 0, 0, 1, 1);
    CHECK(b.game.find("red 200") == 0);
    CHECK(b.ours.find("red 100") == 0);
    CHECK(b.difference.find("red -100, green +0, blue +0.") == 0);
    CHECK(b.difference.find("darker") != std::string::npos);
    CHECK_EQ(b.game_colour >> 16, 200u);
    const cm::CompareBox same = cm::compare_box(picture(10, 10, 200), picture(10, 10, 200), 0, 0, 1, 1);
    CHECK(same.difference.find("Just as bright.") != std::string::npos);
}
