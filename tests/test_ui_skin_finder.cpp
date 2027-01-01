/// @file
/// @brief The dye helper's page Skins (ui/shell_skin_finder.h) without an archive: reading once, keeping, finding.

#include "test_framework.h"

#include "castlemist/ui/shell_skin_finder.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <thread>

namespace {

namespace rp = castlemist::ripper;
namespace fs = std::filesystem;
using castlemist::colour::Rgb8;
using castlemist::ui::shell::SkinFinder;

constexpr Rgb8 kRed{200, 20, 20}, kBlue{20, 40, 200};

struct World {
    fs::path dir = fs::temp_directory_path() / ("cm_skin_finder_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::string archive = "one";
    SkinFinder::Map map = SkinFinder::Map::Ready;
    uint32_t skins = 40;
    std::atomic<int> reads{0};
    std::atomic<uint32_t> hold_from{UINT32_MAX};   // skins from this one on wait
    int held = 0;
    uint32_t opened = 0, worn = 0;

    World() { fs::create_directories(dir); }
    ~World() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    // Skin n is red for n % 10 tenths, the rest blue; 5 and 6 look the same; 7 has no name; 9 is broken.
    SkinFinder::Host host() {
        SkinFinder::Host h;
        h.dat_path = [] { return std::string(); };
        h.archive = [this] { return archive; };
        h.kept = [this] { return dir / "skin_colors.bin"; };
        h.map = [this] { return map; };
        h.hold_map = [this] { ++held; };
        h.let_map_go = [this] { --held; };
        h.name = [](uint32_t s) { return s == 7 ? std::string() : (s % 2 ? "Odd Blade " : "Even Coat ") + std::to_string(s); };
        h.what = [](uint32_t s) { return std::string(s % 2 ? "Sword" : "Chest, heavy"); };
        h.kind = [](uint32_t s) { return s % 2 ? 2 : 1; };
        h.open = [this](uint32_t file) { opened = file; };
        h.list = [this](Gw2Dat*) {
            std::vector<rp::SkinPaint> out;
            for (uint32_t s = 1; s <= skins; ++s) {
                rp::SkinPaint p;
                p.skin = s;
                p.file = 1000 + (s == 6 ? 5 : s);
                out.push_back(p);
            }
            return out;
        };
        h.read = [this](Gw2Dat*, const rp::SkinPaint& p) {
            while (p.skin >= hold_from) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            ++reads;
            if (p.skin == 9) throw std::runtime_error("broken");
            rp::SkinColours c{p.skin, p.file, false, {}};
            const auto red = static_cast<uint8_t>(p.skin % 10 * 25.5 + 0.5);
            if (red) c.main.push_back({kRed, red});
            c.main.push_back({kBlue, static_cast<uint8_t>(255 - red)});
            return c;
        };
        h.wear = [this](uint32_t s) { return worn = s, s == 2 ? std::string("No.") : std::string(); };
        return h;
    }
};

bool read_all(SkinFinder& f) {
    for (int i = 0; i < 5000; ++i) {
        f.poll();
        if (f.progress() < 0) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

} // namespace

CM_TEST(skin_finder, reads_once_and_finds) {
    World w;
    {
        SkinFinder f(w.host());
        f.want(kRed);
        f.poll();
        CHECK_EQ(w.held, 0);   // the page is not on show: nothing is read
        f.show(true);
        CHECK(read_all(f));
        CHECK_EQ(w.reads.load(), 39);   // 5 and 6 are one look
        CHECK_EQ(w.held, 0);
        CHECK(f.empty_text().empty());
        CHECK(!f.found().empty() && f.found()[0].skin % 10 == 9);
        CHECK_EQ(f.found()[0].share, std::string("90%"));
        for (const auto& s : f.found()) CHECK(s.skin != 7 && s.skin != 9);
        f.set_kind(1);
        CHECK(!f.found().empty() && f.found()[0].skin % 10 == 8 && f.found()[0].fixed);
        f.search("coat 28");
        f.poll();
        CHECK_EQ(f.found_in_all(), size_t{1});
        f.search("nothing like it");
        f.poll();
        CHECK_EQ(f.empty_text(), std::string("No skin with that name has this color."));
        f.set_kind(0);
        f.search("7");   // by its number, without a name; the others have it in theirs
        f.poll();
        CHECK_EQ(f.found_in_all(), size_t{4});
        CHECK(!f.found().empty() && f.found()[0].name == "Skin 7");
        f.open(0);
        CHECK_EQ(w.opened, 1007u);
        f.wear(0);
        CHECK_EQ(w.worn, 7u);
        CHECK_EQ(f.status(), std::string("Putting on Skin 7."));
        f.want(std::nullopt);
        f.poll();
        CHECK(f.found().empty() && f.empty_text().starts_with("Pick a color"));
    }
    SkinFinder again(w.host());
    again.want(kBlue);
    again.show(true);
    CHECK(read_all(again));
    CHECK_EQ(w.reads.load(), 39);   // from the file
    CHECK_FALSE(again.found().empty());
    // Another archive: read anew.
    w.archive = "two";
    again.poll();
    CHECK(read_all(again));
    CHECK_EQ(w.reads.load(), 78);
}

CM_TEST(skin_finder, closed_while_it_reads_it_goes_on_from_there) {
    World w;
    w.hold_from = 21;
    {
        SkinFinder f(w.host());
        f.want(kRed);
        f.show(true);
        for (int i = 0; i < 5000 && w.reads < 19; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        f.poll();
        CHECK(f.progress() >= 0);
        CHECK(w.held == 1);
        w.hold_from = UINT32_MAX;   // else the ones on their way never end
    }
    CHECK_EQ(w.held, 0);
    const int before = w.reads;
    CHECK(before >= 19);
    SkinFinder f(w.host());
    f.want(kRed);
    f.show(true);
    CHECK(read_all(f));
    CHECK_EQ(w.reads.load(), 39);   // none twice
}

CM_TEST(skin_finder, says_why_there_is_no_list) {
    World w;
    w.map = SkinFinder::Map::None;
    SkinFinder f(w.host());
    f.want(kRed);
    f.show(true);
    CHECK(f.empty_text().find("index") != std::string::npos);
    w.map = SkinFinder::Map::Coming;
    f.poll();
    CHECK(f.empty_text().find("item data") != std::string::npos);
    CHECK_EQ(w.held, 0);
    w.map = SkinFinder::Map::Ready;
    f.poll();
    CHECK(read_all(f));
    CHECK_FALSE(f.found().empty());

    World bad;
    SkinFinder::Host h = bad.host();
    h.list = [](Gw2Dat*) -> std::vector<rp::SkinPaint> { throw std::runtime_error("no table"); };
    SkinFinder g(h);
    g.want(kRed);
    g.show(true);
    CHECK(read_all(g));
    CHECK(g.empty_text().find("no table") != std::string::npos);
    CHECK_EQ(bad.held, 0);
}
