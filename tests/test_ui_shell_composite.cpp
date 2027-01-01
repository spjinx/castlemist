/// @file
/// @brief Tests for the shell's composite data viewer below the Slint surface
///        (castlemist/ui/shell_composite.h): the labels, the overview and its atlas
///        layouts, the race list, a race's overview, the part filter, the variants,
///        the part preview, and the session over hand-built bytes and a fake archive.
///
/// No Slint and no window here: the bridge into the classic pane needs the running
/// app and is covered by the shell tour instead.

#include "test_framework.h"

#include "castlemist/ui/shell_composite.h"
#include "castlemist/ui/shell_viewers.h"

#include <array>
#include <bit>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

using namespace castlemist::ui::shell;
namespace cmp = castlemist::composite;

namespace {

/// A name packed as the Composite packs it: a = 1 ... z = 26, first letter lowest.
uint64_t tok(const std::string& name) {
    uint64_t t = 0;
    for (size_t i = name.size(); i-- > 0;) t = (t << 5) | static_cast<uint64_t>(name[i] - 'a' + 1);
    return t;
}

cmp::CompositeFileData part(const std::string& name, uint8_t type, uint32_t mesh, uint32_t texture = 0) {
    cmp::CompositeFileData f;
    f.token = tok(name);
    f.type = type;
    f.mesh_base = mesh;
    f.texture_base = texture;
    return f;
}

/// Two races: a playable one with parts, a head, patterns and overrides, and an NPC
/// race whose looks wear the first race's parts.
cmp::Composite sample() {
    cmp::Composite c;
    c.chunk_version = 19;
    c.config_version = 15;
    c.bone_scales.resize(3);
    cmp::BlitRectSet heavy;
    heavy.name = "ArmorHeavy";
    heavy.width = heavy.height = 1024;
    heavy.rects = {{0, 512, 384, 1024}, {512, 0, 1024, 256}, {768, 512, 1024, 768}, {896, 768, 1024, 896}};
    heavy.rect_index = {0, 1, 2, 4};   // slots {0}, {1}, {2, 3}
    c.blit_sets.push_back(heavy);
    cmp::BlitRectSet odd;
    odd.name = "Odd";
    odd.width = odd.height = 512;
    odd.rects = {{0, 0, 256, 256}};
    odd.rect_index = {3, 1};           // not an offset table
    c.blit_sets.push_back(odd);

    cmp::CompositeRace a;
    a.name = "AsuraMale";
    a.name_token = 0x51;
    a.skeleton_file = 31210;
    for (auto f : {part("coath", 9, 40405, 151455), part("aconehatih", 11, 2659382, 2659393), part("facea", 5, 904264),
                   part("hairb", 6, 930141), part("skinbc", 0, 41502)}) {
        f.mask_dye = {151449, 0, 151453, 0};
        a.file_data.emplace(f.token, f);
        a.file_data_entries.push_back(f);
    }
    // A second entry with the coat's name, as a few races have: the map keeps the first.
    cmp::CompositeFileData again = part("coath", 9, 40406, 151456);
    again.mask_dye = {151449, 0, 151453, 0};
    a.file_data_entries.push_back(again);
    a.faces = {tok("facea")};
    a.hair_styles = {tok("hairb"), tok("ghost")};
    a.skin_styles = {{tok("skinbc"), 0, 0, 0}};
    a.skin_patterns = {{32625, 32615, 0, 32621, 32623, 32617}};
    a.anim_overrides = {{tok("raidh"), 1673241}};
    a.body_bone_scale_files = {"Average", "Thin"};
    // The shared list has them in another order than the race.
    a.body_bone_scales.resize(2);
    a.body_bone_scales[0].morph_weights = {{1, 0.5f}};
    a.body_bone_scales[1].morph_weights = {{2, 0.5f}};
    c.bone_scales[0] = a.body_bone_scales[1];
    c.bone_scales[1] = a.body_bone_scales[0];
    cmp::CompositeVariant v;
    v.token = tok("guard");
    v.bone_scale_index = 0;
    v.components = {{tok("coath"), {}}, {tok("ghost"), {}}};
    v.components[0].colors[0] = {1, 2, 3, 4, 5};
    a.variants.push_back(v);
    c.races.push_back(a);

    cmp::CompositeRace npc;
    npc.name = "CreatureAM";
    npc.name_token = 0x52;
    npc.variant_ref_race = 0x51;
    cmp::CompositeVariant w;
    w.token = tok("brute");
    w.bone_scale_index = 1;
    w.components = {{tok("coath"), {}}};
    npc.variants.push_back(w);
    c.races.push_back(npc);
    return c;
}

const OverviewSection* find_section(const std::vector<OverviewSection>& s, const std::string& title) {
    for (const OverviewSection& x : s)
        if (x.title == title) return &x;
    return nullptr;
}

/// A square of two triangles over the UV box (u0, v0) - (u1, v1), facing the default camera.
ModelPreview quad(float u0, float v0, float u1, float v1, const char* material = "armor") {
    ModelPreview m;
    ModelMeshCPU mesh;
    auto vert = [](float x, float z, float u, float v) {
        GVertex g{};
        g.px = x;
        g.pz = z;
        g.ny = -1;
        g.u = u;
        g.v = v;
        g.bwt[0] = 1;
        return g;
    };
    mesh.vertices = {vert(-1, -1, u0, v0), vert(1, -1, u1, v0), vert(1, 1, u1, v1), vert(-1, 1, u0, v1)};
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.materialIndex = 0;
    m.meshes.push_back(mesh);
    ModelMaterialCPU mat;
    mat.materialName = material;
    m.materials.push_back(mat);
    return m;
}

ModelTextureCPU solid(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    ModelTextureCPU t;
    t.width = w;
    t.height = h;
    t.fmt = "DXT1";
    for (int i = 0; i < w * h; ++i) t.rgba.insert(t.rgba.end(), {r, g, b, 255});
    return t;
}

/// The colour at the centre of a preview image.
std::array<uint8_t, 3> centre(const ImagePixels& p) {
    const uint8_t* c = p.rgba->data() + (static_cast<size_t>(p.height / 2) * p.width + p.width / 2) * 4;
    return {c[0], c[1], c[2]};
}

// ---- bytes for the session: the smallest file parse_composite accepts ----

struct Bytes {
    std::vector<uint8_t> b = std::vector<uint8_t>(4096, 0);
    size_t heap = 1024;
    Bytes() {
        std::memcpy(b.data(), "PF", 2);
        u16(2, 5);
        u16(6, 12);
        std::memcpy(b.data() + 8, "cmpc", 4);
        std::memcpy(b.data() + 12, "comp", 4);
        u16(20, 19);
        u16(28 + 48, 15);
    }
    void u16(size_t at, uint32_t v) { b[at] = v & 0xFF; b[at + 1] = (v >> 8) & 0xFF; }
    void u32(size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    void u64(size_t at, uint64_t v) { for (int i = 0; i < 8; ++i) b[at + i] = (v >> (8 * i)) & 0xFF; }
    void ptr(size_t at, size_t target) { u64(at, static_cast<uint64_t>(static_cast<int64_t>(target) - static_cast<int64_t>(at))); }
    size_t alloc(size_t n) { size_t at = heap; heap += n; return at; }
    void arr(size_t at, uint32_t count, size_t target) { u32(at, count); ptr(at + 4, target); }
    void wstr(size_t at, const std::string& s) {
        size_t t = alloc(2 * (s.size() + 1));
        for (size_t i = 0; i < s.size(); ++i) u16(t + 2 * i, static_cast<uint8_t>(s[i]));
        ptr(at, t);
    }
    void fileref(size_t at, uint32_t fid) {
        size_t t = alloc(4);
        u16(t, (fid - 1) % 0xFF00 + 0x100);
        u16(t + 2, (fid - 1) / 0xFF00 + 0x100);
        ptr(at, t);
    }
};

std::vector<uint8_t> one_race_bytes() {
    Bytes c;
    const size_t race = c.alloc(224);
    c.arr(28 + 36, 1, race);
    c.wstr(race, "SylvariFemale");
    const size_t fd = c.alloc(103);
    c.arr(race + 104, 1, fd);
    c.u64(fd, tok("coath"));
    c.b[fd + 8] = 9;
    c.fileref(fd + 18, 40405);
    c.fileref(fd + 74, 151455);
    return c.b;
}

/// A queue standing in for the UI thread's.
struct Loop {
    std::deque<std::function<void()>> q;
    std::mutex m;
    void post(std::function<void()> f) {
        std::lock_guard<std::mutex> lock(m);
        q.push_back(std::move(f));
    }
    void run() {
        for (;;) {
            std::function<void()> f;
            {
                std::lock_guard<std::mutex> lock(m);
                if (q.empty()) return;
                f = std::move(q.front());
                q.pop_front();
            }
            f();
        }
    }
};

struct FakeSource final : CompositeSource {
    int* models = nullptr;
    std::shared_ptr<ModelPreview> model(uint32_t fileId) override {
        if (models) ++*models;
        if (fileId != 40405) return nullptr;
        return std::make_shared<ModelPreview>(quad(0.05f, 0.55f, 0.3f, 0.95f));  // inside rect (0,512)-(384,1024)
    }
    bool texture(uint32_t fileId, ModelTextureCPU& out) override {
        if (fileId != 151455) return false;
        out = solid(8, 8, 200, 40, 40);
        return true;
    }
};

} // namespace

CM_TEST(shell_composite, labels_read_as_people_write_them) {
    CHECK_EQ(composite_count_label(0), std::string("0"));
    CHECK_EQ(composite_count_label(19), std::string("19"));
    CHECK_EQ(composite_count_label(999), std::string("999"));
    CHECK_EQ(composite_count_label(12345), std::string("12,345"));
    CHECK_EQ(composite_count_label(3879), std::string("3,879"));
    CHECK_EQ(composite_count_label(1234567), std::string("1,234,567"));
    CHECK_EQ(composite_token_name(tok("aconehatih")), std::string("aconehatih"));
    CHECK_EQ(composite_token_name(31), std::string("0x1F"));  // 31 is no letter
    CHECK_EQ(composite_slot_name(9), std::string("coat"));
    CHECK_EQ(composite_slot_name(14), std::string("shoulders"));
    CHECK_EQ(composite_slot_name(15), std::string(""));
    CHECK_EQ(composite_filter_count(3, 3, "part"), std::string("3 parts"));
    CHECK_EQ(composite_filter_count(1, 3879, "part"), std::string("1 of 3,879 parts"));
    CHECK_EQ(composite_filter_count(1, 1, "variant"), std::string("1 variant"));
}

CM_TEST(shell_composite, the_doc_sorts_parts_by_name_and_finds_the_variant_race) {
    auto doc = make_composite_doc(sample());
    CHECK_EQ(doc->parts.size(), size_t{2});
    const auto& parts = doc->parts[0];
    CHECK_EQ(parts.size(), size_t{6});
    CHECK_EQ(parts[0].name, std::string("aconehatih"));
    CHECK_EQ(parts[1].name, std::string("coath"));
    CHECK_EQ(parts[5].name, std::string("skinbc"));
    // Both coat entries are listed, the first in file order first.
    CHECK_EQ(parts[1].fd->mesh_base, 40405u);
    CHECK(parts[1].first);
    CHECK_EQ(parts[1].same_name, 2);
    CHECK_EQ(parts[2].fd->mesh_base, 40406u);
    CHECK(!parts[2].first);
    CHECK_EQ(parts[2].entry, 5);
    CHECK_EQ(parts[0].same_name, 1);
    CHECK_EQ(composite_part_of(*doc, 0, tok("coath")), 1);
    CHECK_EQ(composite_part_of(*doc, 0, tok("ghost")), -1);
    CHECK_EQ(composite_part_of(*doc, 7, tok("coath")), -1);
    CHECK_EQ(doc->variant_race[0], -1);
    CHECK_EQ(doc->variant_race[1], 0);
}

CM_TEST(shell_composite, the_overview_names_versions_and_draws_each_atlas) {
    auto doc = make_composite_doc(sample());
    const std::string s = composite_summary(*doc);
    CHECK(s.find("Chunk version 19, config version 15, 3 shared bone scales.") != std::string::npos);

    const cmp::BlitRectSet& heavy = doc->comp->blit_sets[0];
    CHECK_EQ(composite_rect_slot(heavy, 0), 0);
    CHECK_EQ(composite_rect_slot(heavy, 1), 1);
    CHECK_EQ(composite_rect_slot(heavy, 2), 2);
    CHECK_EQ(composite_rect_slot(heavy, 3), 2);
    CHECK_EQ(composite_rect_slot(heavy, 4), -1);
    CHECK_EQ(composite_rect_slot(doc->comp->blit_sets[1], 0), -1);

    const auto atlases = composite_atlases(*doc->comp);
    CHECK_EQ(atlases.size(), size_t{2});
    CHECK_EQ(atlases[0].name, std::string("ArmorHeavy"));
    CHECK_EQ(atlases[0].facts, std::string("1024 \xC3\x97 1024 \xC2\xB7 4 rects"));
    CHECK_EQ(atlases[0].rects.size(), size_t{4});
    CHECK_NEAR(atlases[0].rects[0].y, 0.5f, 1e-6f);
    CHECK_NEAR(atlases[0].rects[0].w, 0.375f, 1e-6f);
    CHECK_NEAR(atlases[0].rects[0].h, 0.5f, 1e-6f);
    CHECK_EQ(atlases[0].rects[3].label, std::string("3"));
    CHECK(atlases[0].rects[3].tip.find("(896, 768)") != std::string::npos);
    CHECK(atlases[0].rects[3].tip.find("slot 2: boot overlap") != std::string::npos);
    CHECK(atlases[0].rects[3].tip.find("UNPROVEN") == std::string::npos);
    CHECK(atlases[1].rects[0].tip.find("slot") == std::string::npos);
    CHECK_EQ(atlases[1].facts, std::string("512 \xC3\x97 512 \xC2\xB7 1 rect"));
}

CM_TEST(shell_composite, the_race_list_counts_parts_and_variants) {
    auto doc = make_composite_doc(sample());
    const auto rows = composite_race_rows(*doc);
    CHECK_EQ(rows.size(), size_t{2});
    CHECK_EQ(rows[0].name, std::string("AsuraMale"));
    CHECK_EQ(rows[0].counts, std::string("6 parts \xC2\xB7 1 variant"));
    CHECK_EQ(rows[1].counts, std::string("0 parts \xC2\xB7 1 variant"));
}

CM_TEST(shell_composite, a_race_overview_links_parts_and_files) {
    auto doc = make_composite_doc(sample());
    const auto sections = composite_race_overview(*doc, 0);
    const OverviewSection* facts = find_section(sections, "Race");
    CHECK(facts != nullptr);
    CHECK_EQ(facts->cells[0].text, std::string("Skeleton"));
    CHECK_EQ(facts->cells[0].sub, std::string("31210"));
    CHECK(facts->cells[0].kind == CellKind::File);
    CHECK_EQ(facts->cells[0].value, 31210u);
    CHECK_EQ(facts->cells[1].sub, std::string("6 (1 repeat a name)"));
    CHECK(facts->cells[1].tip.find("UNPROVEN") != std::string::npos);

    const OverviewSection* hair = find_section(sections, "Hair styles");
    CHECK(hair != nullptr);
    CHECK(hair->kind == SectionKind::Chips);
    CHECK_EQ(hair->count, std::string("2"));
    CHECK(hair->cells[0].kind == CellKind::Part);
    CHECK_EQ(hair->cells[0].value, static_cast<uint32_t>(composite_part_of(*doc, 0, tok("hairb"))));
    CHECK(hair->cells[1].kind == CellKind::Muted);  // "ghost" is no part of the race
    CHECK(find_section(sections, "Ears") == nullptr);

    const OverviewSection* patterns = find_section(sections, "Skin patterns");
    CHECK(patterns != nullptr);
    CHECK_EQ(patterns->columns.size(), size_t{7});
    CHECK_EQ(patterns->cells.size(), size_t{7});
    CHECK_EQ(patterns->cells[1].value, 32625u);
    CHECK(patterns->cells[3].kind == CellKind::Muted);  // no feet mask

    const OverviewSection* styles = find_section(sections, "Body styles");
    CHECK(styles != nullptr);
    CHECK(styles->cells[1].kind == CellKind::Part);

    const OverviewSection* anims = find_section(sections, "Animation overrides");
    CHECK(anims != nullptr);
    CHECK(anims->kind == SectionKind::Pairs);
    CHECK_EQ(anims->cells[0].text, std::string("raidh"));
    CHECK_EQ(anims->cells[0].sub, std::string("1673241"));
    CHECK(anims->cells[0].kind == CellKind::File);

    CHECK(composite_race_overview(*doc, 5).empty());
}

CM_TEST(shell_composite, the_part_filter_takes_a_name_or_an_id) {
    auto doc = make_composite_doc(sample());
    CHECK_EQ(composite_part_filter(*doc, 0, "").size(), size_t{6});
    CHECK(composite_part_filter(*doc, 0, " COAT ") == (std::vector<int>{1, 2}));
    CHECK(composite_part_filter(*doc, 0, "265") == std::vector<int>{0});        // mesh id prefix
    CHECK(composite_part_filter(*doc, 0, "151453").size() == 6);                 // a dye mask every part has
    CHECK(composite_part_filter(*doc, 0, "151455") == std::vector<int>{1});     // the coat's texture
    CHECK(composite_part_filter(*doc, 0, "999999999999").empty());
    CHECK(composite_part_filter(*doc, 0, "zzz").empty());
    CHECK(composite_part_filter(*doc, 9, "").empty());
}

CM_TEST(shell_composite, variants_list_their_looks_and_resolve_parts) {
    auto doc = make_composite_doc(sample());
    auto rows = composite_variant_rows(*doc, 0, "");
    CHECK_EQ(rows.size(), size_t{1});
    CHECK_EQ(rows[0].name, std::string("guard"));
    CHECK_EQ(rows[0].components, std::string("2"));
    CHECK_EQ(rows[0].preset, std::string("Thin"));
    CHECK_EQ(rows[0].names, std::string("coath, ghost"));
    CHECK_EQ(composite_variant_rows(*doc, 0, "GHO").size(), size_t{1});
    CHECK(composite_variant_rows(*doc, 0, "nothing").empty());
    // The NPC race's looks name the physiques of the race they use.
    CHECK_EQ(composite_variant_rows(*doc, 1, "")[0].preset, std::string("Average"));
    {
        // One that is no body type of the race keeps its number.
        auto c = sample();
        c.races[0].variants[0].bone_scale_index = 2;
        CHECK_EQ(composite_variant_rows(*make_composite_doc(std::move(c)), 0, "")[0].preset, std::string("build #2"));
    }
    {
        // A look with no build index (all ones) says so, not a huge number.
        auto c = sample();
        c.races[0].variants[0].bone_scale_index = 0xFFFFFFFFu;
        CHECK_EQ(composite_variant_rows(*make_composite_doc(std::move(c)), 0, "")[0].preset, std::string("no build"));
    }

    const OverviewSection d = composite_variant_detail(*doc, 0, 0);
    CHECK_EQ(d.columns.size(), size_t{6});
    CHECK_EQ(d.cells.size(), size_t{6 * (2 + 5)});
    CHECK(d.cells[0].kind == CellKind::Part);
    CHECK_EQ(d.cells[1].text, std::string("9 coat"));
    CHECK_EQ(d.cells[2].text, std::string("1 2 3 4 5"));
    CHECK(d.cells[6].kind == CellKind::Muted);
    CHECK(d.note.find("UNPROVEN") != std::string::npos);
    // In the NPC race the coat is the other race's: named, not a link.
    const OverviewSection n = composite_variant_detail(*doc, 1, 0);
    CHECK(n.cells[0].kind == CellKind::Muted);
    CHECK(n.cells[0].tip.find("AsuraMale") != std::string::npos);
    CHECK_EQ(n.cells[1].text, std::string("9 coat"));
    CHECK(composite_variant_detail(*doc, 0, 3).cells.empty());
}

CM_TEST(shell_composite, a_preview_puts_the_texture_where_the_uvs_point) {
    const cmp::Composite c = sample();
    const cmp::CompositeFileData& coat = c.races[0].file_data.at(tok("coath"));
    const ModelPreview m = quad(0.05f, 0.55f, 0.3f, 0.95f);   // inside rect 0, (0,512)-(384,1024)
    const ModelTextureCPU red = solid(8, 8, 200, 40, 40);
    PartPreview p = compose_part_preview(c, coat, &m, &red, 64);
    CHECK(p.mesh.valid());
    CHECK(p.texture.valid());
    CHECK_EQ(p.texture.width, 8);
    CHECK_EQ(p.atlas_rect, 0);
    CHECK(p.mesh_note.find("rect 0 of ArmorHeavy") != std::string::npos);
    CHECK(p.texture_note.find("8 \xC3\x97 8") != std::string::npos);
    // The texture at 2x from the rect's corner covers (0,512)-(16,528) only: the
    // quad's middle samples the atlas's grey, its corner the red.
    auto mid = centre(p.mesh);
    CHECK(mid[0] == mid[1]);

    const ModelPreview corner = quad(0.0f, 0.5f, 0.012f, 0.512f);  // within the red block
    p = compose_part_preview(c, coat, &corner, &red, 64);
    mid = centre(p.mesh);
    CHECK(mid[0] > mid[1] * 2);

    // UVs over the whole square fit no rect: the texture itself.
    const ModelPreview whole = quad(0.0f, 0.0f, 1.0f, 1.0f);
    p = compose_part_preview(c, coat, &whole, &red, 64);
    CHECK_EQ(p.atlas_rect, -1);
    CHECK(p.mesh_note.find("whole mesh") != std::string::npos);
    mid = centre(p.mesh);
    CHECK(mid[0] > mid[1] * 2);

    // A model that is all cloth (hanging hair) draws its cloth pieces.
    ModelPreview cloth_only = quad(0.05f, 0.55f, 0.3f, 0.95f);
    ClothPieceCPU piece;
    piece.vertices = cloth_only.meshes[0].vertices;
    piece.indices = cloth_only.meshes[0].indices;
    cloth_only.clothPieces.push_back(piece);
    cloth_only.meshes.clear();
    p = compose_part_preview(c, coat, &cloth_only, &red, 64);
    CHECK(p.mesh.valid());
    CHECK(p.mesh_note.find("1 mesh (1 cloth)") != std::string::npos);
    cloth_only.clothPieces.clear();
    p = compose_part_preview(c, coat, &cloth_only, &red, 64);
    CHECK(!p.mesh.valid());
    CHECK(p.mesh_note.find("no geometry") != std::string::npos);

    p = compose_part_preview(c, coat, nullptr, nullptr, 64);
    CHECK(!p.mesh.valid());
    CHECK(!p.texture.valid());
    CHECK(p.mesh_note.find("did not load") != std::string::npos);
    CHECK(p.texture_note.find("did not decode") != std::string::npos);
}

CM_TEST(shell_composite, the_session_parses_on_its_worker_and_draws_a_part) {
    Loop loop;
    int changes = 0, models = 0;
    CompositeSession::Env env;
    env.open = [&models] {
        auto s = std::make_unique<FakeSource>();
        s->models = &models;
        return s;
    };
    env.post = [&loop](std::function<void()> f) { loop.post(std::move(f)); };
    env.changed = [&changes] { ++changes; };
    env.thumb = 48;
    CompositeSession session(env);
    session.open(131797, std::make_shared<const std::vector<uint8_t>>(one_race_bytes()));
    CHECK(session.state().loading);
    CHECK_EQ(session.state().base, 131797u);
    session.drain();
    loop.run();
    CHECK(!session.state().loading);
    CHECK_EQ(session.state().error, std::string(""));
    CHECK(session.state().doc != nullptr);
    CHECK_EQ(session.state().doc->comp->config_version, 15u);
    CHECK_EQ(session.state().doc->parts[0].size(), size_t{1});
    CHECK(changes >= 1);

    session.preview_part(0, 0);
    CHECK(session.state().preview_loading);
    session.drain();
    loop.run();
    CHECK(!session.state().preview_loading);
    CHECK(session.state().preview != nullptr);
    CHECK(session.state().preview->mesh.valid());
    CHECK(session.state().preview->texture.valid());
    CHECK_EQ(models, 1);

    // A part that is not there says why instead of loading forever.
    session.preview_part(0, 7);
    session.drain();
    loop.run();
    CHECK(!session.state().preview_loading);
    CHECK(session.state().preview_error.find("no such part") != std::string::npos);

    // A newer open drops what the worker still owes the old one.
    session.preview_part(0, 0);
    session.open(1, std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>(64, 0)));
    session.drain();
    loop.run();
    CHECK(session.state().preview == nullptr);
    CHECK(session.state().error.find("invalid Composite packfile header") != std::string::npos);
    CHECK(session.state().doc == nullptr);

    session.close();
    session.drain();
    loop.run();
    CHECK(!session.state().open);
}

CM_TEST(shell_composite, the_registry_gives_the_composite_its_card) {
    EntryFacts f;
    f.loaded = true;
    f.kind = PreviewKind::Text;   // the classic pane's summary text
    f.text_view = true;
    f.composite_doc = true;
    CHECK_EQ(std::string(pick_viewer(f).id), std::string("composite"));
    CHECK(pick_viewer(f).host == ViewerHost::SlintCard);
    CHECK(find_viewer("composite") != nullptr);
    f.composite_doc = false;
    CHECK_EQ(std::string(pick_viewer(f).id), std::string("text.view"));
}
