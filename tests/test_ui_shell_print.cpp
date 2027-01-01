/// @file
/// @brief Export for 3D printing's controller (castlemist/ui/shell_print.h) on a made-up model:
///        what it says before saving, the file it writes, and Cancel.

#include "test_framework.h"

#include "castlemist/ui/shell_print.h"

#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace shell = castlemist::ui::shell;
namespace eg = castlemist::exportgltf;
namespace fs = std::filesystem;
using Tool = shell::PrintTool;

namespace {

/// A box @p x by @p y by @p z without a floor, in the game's space (Z down).
void add_box(ModelPreview& m, float x, float y, float z) {
    ModelMeshCPU mesh;
    const auto quad = [&](std::array<std::array<float, 3>, 4> p, std::array<float, 3> n) {
        const auto first = static_cast<uint32_t>(mesh.vertices.size());
        for (const auto& c : p) {
            GVertex v{};
            v.px = c[0], v.py = c[1], v.pz = -c[2];
            v.nx = n[0], v.ny = n[1], v.nz = -n[2];
            mesh.vertices.push_back(v);
        }
        for (const uint32_t i : {0, 1, 2, 0, 2, 3}) mesh.indices.push_back(first + i);
    };
    quad({{{0, 0, 0}, {0, 0, z}, {0, y, z}, {0, y, 0}}}, {-1, 0, 0});
    quad({{{x, 0, 0}, {x, y, 0}, {x, y, z}, {x, 0, z}}}, {1, 0, 0});
    quad({{{0, 0, 0}, {x, 0, 0}, {x, 0, z}, {0, 0, z}}}, {0, -1, 0});
    quad({{{0, y, 0}, {0, y, z}, {x, y, z}, {x, y, 0}}}, {0, 1, 0});
    quad({{{0, 0, z}, {x, 0, z}, {x, y, z}, {0, y, z}}}, {0, 0, 1});
    mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    m.meshes.push_back(std::move(mesh));
}

struct Print {
    fs::path folder = fs::temp_directory_path() / ("cm_test_print_" + std::to_string(GetCurrentProcessId()));
    std::unique_ptr<Tool> tool;
    decltype(Tool::ask) ask = Tool::ask;
    std::wstring offered;

    Print() { fs::create_directories(folder); }
    ~Print() {
        tool.reset();
        Tool::ask = ask;
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    /// @p card: beside the box a glowing square in the middle of a card.
    void open(float x, float y, float z, bool card = false) {
        auto m = std::make_shared<ModelPreview>();
        m->materials.resize(2);
        m->materials[1].isEffect = true;
        add_box(*m, x, y, z);
        add_box(*m, 1, 1, 1);
        m->meshes.back().materialIndex = 1;
        if (card) {
            ModelTextureCPU t;
            t.width = t.height = 32;
            for (int i = 0; i < 32 * 32; ++i) {
                const bool on = i % 32 >= 8 && i % 32 < 24 && i / 32 >= 8 && i / 32 < 24;
                t.rgba.insert(t.rgba.end(), {uint8_t(on ? 255 : 0), uint8_t(on ? 255 : 0), uint8_t(on ? 255 : 0), 255});
            }
            m->textures.push_back(std::move(t));
            m->materials[1].diffuseTex = 0;
            ModelMeshCPU& mesh = m->meshes.back();
            mesh = {};
            mesh.materialIndex = 1;
            for (const std::array<float, 2>& at : {std::array<float, 2>{0, 0}, {1, 0}, {1, 1}, {0, 1}}) {
                GVertex v{};
                v.px = x - 5 + 20 * at[0], v.py = y / 2, v.pz = -z * at[1];
                v.ny = -1;
                v.u = at[0], v.v = 1 - at[1];
                mesh.vertices.push_back(v);
            }
            mesh.indices = {0, 1, 2, 0, 2, 3};
        }
        start(std::move(m));
    }
    void start(std::shared_ptr<const ModelPreview> m) {
        shell::PrintSource s;
        s.name = "Test: one";
        s.model = std::move(m);
        tool = std::make_unique<Tool>(nullptr, std::move(s));
        CHECK(settle());
    }
    bool settle() {
        const ULONGLONG end = GetTickCount64() + 60000;
        while (GetTickCount64() < end) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (tool->busy() == Tool::Busy::No) return true;
            Sleep(1);
        }
        return false;
    }
    std::string save(std::optional<fs::path> path) {
        Tool::ask = [this, path](HWND, const std::wstring& file) -> std::optional<std::wstring> {
            offered = file;
            if (!path) return std::nullopt;
            return path->wstring();
        };
        tool->save();
        CHECK(settle());
        return tool->status();
    }
};

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

} // namespace

