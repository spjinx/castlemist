/// @file
/// @brief Tests for the character-atlas math (ripper/atlas.h): which blit rect
///        a piece's UVs live in, cropping its texture, and remapping its UVs.

#include "test_framework.h"

#include "castlemist/ripper/atlas.h"
#include "internal.h"

#include <algorithm>
#include <utility>
#include <vector>

using namespace castlemist::ripper;
using castlemist::composite::BlitRect;
using castlemist::composite::BlitRectSet;

namespace {

BlitRectSet armor_heavy() {
    BlitRectSet s;
    s.name = "ArmorHeavy";
    s.width = s.height = 1024;
    s.rects = {{0, 512, 384, 1024}, {512, 0, 1024, 256}, {640, 256, 896, 512}, {896, 256, 1024, 512},
               {512, 384, 640, 512}, {0, 0, 384, 256},   {0, 256, 256, 512}};
    return s;
}

ImageRgba solid(int w, int h, uint8_t r) {
    ImageRgba im{w, h, std::vector<uint8_t>(static_cast<size_t>(w) * h * 4, 0)};
    for (size_t i = 0; i < im.px.size(); i += 4) {
        im.px[i] = r;
        im.px[i + 3] = 255;
    }
    return im;
}

} // namespace

CM_TEST(atlas, rect_contains_uv_box) {
    auto coat = piece_rect(armor_heavy(), 0.0018f, 0.5018f, 0.374f, 0.9973f);
    CHECK(coat.has_value());
    CHECK_EQ(coat->x0, 0u);
    CHECK_EQ(coat->y0, 512u);
    CHECK_EQ(coat->x1, 384u);
    auto boots = piece_rect(armor_heavy(), 0.879f, 0.255f, 0.995f, 0.495f);
    CHECK(boots.has_value());
    CHECK_EQ(boots->x0, 896u);
    CHECK_EQ(boots->y0, 256u);
}

CM_TEST(atlas, no_rect_is_nullopt) {
    CHECK(!piece_rect(armor_heavy(), 0.1f, 0.1f, 0.9f, 0.9f).has_value());
}

CM_TEST(atlas, crop_takes_half_rect_block) {
    ImageRgba tex = solid(512, 256, 10);
    tex.px[(20 * 512 + 10) * 4] = 99;  // pixel (10,20)
    ImageRgba out = crop_piece(tex, BlitRect{0, 512, 384, 1024});
    CHECK_EQ(out.w, 192);
    CHECK_EQ(out.h, 256);
    CHECK_EQ(int(out.px[(20 * 192 + 10) * 4]), 99);
    CHECK_EQ(int(out.px[(255 * 192 + 191) * 4]), 10);
}

CM_TEST(atlas, crop_pads_small_texture) {
    ImageRgba tex = solid(64, 64, 200);
    ImageRgba out = crop_piece(tex, BlitRect{0, 256, 256, 512});
    CHECK_EQ(out.w, 128);
    CHECK_EQ(out.h, 128);
    CHECK_EQ(int(out.px[(10 * 128 + 10) * 4]), 200);
    CHECK_EQ(int(out.px[(100 * 128 + 100) * 4 + 3]), 0);  // beyond the 64x64 texture: transparent
}

CM_TEST(atlas, remap_uv_maps_rect_to_unit) {
    float u = 384.0f / 1024.0f, v = 512.0f / 1024.0f;
    remap_uv(u, v, BlitRect{0, 512, 384, 1024});
    CHECK_NEAR(u, 1.0, 1e-6);
    CHECK_NEAR(v, 0.0, 1e-6);
    float u2 = 192.0f / 1024.0f, v2 = 768.0f / 1024.0f;
    remap_uv(u2, v2, BlitRect{0, 512, 384, 1024});
    CHECK_NEAR(u2, 0.5, 1e-6);
    CHECK_NEAR(v2, 0.5, 1e-6);
}

CM_TEST(atlas, armor_rect_ignores_skin_mesh_listed_first) {
    BlitRectSet s = armor_heavy();
    s.rects.push_back({384, 512, 768, 768});  // where Skin meshes sample the body texture
    std::vector<MeshUvInfo> meshes = {
        {0.40f, 0.52f, 0.70f, 0.70f, 900, true},     // Skin, inside (384,512,768,768)
        {0.0018f, 0.5018f, 0.374f, 0.9973f, 763, false},  // armor, inside (0,512,384,1024)
        {0.0067f, 0.54f, 0.37f, 0.76f, 262, false},       // glow, same rect as the armor
    };
    auto r = choose_armor_rect(s, meshes);
    CHECK(r.has_value());
    CHECK_EQ(r->x0, 0u);
    CHECK_EQ(r->y0, 512u);
}

CM_TEST(atlas, armor_rect_prefers_most_vertices) {
    std::vector<MeshUvInfo> meshes = {
        {0.879f, 0.255f, 0.995f, 0.495f, 50, false},     // boots rect, few vertices
        {0.0018f, 0.5018f, 0.374f, 0.9973f, 763, false},  // coat rect, most vertices
    };
    auto r = choose_armor_rect(armor_heavy(), meshes);
    CHECK(r.has_value());
    CHECK_EQ(r->x0, 0u);
}

