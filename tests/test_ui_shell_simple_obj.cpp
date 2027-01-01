/// @file
/// @brief Export Simple OBJ's controller (castlemist/ui/shell_simple_obj.h) on a made-up model: the
///        count it shows before saving, a new count, and the file it writes.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_simple_obj.h"

#include <windows.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

namespace shell = castlemist::ui::shell;
namespace eg = castlemist::exportgltf;
namespace fs = std::filesystem;
using Tool = shell::SimpleObjTool;

namespace {

/// A hill of 2 * @p n * @p n triangles, 2 metres by 2, 1 metre high, in the game's space (Z down).
ModelMeshCPU hill(uint32_t n) {
    ModelMeshCPU m;
    for (uint32_t y = 0; y <= n; ++y)
        for (uint32_t x = 0; x <= n; ++x) {
            const float a = float(x) / float(n), b = float(y) / float(n);
            GVertex v{};
            v.px = 78.74f * a, v.py = 78.74f * b, v.pz = -39.37f * std::sin(3.14159265f * a) * std::sin(3.14159265f * b);
            m.vertices.push_back(v);
        }
    for (uint32_t y = 0; y < n; ++y)
        for (uint32_t x = 0; x < n; ++x) {
            const uint32_t a = y * (n + 1) + x;
            for (const uint32_t i : {a, a + 1, a + n + 2, a, a + n + 2, a + n + 1}) m.indices.push_back(i);
        }
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    return m;
}

struct Window {
    fs::path folder = fs::temp_directory_path() / ("cm_test_simple_" + std::to_string(GetCurrentProcessId()));
    std::unique_ptr<Tool> tool;
    decltype(Tool::ask) ask = Tool::ask;
    std::wstring offered;

    Window() { fs::create_directories(folder); }
    ~Window() {
        tool.reset();
        Tool::ask = ask;
        std::error_code ec;
        fs::remove_all(folder, ec);
    }
    void open(std::vector<int8_t> picked = {}) {
        auto m = std::make_shared<ModelPreview>();
        m->materials.resize(2);
        m->materials[1].isEffect = true;
        m->meshes.push_back(hill(60));
        m->meshes.push_back(hill(1));
        m->meshes.back().materialIndex = 1;
        tool = std::make_unique<Tool>(nullptr, shell::SimpleObjModel{"Test: hill", std::move(m), std::move(picked)});
    }
    bool settle() {
        const ULONGLONG end = GetTickCount64() + 60000;
        while (GetTickCount64() < end) {
            MSG m;
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            if (!tool->busy()) return true;
            Sleep(1);
        }
        return false;
    }
    std::string save(std::optional<fs::path> path) {
        Tool::ask = [this, path](HWND, const std::wstring& file) -> std::optional<std::wstring> {
            offered = file;
            return path ? std::optional<std::wstring>(path->wstring()) : std::nullopt;
        };
        tool->save();
        CHECK(settle());
        return tool->status();
    }
};

bool has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

} // namespace

CM_TEST(shell_simple_obj, face_counts_as_people_type_them) {
    CHECK_EQ(shell::parse_faces("1000").value_or(-1), 1000);
    CHECK_EQ(shell::parse_faces(" 1,000 ").value_or(-1), 1000);
    CHECK_EQ(shell::parse_faces("1.000").value_or(-1), 1000);
    CHECK_EQ(shell::parse_faces("20").value_or(-1), 20);
    CHECK_EQ(shell::parse_faces("50000").value_or(-1), 50000);
    for (const char* bad : {"", " ", "19", "50001", "-300", "1e3", "many", "99999999999999999999"}) CHECK(!shell::parse_faces(bad));
}

CM_TEST(shell_simple_obj, the_count_is_shown_before_the_file_is_saved) {
    Window w;
    w.open();
    CHECK(w.tool->busy());
    CHECK(w.tool->result() == nullptr);
    w.tool->save();   // nothing to save yet: does not ask
    CHECK(w.offered.empty());
    CHECK(w.settle());
    CHECK(w.tool->result() != nullptr);
    if (!w.tool->result()) return;
    CHECK_EQ(w.tool->result()->mesh.faces.size(), size_t{1000});
    CHECK_EQ(w.tool->result_text(), std::string("Faces: 1,000 of the model's 7,200\nSize: 2.00 m wide, 1.00 m high, 2.00 m deep"));
    CHECK_EQ(w.tool->note(), std::string("Left out: 1 part that is only light."));
    CHECK(!w.tool->surface());   // no window, no picture

    w.tool->set_faces(300);
    CHECK(w.tool->busy());
    w.tool->set_faces(200);      // the last one asked for is the one made
    CHECK(w.settle());
    CHECK_EQ(w.tool->faces(), 200);
    CHECK(w.tool->result() && w.tool->result()->mesh.faces.size() <= 200 && w.tool->result()->mesh.faces.size() > 190);
    w.tool->set_faces(1);
    CHECK_EQ(w.tool->faces(), eg::kSimpleFacesMin);
    w.tool->set_faces(200);
    CHECK(w.settle());

    CHECK_EQ(w.save(std::nullopt), std::string());   // the file window closed again
    CHECK(w.offered == L"Test_ hill.obj");
    CHECK_EQ(w.save(w.folder / "hill.obj"), std::string("Saved hill.obj. ") + eg::kSimpleObjWhere);
    std::ifstream f(w.folder / "hill.obj", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(f), {}};
    if (w.tool->result()) CHECK_EQ(text, eg::simple_obj_text(w.tool->result()->mesh));
    CHECK_EQ(std::distance(fs::directory_iterator(w.folder), fs::directory_iterator{}), 1);   // one file

    CHECK(has(w.save(w.folder / L"H\u00FCgel.obj"), "plain letters"));
    CHECK(has(w.save(w.folder / "none" / "hill.obj"), "Not saved: "));
}

CM_TEST(shell_simple_obj, a_model_with_every_part_hidden_says_so) {
    Window w;
    w.open({-1, -1});
    CHECK(w.settle());
    CHECK(w.tool->result() == nullptr);
    CHECK_EQ(w.tool->status(), std::string("There is no part with a shape on show."));
}

CM_TEST(shell_simple_obj, closed_while_it_works) {
    Window w;
    w.open();
    w.tool.reset();
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    CHECK(!w.tool);
}

CM_TEST(shell_simple_obj, the_picture_is_the_mesh_in_the_games_space) {
    eg::SimpleMesh mesh;
    mesh.points = {{0, 0, 0}, {1, 0, 0}, {0, 2, 0}};
    mesh.faces = {{0, 1, 2}};
    const auto p = shell::simple_picture(mesh);
    CHECK(p != nullptr);
    if (!p) return;
    CHECK_EQ(p->meshes.size(), size_t{1});
    const auto& v = p->meshes[0].vertices;
    CHECK_EQ(v.size(), size_t{3});
    CHECK_NEAR(v[1].pz, -78.74, 1e-3);   // two metres up
    CHECK_NEAR(v[2].px, -39.37, 1e-3);
    CHECK_NEAR(std::abs(v[0].ny), 1.0, 1e-5);
    CHECK(shell::simple_picture({}) == nullptr);
}
