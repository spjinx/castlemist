/// @file
/// The character atlas's slots against the real Gw2.dat (docs/research/gw2-armor-atlas.md): every blit set's
/// rectIndex groups hold the rects the doc's table gives, and the UVs of real armor and body parts land in the
/// slot the code names for their type.

#include "test_framework.h"

#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/character_export.h"

#include "internal.h"
#include "ripper_real_data.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace castlemist::ripper;
namespace cmp = castlemist::composite;

namespace {

using Rect = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>;
using Layout = std::vector<std::vector<Rect>>;  // slot -> its rects, in rectArray order

const std::set<std::string> kPlayable = {"AsuraMale",  "AsuraFemale",  "CharrMale",   "CharrFemale",
                                         "HumanMale",  "HumanFemale",  "NornMale",    "NornFemale",
                                         "SylvariMale", "SylvariFemale"};

// The measured layouts (2026-12-20), slot by slot. The Charr sets and the shared tail are written out in full
// so a patch that moves one rect fails here first.
const Layout kHeavy = {
    {{0, 512, 384, 1024}},          {{512, 0, 1024, 256}},  {{640, 256, 896, 512}},  {{896, 256, 1024, 512}},
    {{512, 384, 640, 512}},         {{256, 256, 384, 512}, {384, 384, 512, 512}},    {{0, 0, 384, 256}},
    {{384, 256, 640, 384}},         {{0, 256, 256, 512}},   {{384, 512, 768, 768}},  {{0, 0, 384, 256}},
    {{384, 0, 512, 256}},           {{384, 768, 896, 1024}}, {{896, 896, 1024, 960}}, {{896, 960, 1024, 1024}},
    {{768, 512, 1024, 768}, {896, 768, 1024, 896}}};
const Layout kLight = {
    {{0, 512, 384, 768}, {128, 768, 384, 1024}}, {{640, 0, 1024, 256}, {768, 256, 1024, 512}},
    {{512, 256, 768, 512}},         {{512, 0, 640, 256}},   {{384, 384, 512, 512}},
    {{256, 256, 384, 512}, {384, 256, 512, 384}},           {{0, 0, 384, 256}},      {{0, 768, 128, 1024}},
    {{0, 256, 256, 512}},           {{384, 512, 768, 768}}, {{0, 0, 384, 256}},      {{384, 0, 512, 256}},
    {{384, 768, 896, 1024}},        {{896, 896, 1024, 960}}, {{896, 960, 1024, 1024}},
    {{768, 512, 1024, 768}, {896, 768, 1024, 896}}};

/// The Charr sets: the heavy or light armor slots, with a narrower face and the Charr body-skin rects.
Layout charr(Layout l) {
    l[kFaceSlot] = {{384, 512, 704, 768}};
    l[kChestSkinSlot] = {{384, 768, 704, 1024}, {896, 896, 1024, 1024}};
    l[kFeetSkinSlot] = {{704, 768, 896, 896}};
    l[kHandsSkinSlot] = {{704, 896, 896, 1024}};
    l[kLegsSkinSlot] = {{704, 512, 1024, 768}, {896, 768, 1024, 896}};
    return l;
}

/// Underwear: the light layout, leggings without their second rect.
Layout underwear() {
    Layout l = kLight;
    l[kLeggingsSlot] = {{640, 0, 1024, 256}};
    return l;
}

const std::map<std::string, Layout>& expected_layouts() {
    static const std::map<std::string, Layout> m = {{"ArmorCharrHeavy", charr(kHeavy)},
                                                    {"ArmorCharrLight", charr(kLight)},
                                                    {"ArmorHeavy", kHeavy},
                                                    {"ArmorLight", kLight},
                                                    {"Underwear", underwear()}};
    return m;
}

/// The slot holding atlas point (x, y) in `set`: its first slot (helm and hair share a rect, the helm's is
/// first); kNoSlot when none. Rects are half-open, [x0,x1) x [y0,y1), as the doc's table gives them.
size_t slot_at(const cmp::BlitRectSet& set, float x, float y) {
    for (size_t s = 0; s < kSlotCount; ++s)
        for (const cmp::BlitRect& r : slot_rects(set, s))
            if (x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1) return s;
    return kNoSlot;
}

} // namespace

