/// @file
/// @brief The material viewer below the Slint surface (castlemist/ui/shell_material.h):
///        the rows the card draws and the session, on the hand-built AMAT of
///        material_view_fixture.h, plus the viewer registry's pick.

#include "test_framework.h"
#include "gw2_fixture.h"
#include "castlemist/extract/model_types.h"

#include "material_view_fixture.h"

#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_material.h"
#include "castlemist/ui/shell_viewers.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace cm = castlemist::ui::shell;
namespace ex = castlemist::extract;
namespace mf = material_fixture;

namespace {

const ex::AmatView& doc() {
    static const ex::AmatView d = ex::read_material(mf::amat(), mf::material_template());
    return d;
}

} // namespace

CM_TEST(shell_material, the_summary_and_facts_say_what_the_file_holds) {
    CHECK_EQ(cm::material_summary(doc()), std::string("BGFX v3 \xC2\xB7 2 techniques \xC2\xB7 3 programs \xC2\xB7 2 samplers"));
    const std::vector<cm::MaterialFact> f = cm::material_facts(doc());
    auto value = [&](const std::string& label) {
        for (const cm::MaterialFact& x : f) if (x.label == label) return x.value;
        return std::string("(missing)");
    };
    CHECK_EQ(value("Sort order"), std::string("1"));
    CHECK_EQ(value("Flags"), std::string("0x0000004C"));
    CHECK_EQ(value("Texture array range"), std::string("1"));
    CHECK_EQ(value("Programs"), std::string("2 vertex, 1 pixel"));
    CHECK_EQ(value("Effects"), std::string("3"));
    CHECK_EQ(value("Chunks"), std::string("GRMT v6 \xC2\xB7 BGFX v3 \xC2\xB7 TOOL v3"));
    CHECK_EQ(value("Description"), std::string("Hand-built test material"));
    CHECK_EQ(value("Tint colour"), std::string("1, 0.5, 0.25, 1"));
    const std::vector<cm::MaterialSlotChip> chips = cm::material_slot_chips(doc());
    CHECK_EQ(chips.size(), size_t(2));
    if (chips.size() == 2) {
        CHECK_EQ(chips[0].index, std::string("0"));
        CHECK_EQ(chips[0].name, std::string("diffuse"));
        CHECK(chips[1].tip.find("Normal map") == 0);
    }
}

CM_TEST(shell_material, the_tree_lists_techniques_and_effects_in_order) {
    const std::vector<cm::MaterialTreeRow> rows = cm::material_tree_rows(doc());
    // high: header + 2 effects; low: header + 1 effect. One pass each: no pass rows.
    CHECK_EQ(rows.size(), size_t(5));
    if (rows.size() != 5) return;
    CHECK(rows[0].kind == cm::MaterialTreeKind::Technique);
    CHECK_EQ(rows[0].title, std::string("Technique 0"));
    CHECK_EQ(rows[0].sub, std::string("high \xC2\xB7 0x300159D6"));
    CHECK(rows[1].kind == cm::MaterialTreeKind::Effect);
    CHECK_EQ(rows[1].title, std::string("base"));
    CHECK_EQ(rows[1].state, std::string("default"));
    CHECK_EQ(rows[1].pixel, 2);
    CHECK_EQ(rows[1].vertex.size(), size_t(2));
    if (rows[1].vertex.size() == 2) {
        CHECK_EQ(rows[1].vertex[1].variant, 1);
        CHECK_EQ(rows[1].vertex[1].shader, 1);
    }
    CHECK_EQ(rows[2].title, std::string("blend"));
    CHECK_EQ(rows[2].state, std::string("blend src-alpha, inv-src-alpha, alpha ref 128"));
    CHECK_EQ(rows[2].flags, std::string("no depth write"));
    CHECK_EQ(rows[3].title, std::string("Technique 1"));
}

