/// @file
/// @brief Tools > Search by picture (castlemist/ui/shell_picture_search.h) over a made-up archive.

#include "test_framework.h"

#include "picture_search_fixture.h"
#include "castlemist/ui/shell_picture_search.h"
#include "castlemist/ui/shell_windows.h"

#include <windows.h>

namespace {
using namespace cm_test_picture;
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = PictureSearchTool;
using State = Tool::State;

bool pump_until(const std::function<bool()>& done, int budget_ms = 20000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}
bool settled(const Tool& t) {
    return pump_until([&] { return t.state() != State::Reading && t.state() != State::Scanning && !t.reading_picture() && !t.searching(); });
}

// A 24-bit BMP.
std::vector<uint8_t> bmp(const PicturePixels& p) {
    const size_t line = (static_cast<size_t>(p.width) * 3 + 3) / 4 * 4;
    std::vector<uint8_t> out(54 + line * static_cast<size_t>(p.height));
    const auto put = [&](size_t at, uint32_t v) { std::memcpy(&out[at], &v, 4); };
    out[0] = 'B', out[1] = 'M';
    put(2, static_cast<uint32_t>(out.size()));
    put(10, 54), put(14, 40), put(18, static_cast<uint32_t>(p.width)), put(22, static_cast<uint32_t>(p.height)), put(26, 1 | 24 << 16);
    for (int y = 0; y < p.height; ++y)
        for (int x = 0; x < p.width; ++x)
            for (int c = 0; c < 3; ++c)
                out[54 + static_cast<size_t>(p.height - 1 - y) * line + static_cast<size_t>(x) * 3 + c] = p.rgba[(static_cast<size_t>(y) * p.width + x) * 4 + 2 - c];
    return out;
}

// Pictures 1 to 30; 31 is picture 5 again, larger; 32 a normal map.
struct App {
    Archive a;
    PicturePrints none;
    DescribeInput in;
    uint64_t archive = 1, index = 1;
    std::string revision = "one";
    bool open = true;
    std::atomic<int> reads{0};
    std::vector<uint32_t> opened;

    App() {
        for (uint32_t i = 1; i <= 30; ++i) a.put(Archive::texture(spots(i, 64, 64)));
        a.put(Archive::texture(spots(5, 128, 128)));
        a.put(Archive::texture(spots(40, 64, 64), "3DCX"));
        in = a.input(none, &reads);
    }
    fs::path file() const { return a.root / "prints.bin"; }
    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [this] { return open ? a.dat.string() : std::string(); };
        h.archive = [this] { return archive; };
        h.revision = [this] { return revision; };
        h.index = [this] { return index; };
        h.entries = [this] {
            SharedList<MftData> entries;
            entries = a.entries;
            return entries;
        };
        h.textures = [this] { return a.textures; };
        h.file = [this] { return file(); };
        h.file_ids = [](uint32_t base) { return std::vector<uint32_t>{base * 100}; };
        h.name = [](uint32_t base, bool) {
            RowName n;
            if (base == 5) n.text = "Bolt";
            if (base == 7) n.text = "Oak", n.guess = true;
            return n;
        };
        h.belongs = [](const std::vector<uint32_t>& files, bool&) {
            std::vector<std::string> out;
            for (uint32_t f : files)
                if (f == 500) out.push_back("Item: Bolt");
            return out;
        };
        h.decode = in.decode;
        h.open = [this](uint32_t base) { opened.push_back(base); };
        return h;
    }
};
} // namespace

