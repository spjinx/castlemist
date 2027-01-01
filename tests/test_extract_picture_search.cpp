/// @file
/// @brief Search by picture (castlemist/extract/picture_search.h), over made-up pictures and a made-up archive.

#include "test_framework.h"

#include "picture_search_fixture.h"
#include "castlemist/extract/picture_search.h"
#include "castlemist/format/sdk_image.h"

#include <limits>

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

namespace {
namespace fs = std::filesystem;
using namespace castlemist::extract;
using namespace cm_test_picture;
using castlemist::img::PictureView;
using State = PictureAnswer::State;

PicturePixels as_jpeg(const PicturePixels& p, int quality) {
    std::vector<uint8_t> file;
    stbi_write_jpg_to_func([](void* to, void* data, int n) {
        const auto* b = static_cast<const uint8_t*>(data);
        static_cast<std::vector<uint8_t>*>(to)->insert(static_cast<std::vector<uint8_t>*>(to)->end(), b, b + n);
    }, &file, p.width, p.height, 4, p.rgba.data(), quality);
    const auto back = castlemist::img::decode(file.data(), file.size());
    CHECK(back.has_value());
    return {static_cast<int>(back->width), static_cast<int>(back->height), back->rgba};
}

int apart(const PicturePrint& a, const PicturePrint& b) {
    int most = 0;
    for (int i = 0; i < kPrintColours; ++i) most = std::max(most, std::abs(a.rgb[i] - b.rgb[i]));
    return most;
}

PicturePrints::Row row_of(uint32_t base, const PicturePixels& p) {
    PicturePrints::Row r;
    r.base = base;
    r.width = static_cast<uint16_t>(p.width);
    r.height = static_cast<uint16_t>(p.height);
    r.state = PrintState::Ready;
    return r;
}
// 1 to 400: spots of that number, every third of them round.
bool is_round(uint32_t number) { return number % 3 == 0; }
const PicturePrints& many() {
    static const PicturePrints made = [] {
        PicturePrints p;
        for (uint32_t i = 1; i <= 400; ++i) {
            const PicturePixels px = spots(i, 64, 64, is_round(i));
            p.add(row_of(i, px), describe_picture(px.view()));
        }
        p.sort();
        return p;
    }();
    return made;
}
// The first texture for @p p. 0: there is none, or it should be @p sure and is not.
uint32_t first(const PicturePixels& p, bool sure = true) {
    const PictureAnswer a = find_picture(many(), p.view());
    return a.groups.empty() || (sure && !a.sure) ? 0 : many().rows[a.groups[0].files[0].row].base;
}
} // namespace

CM_TEST(picture_search, a_picture_is_the_same_in_another_size) {
    const PicturePrint a = describe_picture(spots(5, 256, 256).view());
    CHECK(!a.one_colour);
    CHECK(!a.see_through);
    for (auto [w, h] : {std::pair{64, 64}, {100, 100}, {17, 23}, {512, 128}}) CHECK(apart(a, describe_picture(spots(5, w, h).view())) <= 6);
    CHECK(apart(a, describe_picture(spots(6, 256, 256).view())) > 40);
    // Smaller than the grid, and the least there is.
    CHECK(!describe_picture(spots(5, 4, 4).view()).one_colour);
    CHECK(describe_picture(spots(5, 1, 1).view()).one_colour);
    CHECK(describe_picture({}).one_colour);
}

CM_TEST(picture_search, a_grid_cell_is_the_mean_of_its_pixels) {
    // 12 wide: a cell is one pixel and a half.
    const PicturePixels p = changed(flat(12, 8, 0), [](int x, int, uint8_t* c) { c[0] = static_cast<uint8_t>(x * 20); });
    const PicturePrint a = describe_picture(p.view());
    CHECK_EQ(int(a.rgb[0]), 7);     // (0 + 20 / 2) / 1.5
    CHECK_EQ(int(a.rgb[1]), 33);    // (20 / 2 + 40) / 1.5
    CHECK_EQ(int(a.rgb[63]), 213);  // (200 / 2 + 220) / 1.5
    CHECK_EQ(int(a.rgb[64]), 0);
}