CM_TEST(shell_material, the_shader_list_names_who_uses_each_shader) {
    const std::vector<cm::MaterialShaderRow> rows = cm::material_shader_rows(doc());
    CHECK_EQ(rows.size(), size_t(3));
    if (rows.size() != 3) return;
    CHECK_EQ(rows[0].label, std::string("#0"));
    CHECK_EQ(rows[0].stage, std::string("vertex"));
    CHECK_EQ(rows[0].instructions, std::string("75 instr."));
    CHECK_EQ(rows[0].users, std::string("base/0"));
    CHECK_EQ(rows[1].users, std::string("base/1, blend/0"));
    CHECK_EQ(rows[2].stage, std::string("pixel"));
    CHECK_EQ(rows[2].users, std::string("base, blend"));
    CHECK_FALSE(rows[0].unproven);
}

CM_TEST(shell_material, the_shader_filter_takes_numbers_stages_and_effects) {
    CHECK_EQ(cm::material_shader_filter(doc(), "").size(), size_t(3));
    CHECK(cm::material_shader_filter(doc(), "#1") == std::vector<int>{1});
    CHECK(cm::material_shader_filter(doc(), "2") == std::vector<int>{2});
    CHECK(cm::material_shader_filter(doc(), "pixel") == std::vector<int>{2});
    CHECK(cm::material_shader_filter(doc(), "vert") == (std::vector<int>{0, 1}));
    CHECK(cm::material_shader_filter(doc(), "blend") == (std::vector<int>{1, 2}));
    CHECK(cm::material_shader_filter(doc(), "ps_5") == std::vector<int>{2});
    CHECK(cm::material_shader_filter(doc(), "#9").empty());
}

CM_TEST(shell_material, a_shader_shows_its_tables) {
    CHECK_EQ(cm::material_shader_title(doc(), 0), std::string("Program #0"));
    const std::string facts = cm::material_shader_facts(doc(), 0);
    CHECK(facts.find("vertex \xC2\xB7 vs_5_0 \xC2\xB7 75 instructions \xC2\xB7 bgfx VSH v11") == 0);
    CHECK(facts.find("UNPROVEN") == std::string::npos);
    const std::vector<cm::MaterialInfoRow> left = cm::material_shader_left(doc(), 0);
    CHECK(left.size() >= 6);
    if (left.size() >= 6) {
        CHECK(left[0].kind == cm::MaterialInfoKind::Heading);
        CHECK_EQ(left[0].a, std::string("Uniforms"));
        CHECK_EQ(left[2].a, std::string("ViewProjection"));
        CHECK_EQ(left[2].b, std::string("mat4"));
        CHECK_EQ(left[2].c, std::string("cb0[1..4]"));
    }
    const std::vector<cm::MaterialInfoRow> right = cm::material_shader_right(doc(), 0);
    bool position = false, sv = false, attributes = false;
    for (const cm::MaterialInfoRow& r : right) {
        if (r.a == "POSITION" && r.b == "v0.xyz" && r.c == "float") position = true;
        if (r.a == "SV_POSITION" && r.b == "o1.xyzw") sv = true;
        if (r.a == "Position, Normal, Tangent, Bitangent, TexCoord0") attributes = true;
    }
    CHECK(position);
    CHECK(sv);
    CHECK(attributes);
    // The pixel shader: its texture names the material slot it binds.
    const std::vector<cm::MaterialInfoRow> pl = cm::material_shader_left(doc(), 2);
    bool texture = false, constant = false;
    for (const cm::MaterialInfoRow& r : pl) {
        if (r.a == "diffuse" && r.b == "slot 0 diffuse") texture = true;
        if (r.a == "high" && r.b == "token") constant = true;
    }
    CHECK(texture);
    CHECK(constant);
    // A pixel shader has no vertex attributes section when the blob lists none.
    for (const cm::MaterialInfoRow& r : cm::material_shader_right(doc(), 2)) CHECK(r.a != "Vertex attributes");
    // Out of range: nothing.
    CHECK(cm::material_shader_left(doc(), 9).empty());
    CHECK(cm::material_shader_facts(doc(), -1).empty());
}

