/// @file
/// @brief The materials on models (castlemist/ui/shell_material_list.h): the tree's branches, the
///        list's rows, order and search, a material's page, and an index without them.

#include "test_framework.h"

#include "material_view_fixture.h"

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_material_list.h"
#include "castlemist/ui/shell_tree_nav.h"

#include <windows.h>

#include <algorithm>
#include <utility>

namespace {
namespace cm = castlemist::ui::shell;
namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace mf = material_fixture;
using Bases = std::vector<uint32_t>;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(1);
    }
    return true;
}

db::MaterialRow row(uint64_t look, uint32_t shader_file, uint32_t shader_base, size_t textures, int settings, uint32_t main, size_t models) {
    db::MaterialRow r{};
    r.look = look;
    r.shader_file_id = shader_file;
    r.shader_base_id = shader_base;
    r.texture_count = static_cast<decltype(r.texture_count)>(textures);
    r.setting_count = settings;
    r.main_texture = main;
    r.model_count = static_cast<decltype(r.model_count)>(models);
    return r;
}

ex::ModelMaterial with_textures(std::vector<uint32_t> files) {
    ex::ModelMaterial m;
    for (uint32_t f : files) m.textures.push_back({f, f});
    return m;
}

/// Three materials on three models: 11 and 12 wear the first, 12 the second, 13 the third.
void fill(cm::MaterialSet& s) {
    s.add(row(0xA, 500, 50, 2, 3, 900, 2), with_textures({900, 901}));
    s.add(row(0xB, 500, 50, 1, 0, 902, 1), with_textures({902}));
    s.add(row(0xC, 600, 60, 0, -1, 0, 1), with_textures({}));
    s.set_models({{0xA, 11}, {0xA, 12}, {0xB, 12}, {0xC, 13}});
}

/// The app around the list: the names of two models, and one record.
struct App {
    db::MaterialsAnswer answer = db::MaterialsAnswer::Ok;
    int loads = 0;
    unsigned seen = 0;
    static castlemist::ui::Sliced search(std::string text, Bases& names) {
        if (text == "crab") names.push_back(12);
        co_return;
    }
    cm::MaterialList::Host host() {
        cm::MaterialList::Host h;
        h.dat_path = [] { return std::string(); };
        h.name = [](uint32_t base, bool) {
            cm::RowName n;
            if (base == 11) n = {"beast", true, false, "", false};
            if (base == 12) n = {"Crab  (+2)", false, false, "", false};
            return n;
        };
        h.search = [](std::string text, Bases& names, Bases&) { return search(std::move(text), names); };
        h.names_epoch = [] { return uint64_t{1}; };
        h.base_of_file = [](uint32_t file) { return file == 500 ? 50u : file == 1100 ? 11u : 0u; };
        h.files_of_base = [](uint32_t base) { return base == 50 ? Bases{500, 501} : Bases{base * 100}; };
        h.load = [this](cm::MaterialSet& out) {
            ++loads;
            if (answer == db::MaterialsAnswer::Ok) fill(out);
            return answer;
        };
        h.record = [](uint64_t look, db::MaterialsAnswer* why) -> std::optional<db::MaterialRecord> {
            if (why) *why = db::MaterialsAnswer::Ok;
            if (look != 0xA) return std::nullopt;
            db::MaterialRecord r;
            r.row = row(0xA, 500, 50, 2, 1, 900, 2);
            ex::ModelMaterial m = with_textures({900, 901});
            m.settings.push_back({7, {0.5f, 0, 0, 0}});
            r.data = ex::pack_material(m);
            r.models = {{11, 1100, 0}, {12, 1200, 3}};
            return r;
        };
        h.look_of = [](uint32_t model, uint32_t slot) { return model == 12 && slot == 3 ? uint64_t{0xA} : uint64_t{0}; };
        h.tpl = [] { return std::shared_ptr<const nlohmann::json>(); };
        return h;
    }
};

struct Opened {
    App app;
    cm::MaterialList list{app.host()};
    Opened() {
        list.on_change = [this](unsigned c) { app.seen |= c; };
        list.show();
        CHECK(pump_until([&] { return !list.loading(); }));
    }
    bool page_read() {
        return pump_until([&] { return !list.page().loading; });
    }
};

