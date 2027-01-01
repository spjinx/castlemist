// What the app says of the game's paged pictures (castlemist/ui/shell_map_pictures.h), and how the
// viewer's buttons draw one whose alpha is water. Hand-made rows, no archive.

#include "test_framework.h"

#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_map_pictures.h"
#include "castlemist/ui/shell_paged.h"

#include <array>
#include <memory>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace sh = castlemist::ui::shell;

namespace {

fmt::MapPictures sample() {
    std::vector<fmt::MapPicture> v(3);
    v[0].file = 10;
    v[0].name = "Tyria (Surface), explored, zoom 1";
    v[1].file = 20;
    v[1].kind = fmt::MapPictureKind::Inside;
    v[1].name = "Inside a building, Divinity's Reach, floor 2";
    v[2].file = 30;
    v[2].kind = fmt::MapPictureKind::Unexplored;
    v[2].name = "World map, not explored, zoom 3";
    v[2].uses = 131;
    return fmt::MapPictures(std::move(v), {{501, 10}, {502, 20}});
}

using Px = std::array<uint8_t, 4>;
Px drawn(unsigned channels, Px p) {
    sh::ImagePixels im;
    im.width = im.height = 1;
    im.rgba = std::make_shared<std::vector<uint8_t>>(p.begin(), p.end());
    Px one{}, other{};
    sh::image_compose(im, channels, 0, one.data());
    sh::paged_compose(p.data(), 1, channels, other.data());
    CHECK(one == other);   // a small picture and a large map's pieces look the same
    return one;
}

} // namespace

CM_TEST(shell_map_pictures, names_and_notes) {
    const fmt::MapPictures m = sample();
    CHECK_EQ(sh::map_picture_row_name(m, {9, 10}), std::string("Tyria (Surface), explored, zoom 1"));
    CHECK_EQ(sh::map_picture_row_name(m, {30}), std::string("World map, not explored, zoom 3  (+130)"));
    CHECK_EQ(sh::map_picture_row_name(m, {501}), std::string());   // a page keeps its own name, or none
    CHECK_EQ(sh::map_picture_note(m, {20}), std::string("Inside a building, Divinity's Reach, floor 2"));
    CHECK_EQ(sh::map_picture_note(m, {501}), std::string("a page of Tyria (Surface), explored, zoom 1"));
    CHECK_EQ(sh::map_picture_note(m, {7}), std::string());
    CHECK(sh::map_picture_water(m, {10}) && sh::map_picture_water(m, {501}));
    CHECK(!sh::map_picture_water(m, {20}) && !sh::map_picture_water(m, {502}) && !sh::map_picture_water(m, {30}) && !sh::map_picture_water(m, {}));
    CHECK(sh::map_pictures_matching(m, [](const std::string& n) { return n.find("Divinity") != std::string::npos; }) == std::vector<uint32_t>{20});
}

CM_TEST(shell_map_pictures, the_viewers_buttons_on_water) {
    const Px land{200, 100, 50, 0}, deep{200, 100, 50, 255};
    CHECK(sh::map_game_water());   // on at every start
    const unsigned game = sh::kImageAll | sh::image_water_bits(true);
    CHECK(drawn(game, land) == (Px{200, 100, 50, 255}));
    CHECK(drawn(game, deep) == (Px{12, 63, 53, 255}));
    CHECK(drawn(sh::kImageR | sh::image_water_bits(true), deep) == (Px{12, 12, 12, 255}));    // the red of what is on show
    CHECK(drawn(sh::kImageA | sh::image_water_bits(true), deep) == (Px{255, 255, 255, 255}));  // the depth itself
    CHECK(drawn(sh::kImageA | sh::image_water_bits(true), land) == (Px{0, 0, 0, 255}));
    CHECK_EQ(sh::image_water_bits(false), 0u);
    CHECK(drawn(sh::kImageAll, land) == land);   // any other picture stays see-through

    sh::set_map_game_water(false);
    const unsigned stored = sh::kImageAll | sh::image_water_bits(true);
    CHECK(drawn(stored, land) == (Px{200, 100, 50, 255}));
    CHECK(drawn(stored, deep) == (Px{200, 100, 50, 255}));
    std::vector<uint8_t> saved = {200, 100, 50, 255, 200, 100, 50, 0};
    sh::image_apply_water(saved.data(), 2);
    CHECK(saved == (std::vector<uint8_t>{200, 100, 50, 255, 200, 100, 50, 255}));
    sh::set_map_game_water(true);
    sh::image_apply_water(saved.data(), 2);
    CHECK_EQ(int(saved[0]), 12);
}