CM_TEST(atlas, armor_rect_none_when_only_skin) {
    std::vector<MeshUvInfo> meshes = {{0.0018f, 0.5018f, 0.374f, 0.9973f, 763, true}};
    CHECK(!choose_armor_rect(armor_heavy(), meshes).has_value());
}

CM_TEST(atlas, resize_nearest_matches_the_target_size) {
    ImageRgba src = solid(4, 2, 0);
    src.px[(0 * 4 + 3) * 4] = 200;  // pixel (3,0)
    ImageRgba big = resize_nearest(src, 8, 4);
    CHECK_EQ(big.w, 8);
    CHECK_EQ(big.h, 4);
    CHECK_EQ(int(big.px[(0 * 8 + 6) * 4]), 200);  // (6,0) samples (3,0)
    CHECK_EQ(int(big.px[(3 * 8 + 7) * 4]), 0);
    ImageRgba small = resize_nearest(big, 4, 2);
    CHECK(small.px == src.px);
}

CM_TEST(atlas, wrap_uv_folds_mirrored_halves_back) {
    // GW2 mirrors a garment's halves by shifting one half's UVs by -1; the
    // sampler's repeat brings them back. -0.993 -> 0.007, and in-range values
    // (including the 1.0 edge of a rect that ends at 1024) stay put.
    CHECK_NEAR(wrap_uv(-0.993f), 0.007, 1e-5);
    CHECK_NEAR(wrap_uv(-0.496f), 0.504, 1e-5);
    CHECK_NEAR(wrap_uv(0.371f), 0.371, 1e-6);
    CHECK_NEAR(wrap_uv(1.0f), 1.0, 1e-6);
    CHECK_NEAR(wrap_uv(0.0f), 0.0, 1e-6);
    CHECK_NEAR(wrap_uv(1.25f), 0.25, 1e-6);
}

namespace {
BlitRectSet heavy_full() {
    BlitRectSet s = armor_heavy();
    s.rects.push_back({384, 768, 896, 1024});  // chest skin
    s.rects.push_back({768, 512, 1024, 768});  // legs (upper)
    s.rects.push_back({896, 768, 1024, 896});  // legs (lower)
    return s;
}
std::vector<std::pair<float, float>> pts(std::initializer_list<std::pair<int, int>> px) {
    std::vector<std::pair<float, float>> out;
    for (auto [x, y] : px) out.push_back({x / 1024.0f, y / 1024.0f});
    return out;
}
} // namespace

CM_TEST(atlas, region_spans_every_rect_its_points_hit) {
    // Legs body: points in (768,512)-(1024,768) and (896,768)-(1024,896).
    AtlasRegion r = region_for(heavy_full(), pts({{780, 520}, {1000, 700}, {900, 800}, {1010, 890}}));
    CHECK_EQ(r.rects.size(), size_t{2});
    CHECK_EQ(r.ax, 768u);
    CHECK_EQ(r.ay, 512u);
}

CM_TEST(atlas, region_ignores_stray_points) {
    std::vector<std::pair<float, float>> p;
    for (int i = 0; i < 200; ++i) p.push_back({(10 + i) / 1024.0f, 600 / 1024.0f});  // coat rect
    p.push_back({950 / 1024.0f, 300 / 1024.0f});                                     // one stray in the boots rect
    AtlasRegion r = region_for(heavy_full(), p);
    CHECK_EQ(r.rects.size(), size_t{1});
    CHECK_EQ(r.ax, 0u);
    CHECK_EQ(r.ay, 512u);
}

CM_TEST(atlas, region_ignores_points_on_a_shared_border) {
    // 2026-12-19: Asura and Norn faces whose top row of UVs sits exactly on v 0.5 (atlas y 512) also "hit" the
    // rect above the face slot, which comes first in the set; the anchor moved up 128 px and the face meshes
    // sampled the black part of the face texture. Points on or just past a taken rect's border decide nothing.
    BlitRectSet s;
    s.rects = {{512, 384, 640, 512}, {0, 512, 384, 1024}, {384, 512, 768, 768}, {384, 768, 704, 1024}};
    std::vector<std::pair<int, int>> px;
    for (int i = 0; i < 40; ++i) px.push_back({400 + i * 8, 512});   // the top edge (y 512)
    for (int i = 0; i < 40; ++i) px.push_back({400 + i * 8, 768});   // the bottom edge (y 768)
    for (int i = 0; i < 40; ++i) px.push_back({384, 520 + i * 6});   // the left edge (x 384)
    for (int i = 0; i < 200; ++i) px.push_back({390 + i, 530 + i});  // the inside
    std::vector<std::pair<float, float>> uv;
    for (auto [x, y] : px) uv.push_back({x / 1024.0f, y / 1024.0f});
    for (int i = 0; i < 40; ++i) uv.push_back({(520 + i) / 1024.0f, 0.49976f});  // half-float v just above 0.5
    for (int i = 0; i < 8; ++i) uv.push_back({(560 + i) / 1024.0f, 506 / 1024.0f}); // seam vertices 6 px above
    AtlasRegion r = region_for(s, uv, kSeamPx);
    CHECK_EQ(r.rects.size(), size_t{1});
    CHECK_EQ(r.ax, 384u);
    CHECK_EQ(r.ay, 512u);
    // Only border points (a degenerate strip): still placed.
    AtlasRegion edge = region_for(s, {{384 / 1024.0f, 600 / 1024.0f}, {384 / 1024.0f, 700 / 1024.0f}}, kSeamPx);
    CHECK(!edge.rects.empty());
}