std::vector<cm::CatalogInput> two_files() {
    cm::CatalogInput shader, model;
    shader.base_id = 1, shader.type = "packfile", shader.container = "AMAT";
    model.base_id = 2, model.type = "packfile", model.container = "MODL", model.geom = true;
    return {shader, model};
}

} // namespace

// ---------------------------------------------------------------- the tree --

CM_TEST(shell_material_list, shaders_and_materials_are_two_branches) {
    const auto c = cm::build_catalog(two_files(), {}, true, 9, 1234);
    const int shaders = cm::node_by_path(*c, "Shaders"), program = cm::node_by_path(*c, "Shaders / In the game program"),
              materials = cm::node_by_path(*c, "Materials"), models = cm::node_by_path(*c, "Models");
    CHECK(materials > 0);
    CHECK(models > materials);
    CHECK(shaders > models);
    CHECK_EQ(program, shaders + 1);
    if (materials < 0 || program < 0) return;
    const auto& n = c->nodes;
    CHECK(n[size_t(materials)].special == cm::NodeSpecial::Materials);
    CHECK_EQ(n[size_t(materials)].count, size_t(1234));
    CHECK(n[size_t(program)].special == cm::NodeSpecial::GameShaders);
    CHECK_EQ(n[size_t(shaders)].count, size_t(1));           // the files, not the program's
    CHECK(n[size_t(shaders)].icon != n[size_t(materials)].icon);
    CHECK_EQ(c->path_of_row(0), std::string("Shaders"));
    // They hold no files.
    CHECK(cm::filter_rows(*c, {0, 1}, materials, "", 0, {}).empty());
    CHECK(cm::filter_rows(*c, {0, 1}, program, "", 0, {}).empty());
    CHECK_EQ(cm::filter_rows(*c, {0, 1}, shaders, "", 0, {}).size(), size_t(1));
    CHECK_EQ(cm::filter_rows(*c, {0, 1}, 0, "", 0, {}).size(), size_t(2));
}

CM_TEST(shell_material_list, the_branches_come_and_go_with_the_shader_files) {
    auto rows = two_files();
    CHECK_EQ(cm::node_by_path(*cm::build_catalog(rows, {}, false), "Materials"), -1);   // no index
    // An older index cannot count them: the branch is there and says why when it is opened.
    const auto old = cm::build_catalog(rows, {}, true, 5, -1);
    const int at = cm::node_by_path(*old, "Materials");
    CHECK(at > 0);
    if (at > 0) CHECK_EQ(old->nodes[size_t(at)].count, size_t(0));
    rows.erase(rows.begin());
    CHECK_EQ(cm::node_by_path(*cm::build_catalog(rows, {}, true, 9, 3), "Materials"), -1);
}

CM_TEST(shell_material_list, a_place_in_the_tree_is_kept_over_an_update) {
    const auto before = cm::build_catalog(two_files(), {}, true, 5, -1);
    const auto now = cm::build_catalog(two_files(), {}, true, 9, 1234);
    for (const char* path : {"Materials", "Shaders", "Shaders / In the game program"})
        CHECK_EQ(cm::matching_node(*before, cm::node_by_path(*before, path), *now), cm::node_by_path(*now, path));
    // "Materials" was the branch of the shader files: the name still opens a branch.
    const auto open = cm::initial_expansion(*now, {"Materials", "Models"}, false, cm::node_by_path(*now, "Materials"));
    CHECK(open[size_t(cm::node_by_path(*now, "Models"))]);
}

// ---------------------------------------------------------------- the rows --