CM_TEST(ui_picture_search, asks_first_then_finds_and_says_what_it_is) {
    App app;
    Tool t(app.host());
    t.start();
    CHECK(settled(t));
    CHECK(t.state() == State::Ask);
    CHECK_EQ(app.reads.load(), 0);   // nothing begins by itself
    CHECK(t.prints_line().find("less than a minute") != std::string::npos);
    t.open_bytes(bmp(spots(5, 90, 90)));
    CHECK(settled(t));
    CHECK(t.has_picture());
    CHECK(t.picture_line() == "90 x 90");
    CHECK_EQ(t.count(), size_t{0});

    t.scan();
    CHECK(t.state() == State::Scanning);
    CHECK(settled(t));   // and it looks for the picture that was open
    CHECK(t.state() == State::Ready);
    CHECK_EQ(t.missing(), size_t{0});
    CHECK(t.prints_line().empty());
    CHECK(fs::exists(app.file()));
    CHECK_EQ(t.same_count(), size_t{1});
    CHECK(t.answer_line() == "This is most likely it.");
    const Tool::Card c = t.card(0);
    CHECK(c.name == "Bolt");
    CHECK(c.size == "128 x 128, DXT5");
    CHECK(c.files == "2 files");
    CHECK(c.same);
    CHECK_EQ(t.picked().card, 0);
    CHECK(t.picked().belongs == std::vector<std::string>{"Item: Bolt"});
    CHECK_EQ(t.picked().files.size(), size_t{2});
    CHECK(t.picked().files[0].id == "File 3100");
    t.open();
    t.open(1);
    t.open(2);
    CHECK(app.opened == (std::vector<uint32_t>{31, 5}));

    // Its small picture comes a moment later.
    CHECK(!t.small_picture(0, 90));
    size_t told = 99;
    t.on_card = [&](size_t at) { told = at; };
    CHECK(pump_until([&] { return told == 0; }));
    CHECK(t.small_picture(0, 90));
    CHECK_EQ(t.small_picture(0, 90)->w, 90);
    // On a screen of another scale it is read again, as large as it is drawn there.
    told = 99;
    CHECK(!t.small_picture(0, 60));
    CHECK(pump_until([&] { return told == 0; }));
    CHECK_EQ(t.small_picture(0, 60)->w, 60);
    t.on_card = {};

    // Another window: nothing is read again.
    const int had = app.reads;
    Tool again(app.host());
    again.start();
    CHECK(settled(again));
    CHECK(again.state() == State::Ready);
    CHECK_EQ(app.reads.load(), had);
}

CM_TEST(ui_picture_search, the_box_picks_a_part) {
    App app;
    Tool t(app.host());
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(settled(t));
    // Picture 9 in a corner of something else.
    const PicturePixels nine = spots(9, 60, 60);
    PicturePixels screen = changed(flat(400, 300, 30), [](int x, int y, uint8_t* c) { c[0] = static_cast<uint8_t>((x * 7 + y * 3) % 256); });
    for (int y = 0; y < 60; ++y)
        for (int x = 0; x < 60; ++x) std::copy_n(&nine.rgba[(static_cast<size_t>(y) * 60 + x) * 4], 4, &screen.rgba[((static_cast<size_t>(y) + 200) * 400 + x + 300) * 4]);
    t.open_bytes(bmp(screen));
    CHECK(settled(t));
    CHECK_EQ(t.same_count(), size_t{0});
    CHECK_EQ(t.picked().card, -1);
    t.set_crop({0.75, 200.0 / 300, 0.9, 260.0 / 300});
    CHECK(t.picture_line() == "400 x 300, the box is 60 x 60");
    CHECK(pump_until([&] { return t.same_count() == 1; }));
    CHECK(t.picked().files.at(0).id == "File 900");
    // Another picture has no box yet.
    t.open_bytes(bmp(flat(50, 40, 10)));
    CHECK(settled(t));
    CHECK(t.crop() == CropBox{});
    CHECK(t.answer_line() == "There is only one color here. Pick a part with more to see.");
    t.close_picture();
    CHECK(!t.has_picture());
    CHECK(t.answer_line().empty());
}