// 2026-12-20 review: a garment exported alone (piece_export) with a real 4 px strip over the next rect keeps that
// rect, so the box it crops to holds every vertex. Only the character's own parts drop such a strip.
CM_TEST(atlas, region_keeps_a_thin_strip_unless_the_seam_rule_is_asked_for) {
    BlitRectSet s;
    s.rects = {{0, 0, 512, 512}, {512, 0, 1024, 512}};
    std::vector<std::pair<float, float>> uv;
    for (int i = 0; i < 200; ++i) uv.push_back({(100 + i) / 1024.0f, (100 + i) / 1024.0f});  // the main rect
    for (int i = 0; i < 20; ++i) uv.push_back({(512 + (i % 5)) / 1024.0f, (50 + i * 10) / 1024.0f});  // strip, x 512..516

    const AtlasRegion alone = region_for(s, uv);
    CHECK_EQ(alone.rects.size(), size_t{2});
    // piece_export's box: from the anchor to the far corner of every rect; every UV lands inside it.
    BlitRect box = alone.rects.front();
    box.x0 = alone.ax;
    box.y0 = alone.ay;
    for (const BlitRect& r : alone.rects) {
        box.x1 = std::max(box.x1, r.x1);
        box.y1 = std::max(box.y1, r.y1);
    }
    for (auto [u, v] : uv) {
        remap_uv(u, v, box);
        CHECK(u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f);
    }

    const AtlasRegion character_part = region_for(s, uv, kSeamPx);
    CHECK_EQ(character_part.rects.size(), size_t{1});
}

CM_TEST(atlas, blit_places_texture_at_2x_inside_its_rects_only) {
    ImageRgba atlas{1024, 1024, std::vector<uint8_t>(1024 * 1024 * 4, 0)};
    ImageRgba tex = solid(512, 256, 90);      // covers 1024x512 atlas px from the anchor
    tex.px[(10 * 512 + 20) * 4] = 222;        // texel (20,10)
    AtlasRegion r{{BlitRect{0, 512, 384, 1024}}, 0, 512};
    blit(atlas, tex, r);
    auto at = [&](int x, int y) { return int(atlas.px[(static_cast<size_t>(y) * 1024 + x) * 4]); };
    CHECK(at(40, 512 + 20) > 150);    // texel (20,10) -> atlas (40..41, 532..533), smoothly
    CHECK(at(41, 512 + 21) > 150);
    CHECK_EQ(at(100, 700), 90);
    CHECK_EQ(at(500, 700), 0);        // outside the rect: untouched, though the texture reaches it
}

CM_TEST(atlas, blit_full_resolution_texture_one_to_one) {
    // A full-resolution copy covers the same atlas region at one texel per pixel.
    ImageRgba atlas{1024, 1024, std::vector<uint8_t>(1024 * 1024 * 4, 0)};
    ImageRgba tex = solid(1024, 512, 90);
    tex.px[(10 * 1024 + 20) * 4] = 222;  // texel (20,10)
    AtlasRegion r{{BlitRect{0, 512, 384, 1024}}, 0, 512};
    blit(atlas, tex, r, 1.0f);
    auto at = [&](int x, int y) { return int(atlas.px[(static_cast<size_t>(y) * 1024 + x) * 4]); };
    CHECK_EQ(at(20, 522), 222);
    CHECK_EQ(at(21, 522), 90);
}

CM_TEST(atlas, blit_upscales_smoothly) {
    // Two texels 0 and 200 side by side, drawn at 2x: the pixel between them blends.
    ImageRgba atlas{1024, 1024, std::vector<uint8_t>(1024 * 1024 * 4, 0)};
    ImageRgba tex = solid(2, 1, 0);
    tex.px[4] = 200;  // texel (1,0)
    AtlasRegion r{{BlitRect{0, 0, 4, 2}}, 0, 0};
    blit(atlas, tex, r, 2.0f);
    const int mid = atlas.px[(0 * 1024 + 2) * 4];  // between the two texel centres
    CHECK(mid > 40 && mid < 160);
    CHECK_EQ(int(atlas.px[(0 * 1024 + 0) * 4]), 0);
    CHECK_EQ(int(atlas.px[(0 * 1024 + 3) * 4]), 200);
}

CM_TEST(atlas, crop_full_resolution_takes_the_whole_rect) {
    ImageRgba tex = solid(1024, 512, 10);
    ImageRgba out = crop_piece(tex, BlitRect{0, 512, 384, 1024}, 1.0f);
    CHECK_EQ(out.w, 384);
    CHECK_EQ(out.h, 512);
}