CM_TEST(shell_material, engine_global_textures_use_the_renderers_names) {
    ex::AmatView d = doc();
    ex::AmatViewShader& s = d.shaders[2];
    s.samplers.clear();
    for (uint32_t id : {33u, 34u, 35u, 37u, 36u, 0xFFFFFFFFu}) {
        ex::AmatViewSamplerBind b;
        b.name = "t" + std::to_string(id);
        b.texture_index = id;
        s.samplers.push_back(b);
    }
    auto label = [&](const std::string& name) {
        for (const cm::MaterialInfoRow& r : cm::material_shader_left(d, 2)) if (r.a == name) return r.b;
        return std::string("(missing)");
    };
    CHECK_EQ(label("t33"), std::string("environment cubemap"));
    CHECK_EQ(label("t34"), std::string("light buffer"));
    CHECK_EQ(label("t35"), std::string("scene depth"));
    CHECK_EQ(label("t37"), std::string("shadow map"));
    CHECK_EQ(label("t36"), std::string("engine global 36"));
    CHECK_EQ(label("t4294967295"), std::string("engine texture"));
}

CM_TEST(shell_material, an_unproven_blob_says_so) {
    ex::AmatView d = doc();
    d.shaders[0].blob.push_back(0);
    ex::read_shader_blob(d.shaders[0]);
    CHECK(cm::material_shader_facts(d, 0).find("(UNPROVEN)") != std::string::npos);
    bool heading = false;
    for (const cm::MaterialInfoRow& r : cm::material_shader_right(d, 0)) heading |= r.a == "UNPROVEN";
    CHECK(heading);
    CHECK(cm::material_shader_rows(d)[0].unproven);
}

// The session reads on its worker and publishes on the "UI thread" (here: a queue the
// test drains); only the newest open counts.
CM_TEST(shell_material, the_session_reads_on_its_worker_and_keeps_the_newest) {
    std::deque<std::function<void()>> posted;
    std::mutex m;
    int changes = 0;
    auto tpl = std::make_shared<const nlohmann::json>(mf::material_template());
    cm::MaterialSession::Env env;
    env.post = [&](std::function<void()> f) { std::lock_guard<std::mutex> lk(m); posted.push_back(std::move(f)); };
    env.tpl = [tpl] { return tpl; };
    env.changed = [&] { ++changes; };
    cm::MaterialSession s(env);
    auto pump = [&] {
        s.drain();
        std::deque<std::function<void()>> q;
        { std::lock_guard<std::mutex> lk(m); q.swap(posted); }
        for (auto& f : q) f();
    };
    auto bytes = std::make_shared<const std::vector<uint8_t>>(mf::amat());
    s.open(7, bytes);
    CHECK(s.state().loading);
    CHECK_EQ(s.state().base, 7u);
    pump();
    CHECK_FALSE(s.state().loading);
    CHECK(s.state().doc != nullptr);
    CHECK_EQ(s.state().error, std::string());
    if (s.state().doc) CHECK_EQ(s.state().doc->shaders.size(), size_t(3));
    // A second open before the first lands: only the second shows.
    s.open(8, std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1, 2, 3}));
    s.open(9, bytes);
    pump();
    CHECK_EQ(s.state().base, 9u);
    CHECK(s.state().doc != nullptr);
    CHECK_EQ(s.state().error, std::string());
    // Not an AMAT: the error says so.
    s.open(10, std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{1, 2, 3}));
    pump();
    CHECK_FALSE(s.state().error.empty());
    s.close();
    CHECK(s.state().doc == nullptr);
    CHECK(changes > 0);
}

CM_TEST(shell_material, a_session_without_a_template_says_why) {
    std::deque<std::function<void()>> posted;
    cm::MaterialSession::Env env;
    env.post = [&](std::function<void()> f) { posted.push_back(std::move(f)); };
    env.tpl = [] { return std::shared_ptr<const nlohmann::json>(); };
    cm::MaterialSession s(env);
    s.open(1, std::make_shared<const std::vector<uint8_t>>(mf::amat()));
    s.drain();
    for (auto& f : posted) f();
    CHECK(s.state().error.find("template") != std::string::npos);
}

