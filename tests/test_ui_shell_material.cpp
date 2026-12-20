/// @file
/// @brief The material viewer below the Slint surface (castlemist/ui/shell_material.h):
///        the rows the card draws and the session, on the hand-built AMAT of
///        material_view_fixture.h, plus the viewer registry's pick.

#include "test_framework.h"

#include "material_view_fixture.h"

#include "castlemist/ui/shell_material.h"
#include "castlemist/ui/shell_viewers.h"

#include <nlohmann/json.hpp>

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
    CHECK_EQ(cm::material_summary(doc()), std::string("BGFX v3 \xC2\xB7 2 techniques \xC2\xB7 3 shaders \xC2\xB7 2 samplers"));
    const std::vector<cm::MaterialFact> f = cm::material_facts(doc());
    auto value = [&](const std::string& label) {
        for (const cm::MaterialFact& x : f) if (x.label == label) return x.value;
        return std::string("(missing)");
    };
    CHECK_EQ(value("Sort order"), std::string("1"));
    CHECK_EQ(value("Flags"), std::string("0x0000004C"));
    CHECK_EQ(value("Texture array range"), std::string("1"));
    CHECK_EQ(value("Shaders"), std::string("2 vertex, 1 pixel"));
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
    CHECK_EQ(cm::material_shader_title(doc(), 0), std::string("Shader #0"));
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