CM_TEST(shell_material_list, the_rows_are_sorted_and_filtered) {
    cm::MaterialSet s;
    fill(s);
    using Rows = std::vector<uint32_t>;
    CHECK_EQ(s.models(0).size(), size_t(2));
    CHECK_EQ(s.textures(1).size(), size_t(1));
    CHECK(s.textures(2).empty());
    cm::MaterialQuery q;
    CHECK(cm::list_materials(s, q) == (Rows{0, 1, 2}));   // the most worn first
    const uint32_t picture = std::exchange(s.rows[0].main_texture, 0u);
    s.rows[1].main_texture = s.rows[2].main_texture = 901;
    CHECK(cm::list_materials(s, q) == (Rows{1, 2, 0}));   // those with a picture before the one without
    s.rows[0].main_texture = picture;
    s.rows[2].main_texture = 0;
    q.ascending = true;
    CHECK(cm::list_materials(s, q) == (Rows{1, 0, 2}));   // the other way round too
    q.ascending = false;
    q.column = cm::MaterialColumn::Settings;
    CHECK(cm::list_materials(s, q) == (Rows{0, 1, 2}));
    q.ascending = true;
    CHECK(cm::list_materials(s, q) == (Rows{2, 1, 0}));
    q = {};
    q.shader_base = 60;
    CHECK(cm::list_materials(s, q) == Rows{2});
    q = {};
    q.searching = true;
    CHECK(cm::list_materials(s, q).empty());
    q.files = {902};
    CHECK(cm::list_materials(s, q) == Rows{1});           // a texture
    q.files = {};
    q.bases = {12};
    CHECK(cm::list_materials(s, q) == (Rows{0, 1}));      // a model
}

CM_TEST(shell_material_list, the_list_names_its_rows_and_finds_them) {
    Opened o;
    cm::MaterialList& l = o.list;
    CHECK_EQ(l.count(), size_t(3));
    CHECK_EQ(l.status(), std::string("3 materials"));
    CHECK_EQ(l.notice().title, std::string());
    const auto first = l.row(0);
    CHECK_EQ(first.name, std::string("Crab"));            // a real name before a guess
    CHECK_FALSE(first.guess);
    CHECK_EQ(first.more, std::string("+1"));
    CHECK_EQ(first.shader, std::string("500"));
    CHECK_EQ(first.textures, std::string("2"));
    CHECK_EQ(first.settings, std::string("3"));
    CHECK_EQ(l.row(2).name, std::string("Model 1300"));
    CHECK_EQ(l.row(2).settings, std::string("?"));
    l.search("crab");
    CHECK(pump_until([&] { return l.count() == 2; }));
    CHECK_EQ(l.status(), std::string("2 of 3 materials"));
    l.search("1100");                                     // the file id of model 11
    CHECK_EQ(l.count(), size_t(1));
    l.search("nothing here");
    CHECK(pump_until([&] { return l.count() == 0; }));
    CHECK_EQ(l.empty_text(), std::string("No material matches."));
    l.search("");
    l.only_shader(50);
    CHECK_EQ(l.count(), size_t(2));
    CHECK_EQ(l.shader_filter(), std::string("Shader 500"));
    CHECK_EQ(l.row_of_look(0xB), 1);
    CHECK_EQ(l.row_of_look(0xC), -1);
    l.only_shader(0);
    l.sort_by(cm::MaterialColumn::Models);                // the same column: the other way round
    CHECK_EQ(l.look_at(0), uint64_t{0xB});
    CHECK_EQ(l.look_at(1), uint64_t{0xA});
    CHECK_EQ(l.look_at(2), uint64_t{0xC});                // without a picture: last either way
}

CM_TEST(shell_material_list, an_older_index_says_what_is_missing) {
    App app;
    app.answer = db::MaterialsAnswer::OldIndex;
    cm::MaterialList l(app.host());
    l.show();
    CHECK(pump_until([&] { return !l.loading(); }));
    CHECK_EQ(l.count(), size_t(0));
    CHECK_EQ(l.notice().title, std::string("Your index has no materials yet"));
    CHECK(l.notice().update);
    CHECK(l.notice().text.find("Everything else keeps working") != std::string::npos);
    // Updated: the list fills by itself.
    app.answer = db::MaterialsAnswer::Ok;
    l.index_changed(true);
    CHECK(pump_until([&] { return !l.loading(); }));
    CHECK_EQ(l.count(), size_t(3));
    CHECK_EQ(l.notice().title, std::string());
    CHECK_EQ(app.loads, 2);
    CHECK(cm::materials_notice(db::MaterialsAnswer::NoIndex).update);
}

// ---------------------------------------------------------------- the page --