CM_TEST(shell_material, refreshing_the_index_keeps_the_shader_document) {
    std::deque<std::function<void()>> posted;
    cm::MaterialSession::Env env;
    env.post = [&](auto f) { posted.push_back(std::move(f)); };
    int reads = 0;
    env.tpl = [&] {
        ++reads;
        return std::make_shared<const nlohmann::json>(mf::material_template());
    };
    bool available = false;
    env.models = [&](uint32_t) -> std::optional<cm::MaterialModels> {
        if (!available) return std::nullopt;
        return cm::MaterialModels{};
    };
    cm::MaterialSession s(env);
    auto pump = [&] {
        s.drain();
        std::deque<std::function<void()>> q;
        q.swap(posted);
        for (auto& f : q) f();
    };
    s.open(1, std::make_shared<const std::vector<uint8_t>>(mf::amat()));
    s.drain();  // index changes before the document lands
    available = true;
    s.refresh_models();
    pump();
    pump();
    const auto original = s.state().doc;
    const auto serial = s.state().serial;
    CHECK(original && !original->shaders.empty());
    CHECK(s.state().usage == "Used by 0 models");
    available = false;
    s.refresh_models();
    pump();
    CHECK(s.state().usage.find("Update the Index") != std::string::npos);
    CHECK(s.state().doc == original);
    CHECK_EQ(s.state().serial, serial);
    CHECK_EQ(reads, 1);
}

CM_TEST(shell_material, previews_only_matching_meshes_and_drops_stale_results) {
    std::deque<std::function<void()>> posted;
    cm::MaterialSession::Env env;
    env.post = [&](auto f) { posted.push_back(std::move(f)); };
    env.tpl = [] { return std::make_shared<const nlohmann::json>(mf::material_template()); };
    env.models = [](uint32_t base) -> std::optional<cm::MaterialModels> {
        if (base == 2) return cm::MaterialModels{};
        if (base == 3) return std::nullopt;
        return cm::MaterialModels{{4, 11, 99, 3, {}}, {5, 12, 98, 2, {99}}};
    };
    env.load = [](uint32_t id) {
        auto model = std::make_shared<ModelPreview>();
        model->materials.resize(1);
        model->materials[0].materialFile = id == 12 ? 99 : 100;
        model->materials[0].diffuseTex = 0;
        auto& tex = model->textures.emplace_back();
        tex.width = 2;
        tex.height = 1;
        // The mesh uses the opaque red half. Only the cube samples the masked green half.
        tex.rgba = {255, 0, 0, 255, 0, 255, 0, 0};
        auto& mesh = model->meshes.emplace_back();
        mesh.vertices.resize(3);
        mesh.vertices[1].px = 1;
        mesh.vertices[2].pz = 1;
        mesh.indices = {0, 1, 2};
        return model;
    };
    cm::MaterialSession s(env);
    auto pump = [&] {
        s.drain();
        std::deque<std::function<void()>> q;
        q.swap(posted);
        for (auto& f : q) f();
    };
    const auto bytes = std::make_shared<const std::vector<uint8_t>>(mf::amat());
    s.open(1, bytes);
    pump();
    CHECK(s.state().usage == "Used by 2 models");
    CHECK(s.state().previewing);
    pump();
    CHECK_EQ(s.state().preview_row, 1);  // first model has only an unrelated mesh
    CHECK(s.state().preview.valid());
    // Both thumbnails must use the red diffuse map, not the renderer's grey fallback.
    for (const auto* image : {&s.state().preview, &s.state().cube}) {
        CHECK(image->valid());
        if (!image->valid()) continue;
        size_t red = 0;
        const auto& rgba = *image->rgba;
        for (size_t i = 0; i < rgba.size(); i += 4)
            if (rgba[i] && !rgba[i + 1] && !rgba[i + 2] && rgba[i + 3]) ++red;
        CHECK(red > 100);
    }
    const auto cube = s.state().cube.rgba;
    if (cube) {
        size_t green = 0;
        for (size_t i = 0; i < cube->size(); i += 4)
            if ((*cube)[i + 1] && (*cube)[i + 3] == 255) ++green;
        CHECK(green > 100);
    }
    const auto preview = s.state().preview.rgba;
    s.preview(1);
    pump();
    CHECK(s.state().cube.rgba == cube && s.state().preview.rgba == preview);
    const auto serial = s.state().serial;
    s.preview(0);
    CHECK(!s.state().cube.valid());
    s.drain();  // its failure is posted but has not landed
    s.preview(1);
    pump();
    CHECK_EQ(s.state().serial, serial);
    CHECK_EQ(s.state().preview_row, 1);
    CHECK(s.state().preview.valid());
    s.preview(0);
    pump();
    CHECK(!s.state().preview.valid());
    CHECK(!s.state().cube.valid());
    CHECK(!s.state().preview_note.empty());
    s.preview(1);
    s.drain();
    s.open(2, bytes);
    pump();
    CHECK(s.state().usage == "Used by 0 models");
    CHECK(!s.state().preview.valid());
    s.open(3, bytes);
    pump();
    CHECK(s.state().usage.find("Update the Index") != std::string::npos);
    CHECK(!s.state().models);
}