CM_TEST(ui_picture_search, a_file_that_is_no_picture_changes_nothing) {
    App app;
    Tool t(app.host());
    t.start();
    CHECK(settled(t));
    t.open_bytes(bmp(spots(5, 90, 90)));
    CHECK(settled(t));
    std::vector<uint8_t> cut = bmp(spots(6, 90, 90));
    cut.resize(20);
    for (const std::vector<uint8_t>& bad : {std::vector<uint8_t>{}, std::vector<uint8_t>(500, 0xEE), cut, std::vector<uint8_t>{0x89, 'P', 'N', 'G', 13, 10, 26, 10}}) {
        t.open_bytes(bad);
        CHECK(settled(t));
        CHECK(t.picture_line() == "Castlemist cannot read this picture.");
        CHECK_EQ(t.picture().width, 90);
    }
    t.open_file((app.a.root / "not there.png").wstring());
    CHECK(settled(t));
    CHECK(t.picture_line() == "Castlemist cannot read this picture.");
    // A huge one is made smaller.
    std::string error;
    const PicturePixels big = read_picture(bmp(flat(9000, 300, 90)), error);
    CHECK(error.empty());
    CHECK_EQ(big.width, kPictureKept);
    t.open_bytes(bmp(spots(5, 3000, 1500)));
    CHECK(settled(t));
    CHECK(t.picture_line() == "3000 x 1500");
}

CM_TEST(ui_picture_search, a_texture_of_the_archive_finds_its_like) {
    App app;
    Tool t(app.host());
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(settled(t));
    t.like(5);
    CHECK(settled(t));
    CHECK_EQ(t.same_count(), size_t{1});
    CHECK_EQ(t.picked().files.size(), size_t{2});
    CHECK(t.answer_line() == (t.count() == 1 ? "Nothing else in the game looks like this." : "This one, and what looks a little like it."));
    t.like(32);
    CHECK(settled(t));
    CHECK(t.answer_line() == "This file is a normal map or a mask. Castlemist does not compare those.");
    t.like(4000);
    CHECK(settled(t));
    // Another archive: a texture of the old one is no picture any more.
    ++app.archive;
    CHECK(pump_until([&] { return !t.has_picture(); }));
}

CM_TEST(ui_picture_search, stop_keeps_what_was_read_and_an_update_reads_the_rest) {
    App app;
    std::atomic<bool> hold{true};
    Tool::Host h = app.host();
    h.decode = [&app, &hold](std::vector<uint8_t> f, int side, PicturePixels& out) {
        const int n = app.reads;
        for (int i = 0; n >= 8 && hold && i < 5000; ++i) Sleep(2);
        return app.in.decode(std::move(f), side, out);
    };
    Tool t(std::move(h));
    t.start();
    CHECK(settled(t));
    t.scan();
    CHECK(pump_until([&] { return app.reads >= 8; }));
    t.stop();
    hold = false;
    CHECK(settled(t));
    CHECK(t.state() == State::Ready);
    CHECK(t.missing() > 0);
    CHECK(t.missing() < 25);
    CHECK(t.prints_line().find("not read yet") != std::string::npos);
    const int had = app.reads;
    const size_t left = t.missing();
    t.scan();
    CHECK(settled(t));
    CHECK_EQ(t.missing(), size_t{0});
    CHECK(static_cast<size_t>(app.reads - had) <= left);

    // The game was updated.
    app.a.put(Archive::texture(spots(50, 64, 64)), 3);
    app.a.put(Archive::texture(spots(51, 64, 64)));
    app.a.input(app.none);   // writes the archive
    app.revision = "two";
    ++app.archive;
    ++app.index;
    CHECK(pump_until([&] { return t.missing() == 2 && t.state() == State::Ready; }));
    const int before = app.reads;
    t.scan();
    CHECK(settled(t));
    CHECK_EQ(app.reads - before, 2);
    t.open_bytes(bmp(spots(51, 80, 80)));
    CHECK(settled(t));
    CHECK(t.picked().files.at(0).id == "File 3300");
}

CM_TEST(ui_picture_search, says_what_is_missing) {
    App app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK(t.state() == State::NoArchive);
    CHECK_EQ(t.prints_line(), castlemist::ui::shell::needs_dat());
    app.index = 0;
    app.open = true;
    t.start();
    CHECK(t.state() == State::NoIndex);
    t.scan();
    CHECK(t.state() == State::NoIndex);
    // A picture can be opened before that; there is just nothing to compare it with.
    t.open_bytes(bmp(spots(5, 90, 90)));
    CHECK(settled(t));
    CHECK(t.has_picture());
    CHECK(t.answer_line().empty());
    CHECK(about_reading(1000) == "less than a minute");
    CHECK(about_reading(uint64_t{50} << 30).find(" to ") != std::string::npos);
}