CM_TEST(atlas, resize_bilinear_blends_between_texels) {
    ImageRgba src = solid(2, 1, 0);
    src.px[4] = 200;  // texel (1,0)
    ImageRgba big = resize_bilinear(src, 4, 2);
    CHECK_EQ(big.w, 4);
    CHECK_EQ(big.h, 2);
    CHECK_EQ(int(big.px[0]), 0);              // left edge keeps the left texel
    CHECK_EQ(int(big.px[3 * 4]), 200);        // right edge keeps the right texel
    const int mid = big.px[1 * 4];            // between them: a blend
    CHECK(mid > 20 && mid < 120);
}

CM_TEST(atlas, blit_over_layers_by_alpha_and_adds_coverage) {
    // A face already in the atlas; a hair/scalp overlay drawn over it.
    ImageRgba atlas{1024, 1024, std::vector<uint8_t>(1024 * 1024 * 4, 0)};
    auto px = [&](int x, int y) { return atlas.px.data() + (static_cast<size_t>(y) * 1024 + x) * 4; };
    for (int x = 0; x < 4; ++x) {
        uint8_t* p = px(x, 0);
        p[0] = 100; p[1] = 50; p[2] = 40; p[3] = 103;  // face colour, alpha = its shading map
    }
    ImageRgba overlay{2, 1, {0, 0, 0, 0,  200, 200, 200, 255}};  // transparent, then opaque grey
    AtlasRegion r{{BlitRect{0, 0, 4, 1}}, 0, 0};
    blit(atlas, overlay, r, 2.0f, BlitMode::Over);
    CHECK_EQ(int(px(0, 0)[0]), 100);  // under the transparent texel: the face is untouched
    CHECK_EQ(int(px(0, 0)[3]), 103);  // and keeps its own alpha
    CHECK_EQ(int(px(3, 0)[0]), 200);  // under the opaque texel: the overlay
    CHECK_EQ(int(px(3, 0)[3]), 255);  // with its coverage (a hair strand stays visible)
}

// Armor over the skin it hides: its alpha is a cut-out (128 = solid, no shine), so no skin shows through it.
CM_TEST(atlas, blit_cutout_leaves_only_what_is_clear) {
    ImageRgba atlas{1024, 1024, std::vector<uint8_t>(1024 * 1024 * 4, 200)};
    const ImageRgba coat{4, 1, {30, 5, 10, 0,  30, 5, 10, 60,  30, 5, 10, 128,  30, 5, 10, 230}};
    blit(atlas, coat, {{BlitRect{0, 0, 4, 1}}, 0, 0}, 1.0f, BlitMode::Cutout);
    const uint8_t* p = atlas.px.data();
    CHECK_EQ(int(p[0]), 200);   // clear: the skin
    CHECK_EQ(int(p[4]), 200);
    CHECK_EQ(int(p[8]), 30);    // solid: the coat alone, with its own alpha
    CHECK_EQ(int(p[11]), 128);
    CHECK_EQ(int(p[12]), 30);
    CHECK_EQ(int(p[15]), 230);
}

namespace {
/// ArmorLight as the dat has it (2026-11-02): rectIndex holds each slot's first rect, then the count.
BlitRectSet armor_light() {
    BlitRectSet s;
    s.name = "ArmorLight";
    s.width = s.height = 1024;
    s.rects = {{0, 512, 384, 768},   {128, 768, 384, 1024}, {640, 0, 1024, 256},   {768, 256, 1024, 512},
               {512, 256, 768, 512}, {512, 0, 640, 256},    {384, 384, 512, 512},  {256, 256, 384, 512},
               {384, 256, 512, 384}, {0, 0, 384, 256},      {0, 768, 128, 1024},   {0, 256, 256, 512},
               {384, 512, 768, 768}, {0, 0, 384, 256},      {384, 0, 512, 256},    {384, 768, 896, 1024},
               {896, 896, 1024, 960}, {896, 960, 1024, 1024}, {768, 512, 1024, 768}, {896, 768, 1024, 896}};
    s.rect_index = {0, 2, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 20};
    return s;
}
}  // namespace

CM_TEST(atlas, slot_rects_follow_rect_index) {
    BlitRectSet s = armor_light();
    auto coat = slot_rects(s, 0);
    CHECK_EQ(coat.size(), size_t{2});
    CHECK_EQ(coat[1].x0, 128u);
    auto face = slot_rects(s, kFaceSlot);
    CHECK_EQ(face.size(), size_t{1});
    CHECK_EQ(face[0].x0, 384u);
    CHECK_EQ(face[0].y0, 512u);
    CHECK(slot_rects(s, 16).empty());       // past the last slot
    CHECK(slot_rects(BlitRectSet{}, 0).empty());
}