namespace {

// A session on the fixture AMAT whose results the test applies itself.
struct Bench {
    std::deque<std::function<void()>> posted;
    std::vector<ex::PreviewShape> drew;   // what the shader was asked to draw
    bool shader_draws = true;
    std::shared_ptr<cm::MaterialShader> shader;
    std::unique_ptr<cm::MaterialSession> s;
    Bench() {
        cm::MaterialSession::Env env;
        env.post = [this](auto f) { posted.push_back(std::move(f)); };
        env.tpl = [] { return std::make_shared<const nlohmann::json>(mf::material_template()); };
        env.models = [](uint32_t base) -> std::optional<cm::MaterialModels> {
            if (base == 3) return std::nullopt;                      // no index
            if (base == 2) return cm::MaterialModels{};              // no model uses it
            return cm::MaterialModels{{4, 11, 99, 1, {}}};
        };
        env.load = [](uint32_t) {
            auto model = std::make_shared<ModelPreview>();
            model->materials.resize(1);
            model->materials[0].materialFile = 99;
            model->materials[0].diffuseTex = 0;
            auto& tex = model->textures.emplace_back();
            tex.width = tex.height = 1;
            tex.rgba = {255, 0, 0, 255};
            auto& mesh = model->meshes.emplace_back();
            mesh.vertices.resize(3);
            mesh.vertices[1].px = 1;
            mesh.vertices[2].pz = 1;
            mesh.indices = {0, 1, 2};
            return model;
        };
        env.shader = [this](uint32_t, uint32_t, uint32_t) {
            return shader ? std::make_shared<cm::MaterialShader>(*shader) : nullptr;
        };
        env.draw = [this](const cm::MaterialShader&, ex::PreviewShape shape, int size, std::vector<uint8_t>& rgba) {
            drew.push_back(shape);
            rgba.assign(static_cast<size_t>(size) * size * 4, 40);
            if (shader_draws) std::fill_n(rgba.begin() + 4000, 4000, uint8_t{200});
            return true;
        };
        s = std::make_unique<cm::MaterialSession>(env);
    }
    void open(uint32_t base) {
        s->open(base, std::make_shared<const std::vector<uint8_t>>(mf::amat()));
        for (int i = 0; i < 3; ++i) {
            s->drain();
            std::deque<std::function<void()>> q;
            q.swap(posted);
            for (auto& f : q) f();
        }
    }
    const cm::MaterialState& state() const { return s->state(); }
};

std::shared_ptr<cm::MaterialShader> some_shader() {
    auto m = std::make_shared<cm::MaterialShader>();
    m->material.ok = true;
    return m;
}

} // namespace