CM_TEST(shell_material_list, the_page_leads_to_the_shader_the_textures_and_the_models) {
    Opened o;
    cm::MaterialList& l = o.list;
    l.open(0xA);
    CHECK(l.page().loading);
    CHECK(o.page_read());
    const auto& p = l.page();
    CHECK_EQ(p.error, std::string());
    CHECK_EQ(p.title, std::string("Material on Crab"));
    CHECK_EQ(p.line, std::string("Worn by 2 models"));
    CHECK_EQ(p.shader_file, 500u);
    CHECK_EQ(p.shader_base, 50u);
    CHECK_EQ(p.textures.size(), size_t(2));
    if (p.textures.size() == 2) CHECK_EQ(p.textures[1].file_id, 901u);
    CHECK_EQ(p.settings.size(), size_t(1));
    if (!p.settings.empty()) CHECK_EQ(p.settings[0].value, std::string("0.5"));
    CHECK_EQ(p.models.size(), size_t(2));
    CHECK_EQ(l.model_label(12, 1200), std::string("Crab  (+2)  (Model 1200)"));
    CHECK_EQ(l.model_label(11, 1100), std::string("~ beast  (Model 1100)"));
    CHECK_EQ(l.model_label(13, 1300), std::string("Model 1300"));
    // The way back: from a model's slot to the same page.
    l.close_page();
    CHECK_EQ(l.page().look, uint64_t{0});
    l.open_slot(12, 3);
    CHECK(o.page_read());
    CHECK_EQ(l.page().look, uint64_t{0xA});
    l.open_slot(12, 0);
    CHECK(o.page_read());
    CHECK_FALSE(l.page().error.empty());
}

CM_TEST(shell_material_list, a_page_shows_values_beside_the_shaders_own) {
    ex::AmatView shader;
    shader.texture_slots.resize(2);
    shader.texture_slots[0].token = 1, shader.texture_slots[0].name = "diffuse", shader.texture_slots[0].tool_name = "Color map";
    shader.texture_slots[1].token = 2, shader.texture_slots[1].name = "normal";
    shader.tool_constants.resize(1);
    shader.tool_constants[0].name = "Tint";
    shader.tool_constants[0].token = 7;
    shader.tool_constants[0].value[0] = 1;
    ex::ModelMaterial m;
    m.textures = {{3, 33}, {1, 11}};
    m.settings = {{7, {0.5f, 0, 0, 0}}, {8, {1, 2, 3, 4}}};
    const auto t = cm::material_texture_lines(m, &shader);
    CHECK_EQ(t.size(), size_t(3));                        // the shader's slots first, then the rest
    if (t.size() == 3) {
        CHECK_EQ(t[0].slot, std::string("diffuse"));
        CHECK_EQ(t[0].tip, std::string("Color map"));
        CHECK_EQ(t[0].file_id, 11u);
        CHECK_EQ(t[1].file_id, 0u);
        CHECK_EQ(t[1].note, std::string("Not filled in"));
        CHECK_EQ(t[2].file_id, 33u);
    }
    // As the game's files have it: the model's name for a slot is the shader's and more.
    shader.texture_slots[0].token = 0x167531924, shader.texture_slots[1].token = 0x1816C9EE;
    m.textures = {{0x305a01816c9eeull, 22}, {0x60b40167531924ull, 11}};
    const auto real = cm::material_texture_lines(m, &shader);
    CHECK_EQ(real.size(), size_t(2));
    CHECK_EQ(real[0].file_id, 11u);
    CHECK_EQ(real[1].file_id, 22u);
    const auto s = cm::material_setting_lines(m, &shader);
    CHECK_EQ(s.size(), size_t(2));
    if (s.size() == 2) {
        CHECK_EQ(s[0].name, std::string("Tint"));
        CHECK_EQ(s[0].start, std::string("1"));
        CHECK(s[0].changed);
        CHECK_EQ(s[1].start, std::string());
        CHECK_EQ(s[1].value, std::string("1, 2, 3, 4"));
        CHECK_FALSE(s[1].changed);
    }
    CHECK_EQ(cm::material_setting_lines(m, nullptr).size(), size_t(2));
}