// Measured 2026-11-02 on the Mad Prince's pieces (HumanMale, ArmorLight): each full-size texture lands 100% inside
// the slots it names when anchored at their common top-left.
CM_TEST(atlas, piece_regions_anchor_at_every_named_slot) {
    BlitRectSet s = armor_light();
    // Helm madprinceih: type 13 (slot 7), skinFlags face; 512x256 at 2x.
    PieceRegions h = piece_regions(s, 13, 0, kSkinFlagFace, {}, 512, 256, 2.0f);
    CHECK_EQ(h.paint.rects.size(), size_t{1});
    CHECK_EQ(h.paint.ax, 0u);
    CHECK_EQ(h.paint.ay, 512u);
    CHECK_EQ(h.skin.rects.size(), size_t{1});
    CHECK_EQ(h.skin.rects[0].x0, 384u);
    // Gloves villacig: type 10 (slots 4, 5), hands skin; 1024x1024 at 1x.
    PieceRegions g = piece_regions(s, 10, 0x2000, 0x2000, {}, 1024, 1024, 1.0f);
    CHECK_EQ(g.paint.ax, 256u);
    CHECK_EQ(g.paint.ay, 256u);
    CHECK_EQ(g.paint.rects.size(), size_t{3});   // slots 4, 5
    CHECK_EQ(g.skin.rects.size(), size_t{1});    // the hands show the character's own skin
    CHECK(g.over.rects.empty());
    // Boots carnieacib: type 8 (slots 2, 3).
    PieceRegions b = piece_regions(s, 8, 0x1000, 0x1000, {}, 512, 1024, 1.0f);
    CHECK_EQ(b.paint.ax, 512u);
    CHECK_EQ(b.paint.ay, 0u);
    // Without an overlap mesh its slot is not the piece's (gloves guildlig, Asura): the texture starts at slot 4.
    PieceRegions lone = piece_regions(s, 10, 0, 0, {}, 512, 640, 1.0f, false);
    CHECK_EQ(lone.paint.ax, 384u);
    CHECK_EQ(lone.paint.ay, 384u);
    CHECK_EQ(lone.paint.rects.size(), size_t{1});
}

// The Mad Prince's coat (hideFlags 31038: slots 1-5 and 8, the four body skins) paints the leggings, boots,
// gloves and shoulders slots; the gloves, losing theirs, paint nothing.
CM_TEST(atlas, hide_flags_hand_slots_to_the_coat) {
    BlitRectSet s = armor_light();
    PieceRegions c = piece_regions(s, 9, 31038, 0x800, {}, 1024, 1024, 1.0f);
    CHECK_EQ(c.paint.ax, 0u);
    CHECK_EQ(c.paint.ay, 0u);
    // slot 0 (2) + 1 (2) + 2 (1) + 3 (1) + 4 (1) + 5 (2) + 8 (1); the chest skinFlags name keeps his own skin,
    // his neck, but for the cut mask; the feet, hands and legs (2) it only hides take its paint by the alpha.
    CHECK_EQ(c.paint.rects.size(), size_t{10});
    CHECK_EQ(c.over.rects.size(), size_t{4});
    CHECK_EQ(c.skin.rects.size(), size_t{1});
    PieceRegions g = piece_regions(s, 10, 0x2000, 0x2000, {4, 5, 14}, 1024, 1024, 1.0f);
    CHECK(g.paint.rects.empty());
    CHECK(g.skin.rects.empty());
    CHECK(g.over.rects.empty());
    CHECK_EQ(g.paint.ax, 256u);   // still laid out from its own corner
}

CM_TEST(atlas, piece_regions_are_empty_when_the_texture_does_not_reach) {
    BlitRectSet s = armor_light();
    PieceRegions h = piece_regions(s, 13, 0, kSkinFlagFace, {}, 64, 64, 2.0f);
    CHECK(h.paint.rects.empty());
    CHECK(h.skin.rects.empty());
    // 2026-12-21: leggings naming the chest and legs skin (hide 0x4000, skin 0x4800) with a 512x1024 texture at
    // 1x do not reach, whatever other pieces take: they go by their UVs (drop_lost_slots).
    for (const std::vector<size_t>& lost : {std::vector<size_t>{}, {kFeetSkinSlot}, {kChestSkinSlot}, {kLegsSkinSlot}}) {
        PieceRegions l = piece_regions(s, 12, 0x4000, 0x4800, lost, 512, 1024, 1.0f);
        CHECK(!l.placed);
        CHECK(l.paint.rects.empty() && l.skin.rects.empty() && l.over.rects.empty());
    }
    // Placed with every slot lost is still placed: it paints nothing.
    PieceRegions all = piece_regions(s, 13, 0, 0, {kAquaticHelmSlot}, 512, 512, 2.0f);
    CHECK(all.placed);
    CHECK(all.paint.rects.empty());
    CHECK(piece_regions(BlitRectSet{}, 9, 0, 0, {}, 512, 512, 2.0f).paint.rects.empty());
    CHECK(piece_regions(s, 5, 0, 0, {}, 512, 512, 2.0f).paint.rects.empty());   // not armour
}

CM_TEST(atlas, lone_boots_and_gloves_do_not_own_the_overlap_slot) {
    CHECK_EQ(armor_slots(8).size(), size_t{2});
    CHECK_EQ(armor_slots(10).size(), size_t{2});
    CHECK(armor_slots(8, false) == std::vector<size_t>{3});
    CHECK(armor_slots(10, false) == std::vector<size_t>{4});
    CHECK(armor_slots(9, false) == armor_slots(9));
}