CM_TEST(shell_print, millimetres_as_people_type_them) {
    CHECK_EQ(shell::parse_mm("0.8").value_or(-1), 0.8);
    CHECK_EQ(shell::parse_mm(" 0,8 mm").value_or(-1), 0.8);
    CHECK_EQ(shell::parse_mm("150").value_or(-1), 150.0);
    for (const char* bad : {"", "  ", "mm", "-3", "1e5", "nan", "1.2.3", "ten"}) CHECK(!shell::parse_mm(bad));
    CHECK_EQ(shell::mm_text({62.04, 48.5, 150}), std::string("62 x 48.5 x 150 mm"));
}

CM_TEST(shell_print, a_model_is_made_shown_and_saved) {
    Print p;
    p.open(10, 10, 30);
    CHECK_EQ(p.tool->options().height_mm, 150.0);   // the longest side
    CHECK_EQ(p.tool->size_text(), std::string("50 x 50 x 150 mm"));
    CHECK_EQ(p.tool->left_out_text(), std::string("Not printed: Soft glow without a clear shape (1)."));
    CHECK(!p.tool->has(eg::PrintKind::Glow));
    CHECK(!p.tool->surface());   // no window, no picture
    eg::PrintOptions o = p.tool->options();
    o.height_mm = 30;
    o.stand = eg::PrintStand::Round;
    p.tool->set_options(o);
    CHECK_EQ(p.tool->size_text(), std::string("10 x 10 x 30 mm"));
    CHECK(!p.tool->result());

    p.tool->make();
    CHECK(p.tool->busy() == Tool::Busy::Making);
    CHECK(p.settle());
    CHECK(p.tool->result() != nullptr);
    if (!p.tool->result()) return;
    const std::string text = p.tool->result_text();
    for (const char* part : {"Size: ", "Smallest wall: ", "Triangles: ", "Volume: ", "Closed, one piece"}) CHECK(has(text, part));

    CHECK_EQ(p.save(std::nullopt), std::string("Ready to save."));
    CHECK(p.offered == L"Test_ one.stl");
    const fs::path file = p.folder / L"b\u00f6x.stl";
    CHECK_EQ(p.save(file), std::string("Saved b\u00f6x.stl."));
    CHECK_EQ(fs::file_size(file), std::uintmax_t{84 + 50 * p.tool->result()->mesh.triangles.size()});
    CHECK(has(p.save(p.folder / "no" / "such" / "x.stl"), "Not saved"));

    // Other choices: what was made is not for them.
    o.wall_mm = 1.2;
    p.tool->set_options(o);
    CHECK(!p.tool->result());
    CHECK(p.tool->result_text().empty());
    o.wall_mm = 99;
    p.tool->set_options(o);
    CHECK(!p.tool->options_ok());
    p.tool->make();
    CHECK(p.tool->busy() == Tool::Busy::No);
}

CM_TEST(shell_print, glowing_parts_can_go_or_get_a_file_of_their_own) {
    Print p;
    p.open(10, 10, 30, true);
    CHECK(p.tool->has(eg::PrintKind::Glow));
    CHECK(!p.tool->has(eg::PrintKind::SeeThrough));
    CHECK_EQ(p.tool->left_out_text(), std::string());
    eg::PrintOptions o = p.tool->options();
    o.height_mm = 30;
    o.glow = eg::PrintExtra::LeaveOut;
    p.tool->set_options(o);
    CHECK_EQ(p.tool->size_text(), std::string("10 x 10 x 30 mm"));
    CHECK_EQ(p.tool->left_out_text(), std::string("Not printed: Glowing parts (1)."));
    o.glow = eg::PrintExtra::Separate;
    p.tool->set_options(o);
    CHECK(p.tool->size_text() != std::string("10 x 10 x 30 mm"));
    p.tool->make();
    CHECK(p.settle());
    CHECK(p.tool->result() != nullptr);
    if (!p.tool->result()) return;
    CHECK(has(p.tool->result_text(), "Separate file: "));
    CHECK(!p.tool->result()->extra.triangles.empty());
    CHECK_EQ(p.save(p.folder / "a.stl"), std::string("Saved a.stl and a-separate.stl."));
    CHECK_EQ(fs::file_size(p.folder / "a-separate.stl"), std::uintmax_t{84 + 50 * p.tool->result()->extra.triangles.size()});
    CHECK_EQ(p.save(p.folder / "a.stl"), std::string("Saved a.stl and a-separate.stl."));   // the user said yes to the first
    // A second file nobody was asked about stays.
    fs::remove(p.folder / "a.stl");
    CHECK_EQ(p.save(p.folder / "a.stl"), std::string("Saved a.stl and a-separate-2.stl."));

    // The picture: the block grey, the rest in the glow's colour, its faces out.
    const auto picture = shell::print_picture(p.tool->result()->mesh, p.tool->result()->extra);
    CHECK(picture != nullptr);
    if (!picture) return;
    CHECK_EQ(picture->meshes.size(), size_t{2});
    CHECK_EQ(picture->meshes[0].materialIndex, 0u);
    CHECK_EQ(picture->meshes[1].materialIndex, 2u);
    for (const GVertex& v : picture->meshes[0].vertices)
        if (v.pz < -29.99f) CHECK(v.nz < 0);   // the top looks up: the game's Z points down
    CHECK(!shell::print_picture({}));
}

