/// @file
/// @brief The add-ons' controller: the list with its switches, what is offered for a file, a run
///        with its answer, and an add-on whose files changed.

#include "addon_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_addons.h"

#include <chrono>
#include <functional>

namespace addon = castlemist::addon;
using namespace castlemist::ui::shell;
using castlemist::test::AddonFolder;

namespace {

bool pump_until(const std::function<bool()>& done, int budget_ms = 20000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

struct Tool : AddonFolder {
    std::unique_ptr<AddonTool> tool;
    Tool() {
        AddonTool::Host h;
        h.folder = dir / "addons";
        h.switches = dir / "addons.json";
        h.temp = dir / "temp";
        tool = std::make_unique<AddonTool>(h);
    }
    ~Tool() { tool.reset(); }   // before its folder
    void look() {
        tool->look();
        settle();
    }
    void settle() { CHECK(pump_until([this] { return !tool->looking(); })); }
    AddonTool::Row row(const std::string& id) const {
        for (const AddonTool::Row& r : tool->rows())
            if (r.id == id) return r;
        return {};
    }
    static AddonFile file() {
        AddonFile f;
        f.title = "File 7";
        f.bytes = std::make_shared<const std::vector<uint8_t>>(std::vector<uint8_t>{'a', 'b', 'c', 'd'});
        f.base_id = 7;
        return f;
    }
};

} // namespace

CM_TEST(ui_shell_addons, off_until_switched_on_and_off_again_when_changed) {
    Tool t;
    t.look();
    CHECK(t.tool->looked() && t.tool->rows().empty() && !t.tool->any_on());
    t.fake("addons/one", R"(["answer"])", R"(, "author": "Somebody", "version": "2")");
    t.write("addons/bad/addon.json", "{");
    t.look();
    CHECK_EQ(t.tool->rows().size(), size_t(2));
    CHECK_FALSE(t.row("bad").can_switch);
    CHECK_FALSE(t.row("bad").trouble.empty());
    CHECK_EQ(t.row("one").name, std::string("Fake 2"));
    CHECK_EQ(t.row("one").by, std::string("By Somebody"));
    CHECK_EQ(t.row("one").files, std::string("For: every file"));
    CHECK_FALSE(t.row("one").on);
    CHECK(t.tool->offers({"text", "abcd"}).empty());
    t.tool->start("one", Tool::file());   // it is off
    CHECK_FALSE(t.tool->run().running);

    t.tool->switch_on("bad");
    t.tool->switch_on("one");
    t.settle();
    CHECK(t.row("one").on && t.tool->any_on());
    CHECK_EQ(t.tool->offers({"text", "abcd"}).size(), size_t(1));
    CHECK_FALSE(t.row("bad").on);

    // Another Castlemist, or the same one tomorrow, knows it.
    AddonTool other({t.dir / "addons", t.dir / "addons.json", {}, {}});
    other.look();
    CHECK(pump_until([&] { return !other.looking(); }));
    CHECK(other.any_on());

    // Its files change behind our back: the click starts nothing and it is off.
    t.write("addons/one/more.txt", "x");
    CHECK(t.row("one").on);
    t.tool->start("one", Tool::file());
    CHECK(pump_until([&] { return !t.tool->run().running && !t.tool->looking(); }));
    CHECK(t.tool->run().parts.empty());
    CHECK_FALSE(t.tool->run().error.empty());
    CHECK_FALSE(t.row("one").on);
    CHECK(t.row("one").trouble.find("changed") != std::string::npos);

    // What the list shows is what is switched on.
    t.write("addons/one/addon.json", R"({"addon": 1, "name": "Another", "for": ["*"], "run": "tool.exe"})");
    t.tool->switch_on("one");
    t.settle();
    CHECK_FALSE(t.row("one").on);
    t.tool->switch_on("one");
    t.settle();
    CHECK(t.row("one").on);
    t.tool->switch_off("one");
    t.settle();
    CHECK_FALSE(t.row("one").on);
}

CM_TEST(ui_shell_addons, a_run_and_its_answer) {
    Tool t;
    t.fake("addons/one", R"(["answer"])");
    t.fake("addons/hang", R"(["hang"])");
    t.fake("addons/error", R"(["error"])");
    t.look();
    for (const char* id : {"one", "hang", "error"}) t.tool->switch_on(id);
    t.settle();
    unsigned changes = 0;
    t.tool->on_change = [&](unsigned c) { changes |= c; };
    t.tool->start("one", Tool::file());
    CHECK(t.tool->run().running);
    CHECK_EQ(t.tool->run().file, std::string("File 7"));
    CHECK(pump_until([&] { return !t.tool->run().running; }));
    const AddonRun& r = t.tool->run();
    CHECK_EQ(r.error, std::string());
    CHECK_EQ(r.parts.size(), size_t(4));
    CHECK_FALSE(r.notes.empty());   // other.xyz
    for (const AddonPart& p : r.parts) {
        if (p.kind == addon::Part::Kind::Text) CHECK(p.text && !p.rows.rows.empty());
        if (p.kind == addon::Part::Kind::Table) CHECK_EQ(p.widths.size(), p.table.columns.size());
    }
    CHECK(changes & AddonTool::Answer);

    t.tool->start("error", Tool::file());
    CHECK(pump_until([&] { return !t.tool->run().running; }));
    CHECK(t.tool->run().parts.empty());
    CHECK(t.tool->run().said.find("something is wrong") != std::string::npos);
    CHECK(t.row("error").trouble.find("number 3") != std::string::npos);

    // Stopped by its button, or by starting another one.
    t.tool->start("hang", Tool::file());
    t.tool->stop();
    CHECK(pump_until([&] { return !t.tool->run().running; }));
    CHECK_FALSE(t.tool->run().error.empty());
    CHECK(t.row("hang").trouble.empty());
    t.tool->start("hang", Tool::file());
    t.tool->start("one", Tool::file());
    CHECK(pump_until([&] { return !t.tool->run().running; }));
    CHECK_EQ(t.tool->run().id, std::string("one"));
    CHECK_EQ(t.tool->run().parts.size(), size_t(4));

    // Closing Castlemist ends it, and its folder is gone.
    t.tool->start("hang", Tool::file());
    const auto start = std::chrono::steady_clock::now();
    t.tool.reset();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(15));
    CHECK(std::filesystem::is_empty(t.dir / "temp" / "castlemist-addons"));
}