CM_TEST(atlas, flag_bits_name_slots) {
    CHECK_EQ(flag_slot(0), size_t{0});
    CHECK_EQ(flag_slot(9), kFaceSlot);
    CHECK_EQ(flag_slot(11), size_t{12});   // chest skin
    CHECK_EQ(flag_slot(14), size_t{15});   // legs skin
    CHECK_EQ(flag_slot(16), size_t{11});   // ears
    CHECK_EQ(flag_slot(15), kNoSlot);
}

// The named slots (docs/research/gw2-armor-atlas.md) are the rectIndex groups the code has always used: the
// piece types own them, the flag bits name them, and each slot has a display name.
CM_TEST(atlas, named_slots_match_types_and_flag_bits) {
    CHECK(armor_slots(9) == std::vector<size_t>{kCoatSlot});
    CHECK(armor_slots(12) == std::vector<size_t>{kLeggingsSlot});
    CHECK(armor_slots(8) == (std::vector<size_t>{kBootsOverlapSlot, kBootsSlot}));
    CHECK(armor_slots(10) == (std::vector<size_t>{kGlovesSlot, kGlovesOverlapSlot}));
    CHECK(armor_slots(11) == std::vector<size_t>{kHelmSlot});
    CHECK(armor_slots(13) == std::vector<size_t>{kAquaticHelmSlot});
    CHECK(armor_slots(14) == std::vector<size_t>{kShouldersSlot});
    CHECK(armor_slots(7).empty());
    for (int bit = 0; bit <= 10; ++bit) CHECK_EQ(flag_slot(bit), static_cast<size_t>(bit));
    CHECK_EQ(flag_slot(10), kHairSlot);
    CHECK_EQ(flag_slot(11), kChestSkinSlot);
    CHECK_EQ(flag_slot(12), kFeetSkinSlot);
    CHECK_EQ(flag_slot(13), kHandsSkinSlot);
    CHECK_EQ(flag_slot(14), kLegsSkinSlot);
    CHECK_EQ(flag_slot(16), kBeardSlot);
    CHECK_EQ(flag_slot(17), kNoSlot);
    for (size_t s = 0; s < kSlotCount; ++s) {
        CHECK(atlas_slot_name(s) != nullptr);
        const bool skin = s == kFaceSlot || s == kBeardSlot || s >= kChestSkinSlot;
        CHECK_EQ(is_skin_slot(s), skin);
    }
    // Every slot's name, in slot order (gw2-armor-atlas.md, "The 16 slots").
    const char* const names[kSlotCount] = {"coat",       "leggings",   "boot overlap", "boots",
                                           "gloves",     "glove overlap", "helm",      "aquatic helm",
                                           "shoulders",  "face",       "hair",         "ears/beard",
                                           "chest skin", "feet skin",  "hands skin",   "legs skin"};
    for (size_t s = 0; s < kSlotCount; ++s) CHECK_EQ(std::string(atlas_slot_name(s)), std::string(names[s]));
    CHECK_EQ(std::string(atlas_slot_name(kBootsOverlapSlot)), std::string("boot overlap"));
    CHECK_EQ(std::string(atlas_slot_name(kGlovesOverlapSlot)), std::string("glove overlap"));
    CHECK_EQ(std::string(atlas_slot_name(kBeardSlot)), std::string("ears/beard"));
    CHECK_EQ(std::string(atlas_slot_name(kLegsSkinSlot)), std::string("legs skin"));
    CHECK(atlas_slot_name(kSlotCount) == nullptr);
    // ArmorLight has exactly kSlotCount slots: rectIndex is one entry longer.
    CHECK_EQ(armor_light().rect_index.size(), kSlotCount + 1);
    CHECK(!slot_rects(armor_light(), kLegsSkinSlot).empty());
    CHECK(slot_rects(armor_light(), kSlotCount).empty());
}

// A UV-placed piece keeps its anchor and what other pieces left it: gloves whose cuff slot a coat takes keep
// the hands; with both slots taken they are hidden and paint nothing, wherever their UVs are.
CM_TEST(atlas, lost_slots_leave_a_uv_placed_region) {
    const BlitRectSet s = armor_light();
    const std::vector<BlitRect> hand = slot_rects(s, kGlovesSlot), cuff = slot_rects(s, kGlovesOverlapSlot);
    AtlasRegion both{cuff, 256, 256};
    both.rects.insert(both.rects.end(), hand.begin(), hand.end());
    AtlasRegion r = both;
    drop_lost_slots(r, s, 10, {kFeetSkinSlot});
    CHECK_EQ(r.rects.size(), both.rects.size());
    drop_lost_slots(r, s, 10, {kGlovesOverlapSlot, kChestSkinSlot});
    CHECK_EQ(r.rects.size(), hand.size());
    CHECK_EQ(r.rects.at(0).x0, hand.at(0).x0);
    CHECK_EQ(r.ax, 256u);  // laid out as before
    CHECK_EQ(r.ay, 256u);
    r = both;
    r.rects.push_back(slot_rects(s, kFaceSlot).at(0));
    drop_lost_slots(r, s, 10, {kGlovesSlot, kGlovesOverlapSlot});
    CHECK(r.rects.empty());
    // Helm and hair share a rect: the hair slot taken does not take the helm's.
    AtlasRegion helm{slot_rects(s, kHelmSlot), 0, 0};
    drop_lost_slots(helm, s, 11, {kHairSlot});
    CHECK_EQ(helm.rects.size(), size_t{1});
}

