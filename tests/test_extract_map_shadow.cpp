/// @file
/// @brief What the preview says about a map shadow: the picture, its label, and a
///        plain sentence for a file that has none.

#include "test_framework.h"

#include "map_shadow_fixture.h"

#include "castlemist/core/text.h"
#include "internal.h"

namespace {

using namespace map_shadow_fixture;

ExtractedEntry preview(std::vector<uint8_t> bytes) {
    ExtractedEntry e;
    e.decompressed = std::move(bytes);
    castlemist::extract::build_map_shadow_preview(e, "", 0);
    return e;
}

bool says(const std::wstring& text, const char* part) {
    return text.find(castlemist::core::from_ascii(part)) != std::wstring::npos;
}

} // namespace

CM_TEST(extract_map_shadow, a_file_without_a_picture_says_why) {
    const ExtractedEntry empty = preview(ShadowBytes(8, 1, 0, 0, 0, 0, {}).bytes);
    CHECK(empty.kind == PreviewKind::Text);
    CHECK(says(empty.text_preview, "is empty"));

    const ExtractedEntry clear = preview(ShadowBytes(8, 1, 4, 4, 4, 4, {flat(1.0f)}).bytes);
    CHECK(clear.kind == PreviewKind::Text);
    CHECK(says(clear.text_preview, "no shadows in it (4 x 4"));

    std::vector<uint8_t> cut = ShadowBytes(8, 1, 4, 4, 4, 4, {flat(0.5f)}).bytes;
    cut.resize(cut.size() - 2);
    const ExtractedEntry damaged = preview(cut);
    CHECK(damaged.kind == PreviewKind::Text);
    CHECK(says(damaged.text_preview, "cannot be shown"));
}

CM_TEST(extract_map_shadow, an_unknown_map_and_a_hole_are_named) {
    const ExtractedEntry e =
        preview(ShadowBytes(8, 1, 8, 8, 4, 4, {flat(0.25f), flat(0.5f), flat(0.0f), flat(1.0f)}).bytes);
    CHECK(e.kind == PreviewKind::Image);
    CHECK_EQ(e.preview_width, 8u);
    CHECK_EQ(e.preview_pixels.size(), size_t{8 * 8 * 4});
    CHECK(e.preview_format_label.find("map file") == std::string::npos);
    CHECK(says(e.preview_note, "Map: not known."));
    CHECK(says(e.preview_note, "no data 25.0%"));
}

CM_TEST(extract_map_shadow, the_entrys_file_ids_name_the_map_without_the_archive) {
    const std::vector<uint8_t> bytes =
        ShadowBytes(8, 1, 8, 8, 4, 4, {flat(0.25f), flat(0.5f), flat(0.0f), flat(1.0f)}).bytes;
    // 192445 is Queensdale's shadow and 192711 its map (format/map_shadow.h). The ids
    // come from the caller's open archive, so the archive is not opened here: this
    // path does not exist.
    const std::vector<uint32_t> ids = {5, 192445};
    ExtractedEntry named;
    named.decompressed = bytes;
    castlemist::extract::build_map_shadow_preview(named, "Z:\\no\\such\\Gw2.dat", 7, &ids);
    CHECK(named.kind == PreviewKind::Image);
    CHECK(named.preview_format_label.find("map file 192711") != std::string::npos);
    CHECK(says(named.preview_note, "Belongs to map file 192711."));

    // Ids that no map names, and an entry with none: the map is not known.
    for (const std::vector<uint32_t>& other : {std::vector<uint32_t>{5, 6}, std::vector<uint32_t>{}}) {
        ExtractedEntry e;
        e.decompressed = bytes;
        castlemist::extract::build_map_shadow_preview(e, "", 0, &other);
        CHECK(e.kind == PreviewKind::Image);
        CHECK(e.preview_format_label.find("map file") == std::string::npos);
        CHECK(says(e.preview_note, "Map: not known."));
    }
}

CM_TEST(extract_map_shadow, a_big_picture_says_its_scale) {
    std::vector<Tile> tiles(5 * 4, flat(1.0f));
    tiles[0] = flat(0.25f);
    tiles[1] = flat(0.5f);
    const ExtractedEntry e = preview(ShadowBytes(8, 1, 5120, 4096, 1024, 1024, tiles).bytes);
    CHECK(e.kind == PreviewKind::Image);
    CHECK_EQ(e.preview_width, 2560u);
    CHECK(e.preview_format_label.find("1/2 size") != std::string::npos);
    CHECK(says(e.preview_note, "5120 x 4096"));
}