CM_TEST(atlas_dat, every_blit_set_has_the_documented_slots) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    if (!comp) return;
    CHECK_EQ(comp->blit_sets.size(), expected_layouts().size());
    for (const cmp::BlitRectSet& set : comp->blit_sets) {
        auto it = expected_layouts().find(set.name);
        CHECK(it != expected_layouts().end());
        if (it == expected_layouts().end()) continue;
        CHECK_EQ(set.width, 1024u);
        CHECK_EQ(set.height, 1024u);
        CHECK_EQ(set.rect_index.size(), kSlotCount + 1);
        for (size_t s = 0; s < kSlotCount; ++s) {
            std::vector<Rect> got;
            for (const cmp::BlitRect& r : slot_rects(set, s)) got.emplace_back(r.x0, r.y0, r.x1, r.y1);
            if (got != it->second[s]) std::printf("[atlas] %s slot %zu (%s) differs\n", set.name.c_str(), s,
                                                  atlas_slot_name(s));
            CHECK(got == it->second[s]);
        }
        // Half-open rects: a shared edge belongs to the rect that starts there (Heavy boot overlap
        // [640,896) meets the boots at x = 896).
        if (set.name == "ArmorHeavy") {
            CHECK_EQ(slot_at(set, 896, 300), kBootsSlot);
            CHECK_EQ(slot_at(set, 895.5f, 300), kBootsOverlapSlot);
        }
    }
}

// A few pieces of each type per race and blit set: the slot holding most of their vertices is the one the code
// gives the type (armor_slots, the head slots, the body skins). Armor paints the slots its hideFlags take
// too (light coats, underwear leggings over the legs skin), so a piece counts its own slot and those.
CM_TEST(atlas_dat, real_uvs_land_in_their_types_slot) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    if (!comp) return;

    // What a part's vertices should mostly hit: the base mesh (and an overlap mesh: boots and gloves only).
    auto expected = [](const std::string& race, uint8_t type, bool overlap, bool skin) -> size_t {
        if (skin) return type <= 3 ? kChestSkinSlot + type : kNoSlot;  // a piece's skin mesh: checked by type only
        if (overlap) return type == 8 ? kBootsOverlapSlot : type == 10 ? kGlovesOverlapSlot : kNoSlot;
        switch (type) {
            case 4: return kBeardSlot;
            case 5: return kFaceSlot;
            case 6: return kHelmSlot;  // helm and hair share the rect; slot_at reports the helm's
            case 7: return race.rfind("Human", 0) == 0 || race.rfind("Norn", 0) == 0 ? kFaceSlot : kBeardSlot;
            case 8: return kBootsSlot;
            case 9: return kCoatSlot;
            case 10: return kGlovesSlot;
            case 11: return kHelmSlot;
            case 12: return kLeggingsSlot;
            case 13: return kAquaticHelmSlot;
            case 14: return kShouldersSlot;
            default: return kNoSlot;
        }
    };

    constexpr size_t kPerKey = 2;
    std::map<std::string, std::vector<const cmp::CompositeFileData*>> groups;  // "race|set|type" -> entries
    for (const cmp::CompositeRace& race : comp->races) {
        if (!kPlayable.count(race.name)) continue;
        for (const cmp::CompositeFileData& fd : race.file_data_entries)
            if (fd.blit_set < comp->blit_sets.size() && fd.type <= 14 && (fd.mesh_base || fd.mesh_overlap))
                groups[race.name + "|" + std::to_string(fd.blit_set) + "|" + std::to_string(fd.type)].push_back(&fd);
    }
    size_t models = 0, checked = 0, wrong = 0;
    for (auto& [key, fds] : groups) {
        const std::string race = key.substr(0, key.find('|'));
        std::map<std::string, std::map<size_t, size_t>> hits;  // "base" / "overlap" / "skin" -> slot -> vertices
        uint8_t type = fds.front()->type;
        const cmp::BlitRectSet& set = comp->blit_sets[fds.front()->blit_set];
        const size_t stride = std::max<size_t>(1, fds.size() / kPerKey);
        for (size_t i = 0; i < fds.size(); i += stride) {
            const cmp::CompositeFileData& fd = *fds[i];
            std::vector<size_t> own_and_taken{expected(race, type, false, false)};
            for (int bit = 0; type >= 8 && bit < 32; ++bit)  // a bit naming no slot (15, 17) adds none
                if ((fd.hide_flags >> bit) & 1u && flag_slot(bit) != kNoSlot) own_and_taken.push_back(flag_slot(bit));
            for (int which = 0; which < 2; ++which) {
                const uint32_t file = which ? fd.mesh_overlap : fd.mesh_base;
                if (!file) continue;
                auto model = detail::load_model(dat, file);
                if (!model) continue;
                ++models;
                for (const ModelMeshCPU& mesh : model->meshes) {
                    const bool sk = detail::is_skin_mesh(*model, mesh);
                    auto& h = hits[sk ? "skin" : which ? "overlap" : "base"];
                    // Beard styles' placeholder meshes point anywhere (at the coat, too): assemble.cpp drops those
                    // with 4 vertices or fewer, or none in the beard slot. Painted styles are face layers.
                    if (type == 4) {
                        const auto uvs = detail::wrapped_uvs(mesh);
                        if (mesh.vertices.size() <= 4 || std::none_of(uvs.begin(), uvs.end(), [&](const auto& uv) {
                                return slot_at(set, uv.first * kAtlasSize, uv.second * kAtlasSize) == kBeardSlot;
                            }))
                            continue;
                    }
                    // A mesh with a diffuse texture of its own does not sample the atlas (assemble.cpp
                    // own_texture): boots 0x125132BAB2's textured rune meshes (gw2-armor-atlas.md).
                    if (mesh.materialIndex < model->materials.size() &&
                        model->materials[mesh.materialIndex].diffuseTex >= 0)
                        continue;
                    for (const auto& [u, v] : detail::wrapped_uvs(mesh)) {
                        size_t s = slot_at(set, u * kAtlasSize, v * kAtlasSize);
                        // An armor piece's vertices in a slot its hideFlags take count as its own.
                        if (!sk && !which && std::find(own_and_taken.begin(), own_and_taken.end(), s) !=
                                                 own_and_taken.end())
                            s = own_and_taken.front();
                        // Hair's share of the face and of the ears/beard slot ("Hair extra (F)") is its scalp.
                        if (!sk && type == 6 && (s == kFaceSlot || s == kBeardSlot)) continue;
                        ++h[s];
                    }
                }
            }
        }
        for (auto& [what, slots] : hits) {
            const size_t want = expected(race, type, what == "overlap", what == "skin");
            // Armor skin meshes (the body skin they sample varies) and kinds whose every mesh was skipped.
            if (want == kNoSlot || slots.empty()) continue;
            const auto top = std::max_element(slots.begin(), slots.end(),
                                              [](const auto& a, const auto& b) { return a.second < b.second; });
            ++checked;
            if (top->first != want) {
                ++wrong;
                std::printf("[atlas] %s %s: most vertices in slot %zu, expected %zu (%s)\n", key.c_str(), what.c_str(),
                            top->first, want, atlas_slot_name(want));
            }
        }
    }
    std::printf("[atlas] %zu models, %zu (race, set, type, mesh kind) groups checked, %zu off\n", models, checked,
                wrong);
    CHECK(checked > 200);
    CHECK_EQ(wrong, size_t{0});
}