CM_TEST(atlas, mask_alpha_takes_the_masks_red) {
    ImageRgba tex = solid(4, 2, 50);
    ImageRgba mask = solid(2, 1, 0);
    mask.px[0] = 255;   // left half white
    ImageRgba out = with_mask_alpha(tex, mask);
    CHECK_EQ(out.w, 4);
    CHECK_EQ(out.px[0], 50);
    CHECK_EQ(out.px[3], 255);                  // under the white texel
    CHECK_EQ(out.px[(0 * 4 + 3) * 4 + 3], 0);  // under the black one
}

CM_TEST(atlas, split_face_separates_the_face_slots_rects) {
    BlitRectSet s = armor_light();
    AtlasRegion hair{{{0, 0, 384, 256}, {384, 512, 768, 768}}, 0, 0};
    auto [face, rest] = split_face(hair, s);
    CHECK_EQ(face.rects.size(), size_t{1});
    CHECK_EQ(face.rects[0].x0, 384u);
    CHECK_EQ(rest.rects.size(), size_t{1});
    CHECK_EQ(rest.rects[0].y1, 256u);
    CHECK_EQ(face.ax, 0u);   // both keep the anchor
    CHECK_EQ(rest.ay, 0u);
}

// 2026-11-02: texels no mesh samples take the nearest sampled texel's colour and alpha, a few rings out, so
// filtering and mipmaps at a mesh's edge read its own colour: the Mad Prince's ears showed orange fringes from
// the coat's red beside them, and see-through gaps from cut-away texels.
CM_TEST(atlas, seal_seams_grows_used_texels_into_unused_ones) {
    ImageRgba im{8, 1, std::vector<uint8_t>(8 * 4, 0)};
    std::vector<uint8_t> cov(8, 0);
    cov[2] = cov[3] = 1;
    im.px[2 * 4] = 200; im.px[2 * 4 + 3] = 255;
    im.px[3 * 4] = 100; im.px[3 * 4 + 3] = 255;
    im.px[7 * 4] = 9;                                  // unused, beyond reach: left as it is
    seal_seams(im, cov, 2);
    CHECK_EQ(im.px[1 * 4], 200);                       // one ring out
    CHECK_EQ(im.px[0 * 4], 200);                       // two rings out
    CHECK_EQ(im.px[0 * 4 + 3], 255);
    CHECK_EQ(im.px[5 * 4], 100);
    CHECK_EQ(im.px[6 * 4], 0);                         // three rings: not reached
    CHECK_EQ(im.px[7 * 4], 9);
    CHECK_EQ(im.px[2 * 4], 200);                       // used texels unchanged
}

namespace {

// A quad mesh on material `mat`, UVs from (u0,v0) to (u1,v1).
ModelMeshCPU uv_quad(float u0, float v0, float u1, float v1, uint32_t mat) {
    ModelMeshCPU m;
    for (const auto& [u, v] : {std::pair{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}}) {
        GVertex g{};
        g.u = u;
        g.v = v;
        m.vertices.push_back(g);
    }
    m.indices = {0, 1, 2, 0, 2, 3};
    m.materialIndex = mat;
    return m;
}

} // namespace

// 2026-12-20 review: a face part whose own-textured submesh spans the whole sheet. The rects were already chosen
// without it; the placement score must skip it too, or the atlas origin wins over the rects' corner.
CM_TEST(atlas, placement_ignores_meshes_on_their_own_texture) {
    ModelPreview face;
    face.materials.resize(2);
    face.materials[1].diffuseTex = 0;             // material 1: a texture of its own
    face.meshes.push_back(uv_quad(0.5f, 0.5f, 0.625f, 0.625f, 0));   // samples the atlas, 512..640
    face.meshes.push_back(uv_quad(0.0f, 0.0f, 0.999f, 0.999f, 1));   // its own texture, the whole sheet
    CHECK(castlemist::ripper::detail::own_texture(face, face.meshes[1]));
    CHECK_FALSE(castlemist::ripper::detail::own_texture(face, face.meshes[0]));

    // 1024 texture: painted at [0,128)^2 (what the corner 512,512 needs) and at [512,768)^2 (what the
    // origin would put under the whole rect).
    ImageRgba tex{1024, 1024, std::vector<uint8_t>(size_t{1024} * 1024 * 4, 0)};
    auto paint = [&](int a, int b) {
        for (int y = a; y < b; ++y)
            for (int x = a; x < b; ++x) {
                uint8_t* p = tex.px.data() + (static_cast<size_t>(y) * 1024 + x) * 4;
                p[0] = 200;
                p[3] = 255;
            }
    };
    paint(0, 128);
    paint(512, 768);
    const BlitRect rect{512, 512, 768, 768};

    AtlasRegion with_own{{rect}, 512, 512};
    castlemist::ripper::detail::place_texture(with_own, tex, 1.0f,
                                              castlemist::ripper::detail::uv_coverage(face, 1024, 1024, false));
    CHECK_EQ(with_own.ax, 0u);   // the old behaviour, and why the flag exists

    AtlasRegion atlas_only{{rect}, 512, 512};
    castlemist::ripper::detail::place_texture(atlas_only, tex, 1.0f,
                                              castlemist::ripper::detail::uv_coverage(face, 1024, 1024, false, true));
    CHECK_EQ(atlas_only.ax, 512u);
    CHECK_EQ(atlas_only.ay, 512u);
}