CM_TEST(picture_search, finds_it_smaller_as_a_jpeg_darker_and_cut) {
    for (uint32_t n : {7u, 31u, 100u, 250u}) {
        const PicturePixels p = spots(n, 200, 200);
        CHECK_EQ(first(p), n);
        CHECK_EQ(first(spots(n, 40, 40)), n);
        CHECK_EQ(first(as_jpeg(p, 40)), n);
        CHECK_EQ(first(changed(p, [](int, int, uint8_t* c) { for (int k = 0; k < 3; ++k) c[k] = static_cast<uint8_t>(c[k] * 0.6); })), n);
        CHECK_EQ(first(crop_picture(p.view(), {0.04, 0.05, 0.97, 0.96})), n);
        // A frame and a number in the corner, as the game draws them.
        CHECK_EQ(first(changed(p, [](int x, int y, uint8_t* c) {
            if (x < 8 || y < 8 || x >= 192 || y >= 192) c[0] = 200, c[1] = 160, c[2] = 20;
            if (x > 135 && y > 155 && (x / 6 + y / 6) % 2) c[0] = c[1] = c[2] = 255;
        }), false), n);
    }
}

CM_TEST(picture_search, sees_through_to_any_background) {
    for (uint32_t n : {9u, 30u, 99u}) {
        CHECK(is_round(n));
        const PicturePixels p = spots(n, 128, 128, true);
        CHECK(describe_picture(p.view()).see_through);
        CHECK_EQ(first(p), n);
        for (int ground : {0, 90, 255})
            CHECK_EQ(first(changed(p, [&](int, int, uint8_t* c) {
                if (!c[3]) c[0] = static_cast<uint8_t>(ground), c[1] = static_cast<uint8_t>(255 - ground), c[2] = 40, c[3] = 255;
            })), n);
    }
    // White, known by its shape only: another shape is no find.
    PicturePrints signs;
    const auto sign = [](int corner) { return changed(flat(64, 64, 255), [corner](int x, int y, uint8_t* c) { c[3] = (corner ? x + y < 50 : std::hypot(x - 32, y - 32) < 20) ? 255 : 0; }); };
    signs.add(row_of(1, sign(0)), describe_picture(sign(0).view()));
    signs.add(row_of(2, sign(1)), describe_picture(sign(1).view()));
    const PictureAnswer a = find_picture(signs, sign(1).view());
    CHECK_EQ(a.sure, size_t{1});
    CHECK_EQ(signs.rows[a.groups[0].files[0].row].base, 2u);
    // Empty all over: the colours are the picture.
    const PicturePixels no_alpha = changed(spots(4, 64, 64), [](int, int, uint8_t* c) { c[3] = 0; });
    CHECK(!describe_picture(no_alpha.view()).see_through);
    CHECK_EQ(first(no_alpha), 4u);
}

CM_TEST(picture_search, says_when_nothing_is_like_it) {
    CHECK(find_picture({}, spots(1, 64, 64).view()).state == State::NoPrints);
    CHECK(find_picture(many(), flat(300, 200, 90).view()).state == State::OneColour);
    CHECK(find_picture(many(), {}).state == State::OneColour);
    // A chessboard: spots are never like it.
    const PicturePixels board = changed(flat(256, 256, 0), [](int x, int y, uint8_t* c) { c[0] = c[1] = c[2] = (x / 32 + y / 32) % 2 ? 255 : 0; });
    const PictureAnswer a = find_picture(many(), board.view());
    CHECK(a.state == State::Nothing);
    CHECK(a.groups.empty());
    CHECK_EQ(a.compared, size_t{400});
    const std::atomic<bool> stop{true};
    CHECK(find_picture(many(), spots(1, 64, 64).view(), 60, &stop).state == State::Stopped);
    CHECK_EQ(alike_percent(true, 0), 100);
    CHECK_EQ(alike_percent(false, 1000), 0);
    CHECK(alike_percent(true, kLikePicture) > alike_percent(false, 0));
}

CM_TEST(picture_search, one_picture_in_more_files_is_one_group) {
    PicturePrints p;
    const auto add = [&](uint32_t base, const PicturePixels& px, const char* format) {
        PicturePrints::Row r = row_of(base, px);
        std::copy_n(format, 4, r.format.begin());
        p.add(r, describe_picture(px.view()));
    };
    add(10, spots(1, 64, 64), "DXT1");
    add(4, spots(1, 256, 256), "DXT5");
    add(7, as_jpeg(spots(1, 128, 128), 70), "JPEG");
    add(8, spots(1, 256, 128), "DXT5");                 // another shape
    add(9, changed(spots(1, 64, 64), [](int x, int y, uint8_t* c) { if (x > 44 && y > 44) c[0] = c[1] = c[2] = 255; }), "DXT5");   // a mark on it
    add(11, spots(2, 64, 64), "DXT5");
    p.sort();
    const PictureAnswer a = find_picture(p, spots(1, 100, 100).view());
    CHECK(a.state == State::Found);
    CHECK_EQ(a.groups.size(), size_t{3});
    std::vector<uint32_t> bases;
    for (const PictureHit& h : a.groups[0].files) bases.push_back(p.rows[h.row].base);
    CHECK(bases == (std::vector<uint32_t>{4, 7, 10}));   // the largest first
    CHECK_EQ(find_picture(p, spots(1, 100, 100).view(), 2).groups.size(), size_t{2});
}