CM_TEST(shell_material, the_shape_choice_draws_with_the_game_shader_and_is_kept) {
    Bench b;
    b.shader = some_shader();
    b.open(1);
    CHECK(b.state().shown == cm::MaterialShape::Model);
    CHECK(b.state().picture.pixels.rgba == b.state().preview.rgba);
    CHECK_FALSE(b.state().picture.game_shader);
    CHECK(b.state().picture.label.find("game shader") == std::string::npos);
    CHECK(b.drew.empty());   // nothing is drawn before it is asked for
    b.s->set_shape(cm::MaterialShape::Box);
    CHECK(b.drew == std::vector<ex::PreviewShape>{ex::PreviewShape::Box});
    CHECK(b.state().picture.game_shader);
    CHECK(b.state().picture.label.find("game shader") != std::string::npos);
    b.s->set_shape(cm::MaterialShape::Sphere);
    b.s->set_shape(cm::MaterialShape::Box);
    CHECK_EQ(b.drew.size(), size_t(2));   // the box was kept
    b.s->backdrop_changed();              // another theme: drawn again, on the new colour
    CHECK_EQ(b.drew.size(), size_t(3));
    CHECK(b.state().picture.game_shader);
    // The next material opens on the same shape, with a picture of its own.
    b.open(5);
    CHECK(b.state().shape == cm::MaterialShape::Box);
    CHECK_EQ(b.drew.size(), size_t(4));
    b.s->close();
    b.open(1);
    CHECK(b.state().shown == cm::MaterialShape::Box);
    CHECK(b.state().picture.pixels.valid());
}

CM_TEST(shell_material, without_the_shader_the_shapes_wear_the_plain_texture_and_say_so) {
    Bench b;
    for (const bool blank : {false, true}) {   // no shader at all, or one that draws nothing
        b.shader = blank ? some_shader() : nullptr;
        b.shader_draws = false;
        b.open(1);
        std::vector<std::shared_ptr<const std::vector<uint8_t>>> seen;
        for (const auto shape : {cm::MaterialShape::Sphere, cm::MaterialShape::Box, cm::MaterialShape::Flat}) {
            b.s->set_shape(shape);
            const cm::MaterialPicture& p = b.state().picture;
            CHECK(p.pixels.valid());
            CHECK_FALSE(p.game_shader);
            CHECK(p.label.find("texture only") != std::string::npos);
            CHECK(p.note.empty());
            CHECK(std::ranges::find(seen, p.pixels.rgba) == seen.end());
            seen.push_back(p.pixels.rgba);
        }
        b.s->set_shape(cm::MaterialShape::Model);
    }
}

// A material's own page: its models are given, and only the parts in its slot are drawn.
CM_TEST(shell_material, a_material_shows_on_its_own_slot_of_its_own_models) {
    std::deque<std::function<void()>> posted;
    std::vector<uint32_t> loaded;
    int asked = 0;
    cm::MaterialSession::Env env;
    env.of_material = true;
    env.post = [&](auto f) { posted.push_back(std::move(f)); };
    env.tpl = [] { return std::make_shared<const nlohmann::json>(mf::material_template()); };
    env.models = [&](uint32_t) -> std::optional<cm::MaterialModels> { return ++asked, cm::MaterialModels{}; };
    env.load = [&](uint32_t id) {
        loaded.push_back(id);
        auto model = std::make_shared<ModelPreview>();
        model->materials.resize(2);   // both with the same shader
        for (uint32_t i = 0; i < 2; ++i) {
            model->materials[i].materialFile = 99;
            model->materials[i].index = i;
            auto& mesh = model->meshes.emplace_back();
            mesh.materialIndex = i;
            mesh.vertices.resize(3);
            mesh.vertices[1].px = 1;
            mesh.vertices[2].pz = 1;
            mesh.indices = {0, 1, 2};
        }
        return model;
    };
    cm::MaterialSession s(env);
    const auto open = [&](int slot) {
        auto models = std::make_shared<cm::MaterialModels>(1);
        models->front().file_id = 11;
        models->front().slot = slot;
        s.open(1, std::make_shared<const std::vector<uint8_t>>(mf::amat()), {}, models);
        for (int i = 0; i < 3; ++i) {
            s.drain();
            std::deque<std::function<void()>> q;
            q.swap(posted);
            for (auto& f : q) f();
        }
    };
    open(1);
    CHECK_EQ(asked, 0);                              // it was told which models
    CHECK_EQ(loaded.size(), size_t(1));
    CHECK_EQ(s.state().picture_slot, 1);
    CHECK(s.state().preview.valid());
    open(5);                                         // no part wears it
    CHECK_EQ(s.state().picture_slot, -1);
    CHECK_EQ(s.state().picture.note, std::string("No visible part wears this material."));
}