CM_TEST(shell_print, automatic_says_what_it_did_and_the_user_can_overrule_it) {
    // A glass box with a smaller solid one inside.
    auto m = std::make_shared<ModelPreview>();
    m->materials.resize(2);
    m->materials[1].hasRenderState = true, m->materials[1].renderState = 0x6262000;   // One / InvSrcAlpha
    m->materials[1].diffuseTex = 0;
    ModelTextureCPU t;
    t.width = t.height = 4;
    for (int i = 0; i < 16; ++i) t.rgba.insert(t.rgba.end(), {200, 200, 200, 70});
    m->textures.push_back(std::move(t));
    add_box(*m, 20, 20, 40);
    m->meshes.back().materialIndex = 1;
    add_box(*m, 10, 10, 20);
    for (GVertex& v : m->meshes.back().vertices) v.px += 5, v.py += 5, v.pz -= 2;
    add_box(*m, 24, 24, 2);   // it stands on this
    for (GVertex& v : m->meshes.back().vertices) v.px -= 2, v.py -= 2, v.pz += 2;
    Print p;
    p.start(m);
    eg::PrintOptions o = p.tool->options();
    CHECK(o.see_through == eg::PrintExtra::Auto);
    CHECK(p.tool->two_files());
    CHECK(p.tool->prints(eg::PrintKind::SeeThrough));
    CHECK(has(p.tool->automatic_text(), "glass gets a file of its own"));
    CHECK_EQ(p.tool->left_out_text(), std::string());
    o.height_mm = 40;
    p.tool->set_options(o);
    p.tool->make();
    CHECK(p.settle());
    CHECK(p.tool->result() && !p.tool->result()->extra.triangles.empty());
    o.see_through = eg::PrintExtra::Solid;
    p.tool->set_options(o);
    CHECK(!p.tool->two_files());
    CHECK_EQ(p.tool->automatic_text(), std::string());
    p.tool->make();
    CHECK(p.settle());
    CHECK(p.tool->result() && p.tool->result()->extra.triangles.empty());
    o.see_through = eg::PrintExtra::LeaveOut;
    p.tool->set_options(o);
    CHECK(!p.tool->prints(eg::PrintKind::SeeThrough));
    CHECK_EQ(p.tool->left_out_text(), std::string("Not printed: See-through parts (1)."));
}

CM_TEST(shell_print, what_lies_can_be_stood_up) {
    Print p;
    p.open(100, 10, 5);
    CHECK_EQ(p.tool->options().height_mm, 7.5);
    p.tool->set_turn(eg::PrintTurn::Upright);
    CHECK_EQ(p.tool->options().height_mm, 150.0);
    CHECK_EQ(p.tool->size_text(), std::string("7.5 x 15 x 150 mm"));
    p.tool->set_turn(eg::PrintTurn::AsShown);
    CHECK_EQ(p.tool->size_text(), std::string("150 x 15 x 7.5 mm"));
}

CM_TEST(shell_print, cancel_stops_it_and_a_closed_window_too) {
    Print p;
    p.open(100, 100, 100);
    eg::PrintOptions o = p.tool->options();
    o.wall_mm = 0.4;
    p.tool->set_options(o);
    p.tool->make();
    CHECK(!p.tool->step_text().empty());
    p.tool->cancel();
    CHECK(p.settle());
    CHECK_EQ(p.tool->status(), std::string("Cancelled."));
    CHECK(!p.tool->result());
    p.tool->make();
    p.tool.reset();   // must not wait for it, nor come back to a tool that is gone
    MSG m;
    for (int i = 0; i < 50; ++i) {
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(5);
    }
}