CM_TEST(picture_search, a_crop_stays_inside) {
    const PicturePixels p = changed(flat(10, 6, 0), [](int x, int y, uint8_t* c) { c[0] = static_cast<uint8_t>(x), c[1] = static_cast<uint8_t>(y); });
    const auto is = [&](const CropBox& box, int x, int y, int w, int h) {
        const PicturePixels c = crop_picture(p.view(), box);
        CHECK_EQ(c.width, w);
        CHECK_EQ(c.height, h);
        CHECK_EQ(c.rgba.size(), static_cast<size_t>(w * h * 4));
        CHECK_EQ(int(c.rgba[0]), x);
        CHECK_EQ(int(c.rgba[1]), y);
        CHECK_EQ(int(c.rgba[c.rgba.size() - 4]), x + w - 1);
        CHECK_EQ(int(c.rgba[c.rgba.size() - 3]), y + h - 1);
    };
    is({}, 0, 0, 10, 6);
    is({0.2, 0.5, 0.7, 1}, 2, 3, 5, 3);
    is({0.7, 1, 0.2, 0.5}, 2, 3, 5, 3);   // the other two corners
    is({-3, -1, 9, 4}, 0, 0, 10, 6);
    is({0.5, 0.5, 0.5, 0.5}, 5, 3, 1, 1);
    is({1, 1, 1, 1}, 9, 5, 1, 1);
    const double none = std::numeric_limits<double>::quiet_NaN();
    CHECK(!crop_picture(p.view(), {none, 0.5, none, none}).rgba.empty());
    CHECK(crop_picture({}, {}).rgba.empty());
}

CM_TEST(picture_search, a_wide_and_a_huge_picture_work) {
    CHECK(find_picture(many(), spots(3, 5000, 3).view()).state != State::Stopped);
    CHECK_EQ(first(spots(7, 3000, 3000)), 7u);
}

CM_TEST(picture_search, describes_an_archive_and_reads_only_what_changed) {
    Archive a;
    for (uint32_t i = 1; i <= 40; ++i) a.put(Archive::texture(spots(i, 128, 128)));   // 64 KB: the head is a part of it
    a.put(Archive::texture(spots(50, 128, 128), "3DCX"));
    a.put(Archive::texture(flat(32, 32, 7)));
    a.put({'A', 'T', 'E', 'X', 'D', 'X', 'T', '1', 9, 9, 9, 9});   // cut off
    a.put({1});
    a.textures.push_back(999);   // the index knows it, the archive does not

    std::atomic<int> reads{0};
    std::atomic<bool> stop{false};
    std::string error;
    PicturePrints p;
    DescribeInput in = a.input(p, &reads);
    CHECK_EQ(in.todo.size(), size_t{44});
    CHECK(describe_archive(in, p, stop, error, {}, 3));
    CHECK_EQ(p.rows.size(), size_t{44});
    CHECK_EQ(p.ready(), size_t{40});
    CHECK_EQ(reads.load(), 43);   // the normal map is known by its head
    CHECK(p.find(41)->state == PrintState::LeftOut);
    CHECK(p.find(42)->state == PrintState::OneColour);
    CHECK(p.find(43)->state == PrintState::Unreadable);
    CHECK(p.find(44)->state == PrintState::Unreadable);
    CHECK_EQ(p.find(5)->width, uint16_t{128});
    CHECK(std::string(p.find(5)->format.data()) == "DXT5");
    CHECK(!p.find(999));
    CHECK_EQ(p.rows[find_picture(p, spots(17, 90, 90).view()).groups.at(0).files[0].row].base, 17u);

    // Kept, and read again.
    p.archive = "one";
    const fs::path file = a.root / "prints.bin";
    CHECK(save_picture_prints(p, file, error));
    PicturePrints q;
    CHECK(load_picture_prints(q, file));
    CHECK(q.rows == p.rows);
    CHECK(q.colours == p.colours);
    CHECK(q.see_through == p.see_through);
    CHECK(q.archive == "one");
    CHECK(keep_current(q, a.entries, a.textures).empty());

    // The game was updated: one file is another, one is new, one is gone.
    a.put(Archive::texture(spots(70, 64, 64)), 5);
    a.put(Archive::texture(spots(71, 64, 64)));
    std::erase(a.textures, 9u);
    reads = 0;
    in = a.input(q, &reads);
    CHECK(in.todo == (std::vector<uint32_t>{5, 45}));
    CHECK(!q.find(5) && !q.find(9));
    CHECK_EQ(q.rows.size(), size_t{42});
    CHECK(describe_archive(in, q, stop, error));
    CHECK_EQ(reads.load(), 2);
    for (auto [number, base] : {std::pair{70u, 5u}, {71u, 45u}, {17u, 17u}, {40u, 40u}})
        CHECK_EQ(q.rows[find_picture(q, spots(number, 90, 90).view()).groups.at(0).files[0].row].base, base);
}