CM_TEST(ui_shell_addons, a_model_stands_as_it_was_made) {
    addon::Model m;
    m.meshes.resize(1);
    m.meshes[0].points.resize(3);
    m.meshes[0].points[1].at[0] = 1;   // to the right
    m.meshes[0].points[2].at[1] = 2;   // up
    for (auto& p : m.meshes[0].points) p.normal[2] = 1;
    m.meshes[0].indices = {0, 1, 2};
    const auto drawn = addon_model(m);
    CHECK(drawn != nullptr);
    const ModelMeshCPU& mesh = drawn->meshes.at(0);
    CHECK_EQ(mesh.materialIndex, 0u);
    CHECK(mesh.vertices[2].pz < -70);   // up is minus z there, 39.37 to a metre
    // The triangle faces where its normals point.
    const GVertex &a = mesh.vertices[mesh.indices[0]], &b = mesh.vertices[mesh.indices[1]], &c = mesh.vertices[mesh.indices[2]];
    const float y = (b.pz - a.pz) * (c.px - a.px) - (b.px - a.px) * (c.pz - a.pz);
    CHECK(y * a.ny > 0);
    CHECK(addon_model({}) == nullptr);
}

CM_TEST(ui_shell_addons, a_table_is_copied_with_tabs) {
    addon::Table t;
    t.columns = {"a", "b"};
    t.rows = {{"1", "two\twords"}};
    CHECK_EQ(addon_table_text(t), std::string("a\tb\r\n1\ttwo words\r\n"));
}
