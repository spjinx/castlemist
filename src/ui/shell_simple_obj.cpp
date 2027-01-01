/// @file
/// @brief The simple .obj export's controller (castlemist/ui/shell_simple_obj.h).

#include "castlemist/ui/shell_simple_obj.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <new>

#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {

namespace eg = castlemist::exportgltf;
namespace r = castlemist::render;

bool simple_obj_ready() {
    return g_app && g_app->has_loaded_entry && g_app->current_entry().kind == PreviewKind::Model && g_app->current_entry().model;
}

std::optional<SimpleObjModel> simple_obj_model_of_viewer() {
    if (!simple_obj_ready()) return std::nullopt;
    SimpleObjModel s;
    s.name = wide_to_utf8(std::filesystem::path(suggested_save_name(L".obj")).stem().wstring());
    s.model = copy_shown_model();
    s.picked.assign(s.model->meshes.size(), 0);
    for (int i = 0; i < r::submesh_count(); ++i) {
        const size_t slot = r::part_slot(i);
        // Parts a clip shows and hides: as they are on show, so a variant comes out as itself.
        const bool by_clip = !r::part_far_copy(i) && slot < s.picked.size() && s.model->meshes[slot].visBone != 0;
        if (slot < s.picked.size() && (by_clip || r::part_picked(i))) s.picked[slot] = r::part_shown(i) ? 1 : -1;
    }
    return s;
}

std::optional<int> parse_faces(const std::string& text) {
    int v = 0;
    bool any = false;
    for (const char c : text) {
        if (c == ' ' || c == ',' || c == '.' || c == '\'') continue;   // as people group thousands
        if (c < '0' || c > '9' || v > eg::kSimpleFacesMax) return std::nullopt;
        v = v * 10 + (c - '0');
        any = true;
    }
    if (!any || v < eg::kSimpleFacesMin || v > eg::kSimpleFacesMax) return std::nullopt;
    return v;
}

std::shared_ptr<const ModelPreview> simple_picture(const eg::SimpleMesh& from) {
    if (from.empty()) return nullptr;
    auto out = std::make_shared<ModelPreview>();
    ModelMaterialCPU grey;
    grey.flat = ModelMaterialCPU::Flat::Solid;
    grey.tint[0] = grey.tint[1] = grey.tint[2] = 0.78f;
    out->materials.push_back(std::move(grey));
    ModelMeshCPU mesh;
    constexpr auto k = static_cast<float>(eg::kGameUnitsPerMetre);
    for (const auto& f : from.faces) {
        GVertex v[3]{};
        for (size_t c = 0; c < 3; ++c) {
            const auto& p = from.points[f[c == 0 ? 0 : 3 - c]];   // back into the game's space: x turned over again
            v[c].px = -p[0] * k, v[c].py = p[2] * k, v[c].pz = -p[1] * k;
        }
        const float e[3] = {v[1].px - v[0].px, v[1].py - v[0].py, v[1].pz - v[0].pz}, g[3] = {v[2].px - v[0].px, v[2].py - v[0].py, v[2].pz - v[0].pz};
        const float n[3] = {e[1] * g[2] - e[2] * g[1], e[2] * g[0] - e[0] * g[2], e[0] * g[1] - e[1] * g[0]};
        const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        for (GVertex& c : v) {
            if (l > 0) c.nx = n[0] / l, c.ny = n[1] / l, c.nz = n[2] / l;
            else c.nz = -1;
            mesh.indices.push_back(static_cast<uint32_t>(mesh.vertices.size()));
            mesh.vertices.push_back(c);
        }
    }
    mesh.vertexCount = static_cast<uint32_t>(mesh.vertices.size());
    out->meshes.push_back(std::move(mesh));
    out->radius = 0;
    fit_model_bounds(*out);
    return out;
}

std::function<std::optional<std::wstring>(HWND, const std::wstring&)> SimpleObjTool::ask = [](HWND owner, const std::wstring& file) {
    return pick_save_file(owner, L"Save the simple OBJ", L"Simple model (*.obj)\0*.obj\0All files\0*.*\0", L"obj", file);
};

