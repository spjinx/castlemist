/// @file
/// @brief The model viewer as photo mode's subject (castlemist/ui/shell_photo.h, viewer_photo).
///
/// It only reads the main view: the model on show and all that was set on it (hidden parts,
/// dyes and material edits, blend shapes, level of detail, transform, light). In Game 1:1, which
/// photo mode does not draw, the model is drawn with the game's materials instead.

#include "castlemist/ui/shell_photo.h"

#include <filesystem>

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/portrait_view.h"
#include "castlemist/render/riders.h"
#include "castlemist/ui/shell_bridge.h"
#include "detail/app_state.h"

namespace castlemist::ui::shell {
namespace {

namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;

/// The model on show in the model viewer, or null: a collision file, a map, or no model at all.
std::shared_ptr<const ModelPreview> viewer_model() {
    if (!g_app || !g_app->has_loaded_entry || r::scene_shown()) return nullptr;
    const ExtractedEntry& e = g_app->current_entry();
    if (e.kind != PreviewKind::Model || e.collision || !e.model) return nullptr;
    // Bones alone are no picture.
    return e.model->meshes.empty() && !r::has_effects() ? nullptr : e.model;
}

ModelSurface::Mode surface_mode(r::RenderMode m) {
    switch (m) {
    case r::RenderMode::Plain: return ModelSurface::Mode::Plain;
    case r::RenderMode::Wireframe: return ModelSurface::Mode::Wireframe;
    case r::RenderMode::GameShader: return ModelSurface::Mode::Shader;
    default: return ModelSurface::Mode::Full;
    }
}

std::string subject_name() {
    if (!g_app->loose_path.empty()) return wide_to_utf8(std::filesystem::path(g_app->loose_path).stem().wstring());
    const uint32_t base = g_app->current_mft_index + 1;
    const std::string name = viewer_name(row_name(base, false));
    return name.empty() ? "Model " + std::to_string(base) : name;
}

ModelSurface::Snapshot viewer_snapshot(const std::shared_ptr<const ModelPreview>& model) {
    ModelSurface::Snapshot s;
    s.model = model;
    if (r::model_edits().vertices) {
        const std::vector<GVertex> all = r::model_vertices();
        size_t at = 0;
        for (size_t i = 0; i < model->meshes.size() && at + model->meshes[i].vertices.size() <= all.size(); ++i) {
            const auto from = all.begin() + static_cast<std::ptrdiff_t>(at);
            at += model->meshes[i].vertices.size();
            s.moved.push_back({i, {from, all.begin() + static_cast<std::ptrdiff_t>(at)}});
        }
    }
    s.light.follow = r::light_follow();
    s.light.height = r::light_angle();
    s.light.turn = r::light_turn();
    s.light.brightness = r::light_intensity();
    s.light.ambient = r::ambient();
    s.studio = r::studio_light();
    s.look = r::model_look();
    s.clip = r::current_animation();
    s.riders = r::riders();
    const bool game = g_app->bgfx_view_active && gv::has_model();
    if (g_app->bgfx_view_active) {   // its camera is of another kind: the start view, or the portrait
        s.mode = ModelSurface::Mode::Shader;
        if (const auto portrait = game ? gv::portrait() : std::nullopt) {
            const r::Camera own = r::camera();
            r::place_portrait(portrait->camera);
            s.camera = r::camera();
            s.camera.portrait = portrait->light;
            s.camera.portrait.still = gv::at_portrait() ? 1 : 0;   // then the lens fits the photo's frame
            s.home = false;
            r::set_camera(own);
        }
    } else {
        s.mode = surface_mode(g_app->model_mode);
        s.camera = r::camera();
        s.home = r::at_home_view();
    }
    if (s.clip >= 0) {
        s.time = game ? gv::anim_time() : r::anim_time();
        s.playing = game ? gv::is_playing() : r::is_playing();
    }
    return s;
}

} // namespace

bool viewer_photo_ok() { return viewer_model() != nullptr; }

PhotoSource viewer_photo() {
    /// What version() saw last; it counts up when that changes.
    struct Seen {
        uint64_t count = 0;
        std::weak_ptr<const ModelPreview> model;
        r::ModelEdits edits;
        r::ModelLook look;
        std::shared_ptr<const castlemist::extract::RiderScene> riders;
    };
    PhotoSource src;
    if (!viewer_photo_ok()) return src;
    src.name = subject_name();
    src.version = [seen = std::make_shared<Seen>()]() -> uint64_t {
        const auto model = viewer_model();
        if (!model) return 0;
        const r::ModelEdits edits = r::model_edits();
        r::ModelLook look = r::model_look();
        if (seen->count == 0 || seen->model.lock() != model || !(seen->edits == edits) || !(seen->look == look) ||
            seen->riders != r::riders())
            *seen = {seen->count + 1, model, edits, std::move(look), r::riders()};
        return seen->count;
    };
    src.look = [] {
        PhotoSource::Look l;
        const auto model = viewer_model();
        if (!model) return l;
        l.view = viewer_snapshot(model);
        l.name = subject_name();
        l.subject = std::to_string(g_app->current_mft_index) + ' ' + wide_to_utf8(g_app->loose_path);
        l.edits = r::model_edits();
        return l;
    };
    // While the next file is read there is no model, but there may be one again.
    src.gone = [] { return !g_app || (!viewer_model() && !g_app->preview_request.in_flight); };
    return src;
}

} // namespace castlemist::ui::shell