// Boots 0x125132BAB2's overlap model has four "runesh" meshes: three with a diffuse texture of their own (rune
// meshes, drawn with it) and one with none whose every vertex is in the boot overlap slot -- an ordinary atlas
// mesh (gw2-armor-atlas.md). The same split in three races' files.
CM_TEST(atlas_dat, the_rune_boots_overlap_has_one_atlas_mesh) {
    const char* path = castlemist::test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    if (!comp) return;
    constexpr uint64_t kRuneBoots = 0x125132BAB2ull;
    for (const auto& [race, file] : {std::pair{"HumanMale", 3288351u}, std::pair{"AsuraMale", 3287211u},
                                     std::pair{"SylvariFemale", 3288723u}}) {
        const cmp::CompositeRace* r = comp->race(race);
        CHECK(r != nullptr);
        if (!r) continue;
        const cmp::CompositeFileData& fd = r->file_data.at(kRuneBoots);
        CHECK_EQ(fd.mesh_overlap, file);
        auto model = detail::load_model(dat, file);
        CHECK(model.has_value());
        if (!model) continue;
        const cmp::BlitRectSet& set = comp->blit_sets.at(fd.blit_set);
        std::vector<size_t> textured;
        size_t atlas_meshes = 0, atlas_vertices = 0, in_slot = 0;
        for (const ModelMeshCPU& mesh : model->meshes) {
            CHECK_EQ(mesh.meshName, std::string("runesh"));
            if (mesh.materialIndex < model->materials.size() && model->materials[mesh.materialIndex].diffuseTex >= 0) {
                textured.push_back(mesh.vertices.size());
                continue;
            }
            ++atlas_meshes;
            atlas_vertices += mesh.vertices.size();
            for (const auto& [u, v] : detail::wrapped_uvs(mesh))
                in_slot += slot_at(set, u * kAtlasSize, v * kAtlasSize) == kBootsOverlapSlot;
        }
        std::printf("[atlas] %s %u: %zu textured meshes, %zu atlas mesh(es), %zu/%zu vertices in slot 2\n", race,
                    file, textured.size(), atlas_meshes, in_slot, atlas_vertices);
        CHECK_EQ(textured.size(), size_t{3});
        CHECK_EQ(atlas_meshes, size_t{1});
        CHECK(atlas_vertices > 0);
        CHECK_EQ(in_slot, atlas_vertices);
        if (std::string(race) == "HumanMale") {
            std::sort(textured.begin(), textured.end());
            CHECK(textured == (std::vector<size_t>{48, 126, 13102}));
            CHECK_EQ(atlas_vertices, size_t{4084});
        }
    }
}