SimpleObjTool::SimpleObjTool(HWND top, SimpleObjModel source) : top_(top), name_(std::move(source.name)), worker_(std::make_unique<ToolWorker>()) {
    if (top_ && (surface_ = ModelSurface::create(top_))) {
        surface_->set_grid(false);
        surface_->set_light({40.0f, 0.45f, 1.35f, 0.4f, true});   // from the side: the faces show
    }
    working_ = true;
    status_ = "Reading the model...";
    worker_->run([this, source = std::move(source)]() -> ToolWorker::Done {
        auto read = std::make_shared<eg::SimpleSource>();
        std::string error;
        try {
            *read = eg::simple_source(*source.model, &source.picked);
        } catch (const std::exception&) {
            error = "There is not enough memory for this model.";
        }
        return [this, read, error] {
            working_ = false;
            status_ = !error.empty() ? error : read->empty() ? "There is no part with a shape on show." : "";
            if (error.empty() && !read->empty()) {
                source_ = read;
                make();
            }
            changed();
        };
    });
}

SimpleObjTool::~SimpleObjTool() {
    if (stop_) *stop_ = true;
}

void SimpleObjTool::changed() {
    if (on_change) on_change();
}

void SimpleObjTool::set_faces(int faces) {
    faces = std::clamp(faces, eg::kSimpleFacesMin, eg::kSimpleFacesMax);
    if (faces == faces_ || saving_) return;
    faces_ = faces;
    if (source_) make();
    changed();
}

void SimpleObjTool::make() {
    if (stop_) *stop_ = true;   // the last one is not wanted any more
    stop_ = std::make_shared<std::atomic<bool>>(false);
    working_ = true;
    result_.reset();
    status_.clear();
    worker_->run([this, source = source_, faces = faces_, stop = stop_]() -> ToolWorker::Done {
        auto made = std::make_shared<eg::SimpleResult>();
        try {
            *made = eg::make_simple(*source, faces, [stop] { return stop->load(); });
        } catch (const std::bad_alloc&) {
            *made = {};
        }
        return [this, made, stop] {
            if (*stop) return;
            working_ = false;
            if (made->mesh.empty()) {
                status_ = "There is not enough memory for this model.";
            } else {
                result_ = made;
                draw();
            }
            changed();
        };
    });
}

void SimpleObjTool::draw() {
    if (!surface_ || !source_ || !result_) return;
    const auto picture = simple_picture(before_ ? source_->levels.front() : result_->mesh);
    if (!picture) return;
    surface_->set_model(picture, drawn_);   // the view stays as the user turned it
    surface_->set_mode(lines_ ? ModelSurface::Mode::Wireframe : ModelSurface::Mode::Full);
    drawn_ = true;
}

void SimpleObjTool::show_before(bool on) {
    if (on == before_) return;
    before_ = on;
    draw();
    changed();
}

void SimpleObjTool::show_lines(bool on) {
    if (on == lines_) return;
    lines_ = on;
    if (surface_) surface_->set_mode(on ? ModelSurface::Mode::Wireframe : ModelSurface::Mode::Full);
    changed();
}

std::string SimpleObjTool::result_text() const {
    if (!result_) return {};
    const auto s = result_->mesh.size();
    char size[96];
    std::snprintf(size, sizeof size, "%.2f m wide, %.2f m high, %.2f m deep", s[0], s[1], s[2]);
    const auto now = static_cast<uint64_t>(result_->mesh.faces.size()), all = static_cast<uint64_t>(result_->model_faces);
    return "Faces: " + format_count(now) + (now < all ? " of the model's " + format_count(all) : ", all the model has") + "\nSize: " + size;
}

std::string SimpleObjTool::note() const {
    if (!source_ || !source_->light_parts) return {};
    const int n = source_->light_parts;
    return "Left out: " + std::to_string(n) + (n == 1 ? " part that is only light." : " parts that are only light.");
}

void SimpleObjTool::save() {
    if (busy() || !result_) return;
    const std::optional<std::wstring> path = ask(top_, utf8_to_wide(eg::simple_obj_name(name_)) + L".obj");
    if (!path || !result_ || busy()) return;
    saving_ = true;
    status_ = "Saving...";
    worker_->run([this, made = result_, path = *path]() -> ToolWorker::Done {
        const std::wstring file = std::filesystem::path(path).filename().wstring();
        std::string error;
        bool ok = false;
        try {
            ok = eg::write_simple_obj(made->mesh, wide_to_utf8(path), &error);
        } catch (const std::exception&) {
            error = "there is not enough memory";
        }
        const bool plain = std::all_of(file.begin(), file.end(), [](wchar_t c) { return c < 128; });
        return [this, ok, error, plain, name = wide_to_utf8(file)] {
            saving_ = false;
            status_ = !ok ? "Not saved: " + error : "Saved " + name + ". " + (plain ? eg::kSimpleObjWhere : "RefOBJ may not open this name: use plain letters.");
            changed();
        };
    });
    changed();
}

} // namespace castlemist::ui::shell