CM_TEST(picture_search, goes_on_where_it_was_stopped) {
    Archive a;
    for (uint32_t i = 1; i <= 60; ++i) a.put(Archive::texture(spots(i, 32, 32, is_round(i))));
    PicturePrints p;
    std::string error;
    std::atomic<bool> stop{false};
    std::atomic<int> reads{0};
    DescribeInput in = a.input(p);
    const auto whole = in.decode;
    in.decode = [&](std::vector<uint8_t> f, int side, PicturePixels& out) {
        if (++reads == 20) stop = true;
        return whole(std::move(f), side, out);
    };
    CHECK(!describe_archive(in, p, stop, error, {}, 2));
    CHECK(error.empty());
    CHECK(p.rows.size() >= 20 && p.rows.size() <= 21);
    const size_t had = p.rows.size();
    CHECK(save_picture_prints(p, a.root / "prints.bin", error));
    PicturePrints q;
    CHECK(load_picture_prints(q, a.root / "prints.bin"));
    stop = false;
    reads = 0;
    std::string unsaved;
    size_t told = 0;
    CHECK(describe_and_keep(a.input(q, &reads), q, a.root / "prints.bin", stop, error, unsaved, [&](size_t done, size_t) { told = std::max(told, done); }));
    CHECK_EQ(static_cast<size_t>(reads.load()), 60 - had);
    CHECK(unsaved.empty());
    CHECK_EQ(told, 60 - had);
    CHECK(load_picture_prints(p, a.root / "prints.bin"));
    CHECK(p.rows == q.rows);
    CHECK_EQ(q.ready(), size_t{60});
    for (uint32_t i = 1; i <= 60; ++i) {
        const PicturePrint d = describe_picture(spots(i, 32, 32, is_round(i)).view());
        const PicturePrints::Row* r = q.find(i);
        CHECK(std::equal(d.rgb.begin(), d.rgb.end(), &q.colours[size_t{r->at} * kPrintColours]));
        CHECK_EQ(r->empty_at != PicturePrints::kNone, is_round(i));
        if (is_round(i)) CHECK(std::equal(d.over.begin(), d.over.end(), &q.see_through[size_t{r->empty_at} * (kPrintColours + kPrintCells)]));
    }
}

CM_TEST(picture_search, a_damaged_or_old_file_is_not_used) {
    Archive a;
    PicturePrints p, q;
    for (uint32_t i = 1; i <= 9; ++i) {
        const PicturePixels px = spots(i, 32, 32, is_round(i));
        p.add(row_of(i, px), describe_picture(px.view()));
    }
    std::string error;
    const fs::path file = a.root / "prints.bin";
    CHECK(!load_picture_prints(q, file));
    CHECK(save_picture_prints(p, file, error));
    std::ifstream in(file, std::ios::binary);
    const std::string good{std::istreambuf_iterator<char>(in), {}};
    in.close();
    const auto loads = [&](const std::string& bytes) {
        std::ofstream(file, std::ios::binary).write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        return load_picture_prints(q, file);
    };
    CHECK(loads(good));
    CHECK_EQ(q.ready(), size_t{9});
    for (size_t at : {size_t{0}, size_t{8}, size_t{12}, size_t{17}, size_t{22}, size_t{60}, good.size() - 1}) {
        std::string bad = good;
        bad[at] = static_cast<char>(bad[at] ^ 0x41);
        CHECK(!loads(bad));
        CHECK(q.rows.empty());
    }
    CHECK(!loads(good.substr(0, good.size() - 5)));
    CHECK(!loads(good + "x"));
    CHECK(!loads(""));
    // No archive.
    std::atomic<bool> stop{false};
    DescribeInput none;
    none.dat_path = (a.root / "none.dat").string();
    CHECK(!describe_archive(none, q, stop, error));
    CHECK(!error.empty());
}