// The male charr's loincloth: a few of its UVs sit in a rect left of its own, whose corner put the texture 256 px
// beside the mesh. The corner of the other rects fits it.
CM_TEST(atlas, a_stray_rect_does_not_move_the_texture_off_its_mesh) {
    ModelPreview cloth;
    cloth.materials.resize(1);
    cloth.meshes.push_back(uv_quad(0.64f, 0.02f, 0.98f, 0.23f, 0));    // its own rect
    cloth.meshes.push_back(uv_quad(0.45f, 0.52f, 0.47f, 0.54f, 0));    // the strays
    const ImageRgba tex{384, 1024, std::vector<uint8_t>(size_t{384} * 1024 * 4, 200)};
    AtlasRegion region{{{640, 0, 1024, 256}, {384, 512, 768, 768}}, 384, 0};
    castlemist::ripper::detail::place_texture(region, tex, 1.0f,
                                              castlemist::ripper::detail::uv_coverage(cloth, 1024, 1024, false));
    CHECK_EQ(region.ax, 640u);
    CHECK_EQ(region.ay, 0u);
}

// Holographic parts: a white texture of their own and one swatch point in the
// character atlas, no mask. Undyed they came out pure white in the Full view.
CM_TEST(atlas, a_trim_with_one_dye_dot_takes_the_colour_of_its_swatch) {
    ModelTextureCPU atlas, white;
    atlas.width = atlas.height = 8;
    atlas.rgba.assign(8 * 8 * 4, 255);
    for (int y = 4; y < 8; ++y)
        for (int x = 4; x < 8; ++x) {
            uint8_t* p = &atlas.rgba[static_cast<size_t>(y * 8 + x) * 4];
            p[0] = 120, p[1] = 0, p[2] = 0;
        }
    white.width = white.height = 1;
    white.rgba = {255, 255, 255, 77};
    ModelPreview m;
    m.textures.push_back(white);
    ModelMaterialCPU mat;
    mat.diffuseTex = 0;
    mat.namedConstantVectors.push_back({"dyedot", {0.75f, 0.75f, 0.0f, 0.0f}});
    // Many materials have one dot and no mask, each with a shader of its own: left as authored.
    mat.materialFile = 1171330;
    CHECK(!castlemist::ripper::detail::bake_dyedot(m, mat, atlas));
    CHECK_EQ(mat.diffuseTex, 0);
    CHECK_EQ(m.textures.size(), size_t{1});
    mat.materialFile = 1709900;   // the holographic one
    CHECK(castlemist::ripper::detail::bake_dyedot(m, mat, atlas));
    CHECK_EQ(mat.diffuseTex, 1);
    CHECK_EQ(int(m.textures[1].rgba[0]), 255);
    CHECK_EQ(int(m.textures[1].rgba[1]), 0);
    CHECK_EQ(int(m.textures[1].rgba[3]), 77);
    CHECK_EQ(int(m.textures[0].rgba[1]), 255);  // Shader mode still samples the authored one

    // Two dots and no mask: nothing says which goes where.
    mat.namedConstantVectors.push_back({"dyedotb", {0.1f, 0.1f, 0.0f, 0.0f}});
    CHECK(!castlemist::ripper::detail::bake_dyedot(m, mat, atlas));
}

// The game joins the hideFlags piece by piece: coat, leggings, boots, gloves, helm, shoulders, other headgear. A piece
// that an earlier one hides adds nothing.
CM_TEST(atlas, hide_flags_are_joined_in_the_games_order) {
    constexpr uint32_t kHands = kHideFlagChest << 2, kFeet = kHideFlagChest << 1;
    const WornFlags bracelet{10, 0}, gloves{10, kHands}, boots{8, kFeet}, helm{11, kHideFlagHair};
    CHECK_EQ(joined_hide_flags({}), 0u);
    CHECK_EQ(joined_hide_flags({bracelet}), 0u);                       // the hands stay in view
    CHECK_EQ(joined_hide_flags({gloves, boots}), kHands | kFeet);
    const WornFlags long_coat{9, own_hide_flag(10) | kHideFlagChest};  // over the gloves, no word about the hands
    CHECK_EQ(joined_hide_flags({gloves, long_coat}), own_hide_flag(10) | kHideFlagChest);
    CHECK(hiding_order({gloves, long_coat}) == std::vector<size_t>{1});
    CHECK(hiding_order({helm, gloves, boots}) == (std::vector<size_t>{2, 1, 0}));
    CHECK_EQ(joined_hide_flags({WornFlags{9, kHands}, bracelet}), kHands);   // a long coat over a bracelet
}