CM_TEST(shell_material, a_shader_says_how_many_materials_use_it) {
    std::deque<std::function<void()>> posted;
    cm::MaterialSession::Env env;
    env.post = [&](auto f) { posted.push_back(std::move(f)); };
    env.tpl = [] { return std::make_shared<const nlohmann::json>(mf::material_template()); };
    env.models = [](uint32_t) { return std::optional<cm::MaterialModels>(cm::MaterialModels(2)); };
    env.materials = [](uint32_t base) { return base == 1 ? std::optional<size_t>(1200) : std::nullopt; };
    cm::MaterialSession s(env);
    const auto open = [&](uint32_t base) {
        s.open(base, std::make_shared<const std::vector<uint8_t>>(mf::amat()));
        s.drain();
        std::deque<std::function<void()>> q;
        q.swap(posted);
        for (auto& f : q) f();
    };
    open(1);
    CHECK_EQ(s.state().usage, std::string("Used by 1,200 materials on 2 models"));
    open(2);                                         // an older index knows only the models
    CHECK_EQ(s.state().usage, std::string("Used by 2 models"));
}

CM_TEST(shell_material, a_material_no_model_uses_shows_a_shape_or_says_why) {
    Bench b;
    b.open(2);
    CHECK_FALSE(b.state().can_preview);
    CHECK_FALSE(b.state().picture.pixels.valid());
    CHECK(b.state().picture.note.find("No model uses this shader") == 0);
    b.open(3);
    CHECK(b.state().picture.note.find("needs a model") != std::string::npos);
    // It takes no texture: the sphere stands in for the model, and the choice stays.
    b.shader = some_shader();
    b.open(2);
    CHECK(b.state().can_preview);
    CHECK(b.state().shape == cm::MaterialShape::Model);
    CHECK(b.state().shown == cm::MaterialShape::Sphere);
    CHECK(b.state().picture.game_shader);
    b.s->set_shape(cm::MaterialShape::Flat);
    CHECK(b.state().shown == cm::MaterialShape::Flat);
}

CM_TEST(shell_material, a_shader_is_used_only_with_the_textures_it_needs) {
    cm::MaterialShader m;
    CHECK_FALSE(cm::material_shader_usable(m, true));
    m.material.ok = true;
    CHECK(cm::material_shader_usable(m, false));
    GameSamplerCPU engine, normal, diffuse;
    engine.engineRole = 34;
    engine.global = 1;
    normal.role = "normal";
    normal.global = 1;
    diffuse.role = "diffuse";
    diffuse.global = 1;
    m.material.samplers = {engine};
    CHECK(cm::material_shader_usable(m, false));
    m.material.samplers = {engine, normal};
    CHECK(cm::material_shader_usable(m, true));
    CHECK_FALSE(cm::material_shader_usable(m, false));
    m.material.samplers = {engine, normal, diffuse};   // the composited armour atlas, or it did not decode
    CHECK_FALSE(cm::material_shader_usable(m, true));
    m.material.samplers[2].gameTex = 0;
    CHECK(cm::material_shader_usable(m, true));
}

CM_TEST(shell_material_dat, indexed_material_has_models_and_a_visible_preview) {
    namespace db = castlemist::db;
    namespace gw2 = castlemist::test::gw2;
    const char* path = std::getenv("GW2_TEST_DAT");
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (castlemist::test::gate_data_free() || !path || !*path || !idx || !*idx || !gw2::ensure_template())
        SKIP_NO_DATA("needs GW2_TEST_DAT, GW2_TEST_INDEX_DB and GW2_TEST_TEMPLATE");
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::string error;
    const std::string index(idx);
    CHECK(db::open(std::wstring(index.begin(), index.end()), error));
    struct Cleanup {
        ~Cleanup() { db::close(); db::bind_archive({}); }
    } cleanup;
    db::bind_archive(db::archive_identity_of(dat).to_string());
    CHECK(db::usable_for_archive());
    if (db::clue_revision_of(db::status().clue_provenance) < db::kModelMaterialClueRevision)
        SKIP_NO_DATA("needs an index with model_materials");
    const uint32_t row = FIXTURE_ROW(dat, 3816609, "AMAT");
    CHECK_EQ(FIXTURE_ROW(dat, 13361, "AMAT"), row);
    std::deque<std::function<void()>> posted;
    cm::MaterialSession::Env env;
    env.post = [&](auto f) { posted.push_back(std::move(f)); };
    env.tpl = [] { return castlemist::tpl::get(); };
    cm::MaterialSession session(env);
    session.open(row + 1, std::make_shared<const std::vector<uint8_t>>(gw2::row_bytes(dat, row)), path);
    for (int i = 0; i < 2; ++i) {
        session.drain();
        std::deque<std::function<void()>> q;
        q.swap(posted);
        for (auto& f : q) f();
    }
    const auto& state = session.state();
    CHECK(state.models && !state.models->empty());
    // Opened through 3816609, but the models name the older alias.
    CHECK(state.models && std::ranges::any_of(*state.models, [](const auto& model) {
        return model.material_file_id == 13361 ||
               std::ranges::find(model.other_material_ids, 13361u) != model.other_material_ids.end();
    }));
    CHECK(state.preview.valid());
    CHECK(state.cube.valid());
    CHECK(state.sphere.valid());
    // The game shader and its textures came too, so the shapes need not fall back.
    CHECK(state.shader && state.shader->material.ok && !state.shader->material.samplers.empty());
    if (state.models && state.preview_row >= 0) {
        const auto& model = state.models->at(static_cast<size_t>(state.preview_row));
        CHECK_EQ(FIXTURE_ROW(dat, model.file_id, "MODL") + 1, model.base_id);
        CHECK_EQ(FIXTURE_ROW(dat, model.material_file_id, "AMAT"), row);
        std::printf("  %s, previewed model %u\n", state.usage.c_str(), model.file_id);
    }
    // On a device, every shape is drawn by the material's own shader.
    HWND wnd = CreateWindowExA(0, "STATIC", "", WS_POPUP, 0, 0, 64, 64, nullptr, nullptr, nullptr, nullptr);
    const bool device = wnd && castlemist::render::initialize(wnd);
    if (!device) std::printf("  no D3D11 device: the shapes wear the plain texture\n");
    for (int row = 0; state.models && row < static_cast<int>(std::min<size_t>(2, state.models->size())); ++row) {
        session.preview(row);
        for (int i = 0; i < 3; ++i) {
            session.drain();
            std::deque<std::function<void()>> q;
            q.swap(posted);
            for (auto& f : q) f();
        }
        for (const auto shape : {cm::MaterialShape::Model, cm::MaterialShape::Sphere, cm::MaterialShape::Box, cm::MaterialShape::Flat}) {
            session.set_shape(shape);
            const cm::MaterialPicture& p = state.picture;
            CHECK(p.pixels.valid());
            CHECK_EQ(p.game_shader, device && shape != cm::MaterialShape::Model);
            const char* dir = std::getenv("CM_TEST_SHOTS");   // to look at: one .ppm each
            if (!p.pixels.valid() || !dir || !*dir) continue;
            const std::string file = std::string(dir) + "/dat-" + std::to_string(row) + "-" + std::to_string(static_cast<int>(shape)) + ".ppm";
            if (std::FILE* f = std::fopen(file.c_str(), "wb")) {
                std::fprintf(f, "P6\n%d %d\n255\n", p.pixels.width, p.pixels.height);
                for (size_t i = 0; i < p.pixels.rgba->size(); i += 4) std::fwrite(p.pixels.rgba->data() + i, 1, 3, f);
                std::fclose(f);
            }
        }
        session.set_shape(cm::MaterialShape::Model);
    }
    if (device) castlemist::render::shutdown();
    if (wnd) DestroyWindow(wnd);
}

CM_TEST(shell_material, the_registry_picks_the_material_card) {
    cm::EntryFacts f;
    f.loaded = true;
    f.material_doc = 1;
    const cm::ViewerSpec& v = cm::pick_viewer(f);
    CHECK_EQ(std::string(v.id), std::string("material.amat"));
    CHECK(v.host == cm::ViewerHost::SlintCard);
    f.material_doc = 0;
    CHECK(std::string(cm::pick_viewer(f).id) != "material.amat");
}
