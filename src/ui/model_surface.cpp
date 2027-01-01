/// @file
/// @brief A tool window's model preview (castlemist/ui/model_surface.h): a child
///        window drawing castlemist::render on a view state of its own.
///
/// Every call into the renderer here is inside a render::ViewScope for the
/// surface's view, and nothing inside a scope runs another window's code: the
/// main window's model view draws through the same renderer functions, on the
/// state that is current outside any scope.

#include "castlemist/ui/model_surface.h"

#include "castlemist/render/aim_view.h"
#include "castlemist/render/character_camera.h"
#include "castlemist/render/ground_view.h"
#include "castlemist/render/worn_view.h"

#include "detail/app_state.h"
#include "detail/model_view_input.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/render/pose_view.h"
#include "castlemist/render/riders.h"
#include "castlemist/render/soft_light.h"
#include "castlemist/ui/frame_meter.h"

namespace castlemist::ui {
namespace {

namespace r = castlemist::render;

const wchar_t* const kSurfaceClass = L"Gw2ToolModelWnd";

constexpr UINT_PTR kDeviceTimer = 2;

r::RenderMode render_mode(ModelSurface::Mode m) {
    switch (m) {
    case ModelSurface::Mode::Plain: return r::RenderMode::Plain;
    case ModelSurface::Mode::Wireframe: return r::RenderMode::Wireframe;
    case ModelSurface::Mode::Shader: return r::RenderMode::GameShader;
    default: return r::RenderMode::Full;
    }
}

} // namespace

bool fit_model_bounds(ModelPreview& model) {
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    bool any = false;
    for (const ModelMeshCPU& m : model.meshes)
        for (const GVertex& v : m.vertices) {
            const float p[3] = {v.px, v.py, v.pz};
            for (int i = 0; i < 3; ++i) {
                lo[i] = std::min(lo[i], p[i]);
                hi[i] = std::max(hi[i], p[i]);
            }
            any = true;
        }
    if (!any) return false;
    // The sphere holds the box when it holds the box's farthest corner.
    float far2 = 0.0f;
    for (int i = 0; i < 3; ++i) {
        const float d = std::max(std::fabs(lo[i] - model.center[i]), std::fabs(hi[i] - model.center[i]));
        far2 += d * d;
    }
    const float reach = model.radius * 1.05f;
    if (far2 <= reach * reach) return false;
    float ext2 = 0.0f;
    for (int i = 0; i < 3; ++i) {
        model.center[i] = (lo[i] + hi[i]) * 0.5f;
        ext2 += (hi[i] - lo[i]) * (hi[i] - lo[i]);
    }
    model.radius = 0.5f * std::sqrt(ext2);   // as model_preview.cpp measures a model it reads
    if (model.radius < 1e-3f) model.radius = 1.0f;
    return true;
}

void ModelSurface::ViewDeleter::operator()(void* view) const { r::destroy_view(static_cast<r::View*>(view)); }

#define CM_SURFACE_VIEW static_cast<r::View*>(view_.get())

std::unique_ptr<ModelSurface> ModelSurface::create(HWND parent) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.style = CS_DBLCLKS;
        wc.lpfnWndProc = proc;
        wc.hInstance = g_hinstance ? g_hinstance : GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kSurfaceClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    std::unique_ptr<ModelSurface> s(new ModelSurface);
    s->hwnd_ = CreateWindowExW(0, kSurfaceClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 64, 64, parent, nullptr,
                               g_hinstance ? g_hinstance : GetModuleHandleW(nullptr), s.get());
    if (!s->hwnd_) return nullptr;
    s->view_.reset(r::create_view());
    bool ok = false;
    {
        r::ViewScope scope(static_cast<r::View*>(s->view_.get()));
        ok = r::initialize(s->hwnd_);
        if (ok) {
            // A preview is looked at, not edited: no transform gizmo. The grid, the
            // lighting rig and the light pre-pass keep the renderer's defaults.
            r::set_gizmo_mode(r::GizmoMode::None);
            r::set_mode(r::RenderMode::Full);
            r::set_grid_under_feet(true);
            r::home_view(1.0f);
        }
    }
    if (!ok) return nullptr;   // ~ModelSurface destroys the window and the view
    SetTimer(s->hwnd_, kDeviceTimer, kLostViewsMs, nullptr);
    return s;
}

ModelSurface::~ModelSurface() {
    if (hwnd_) {
        ticker_.stop();
        KillTimer(hwnd_, kDeviceTimer);
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    }
    shot_.reset();
    layers_.reset();
    view_.reset();   // the swap chain goes before its window
    model_.reset();
    if (hwnd_ && IsWindow(hwnd_)) DestroyWindow(hwnd_);
    hwnd_ = nullptr;
}

void ModelSurface::place(const RECT& rc) {
    if (!hwnd_) return;
    RECT now{};
    GetWindowRect(hwnd_, &now);
    MapWindowPoints(nullptr, GetParent(hwnd_), reinterpret_cast<POINT*>(&now), 2);
    const bool same = now.left == rc.left && now.top == rc.top && now.right == rc.right && now.bottom == rc.bottom;
    if (same && IsWindowVisible(hwnd_)) return;   // no same-size resize (UI2 F3)
    SetWindowPos(hwnd_, HWND_TOP, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

float ModelSurface::aspect() const {
    RECT rc{};
    if (!hwnd_ || !GetClientRect(hwnd_, &rc) || rc.bottom <= 0) return 1.0f;
    return static_cast<float>(rc.right) / static_cast<float>(rc.bottom);
}

void ModelSurface::hide() {
    if (hwnd_ && IsWindowVisible(hwnd_)) ShowWindow(hwnd_, SW_HIDE);
}

void ModelSurface::set_model(std::shared_ptr<const ModelPreview> model, bool keep_view) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (model && (down_ || r::device_lost())) {
            last_loss_ = GetTickCount64();
            down_ = !r::recover_device(hwnd_, nullptr);
        }
        r::set_playing(false);
        if (model) {
            const bool keep = keep_view && model_;
            const r::Camera camera = r::camera();
            r::set_model(*model);   // resets the view
            r::home_view(aspect());
            if (keep) r::set_camera(camera);
            else at_place_ = true;
            r::clear_environment_rig();   // a lone model: the game's own preview rig
            // Shader mode needs the game's materials; a model without them falls back.
            if (mode_ == Mode::Shader && model->gameMaterials.empty()) mode_ = Mode::Full;
            r::set_mode(render_mode(mode_));
            r::set_show_skeleton(skeleton_ && r::has_skeleton());
            r::set_animation(-1);
        } else {
            r::clear_model();
        }
    }
    model_ = std::move(model);
    moved_.clear();
    ++version_;
    sync_timer();
    redraw();
}

bool ModelSurface::update_vertices(const std::vector<MeshVertices>& meshes) {
    if (!model_) return false;
    std::vector<size_t> first;   // each mesh's first vertex, as set_model lays them out
    size_t at = 0;
    for (const ModelMeshCPU& m : model_->meshes) {
        first.push_back(at);
        at += m.vertices.size();
    }
    for (const MeshVertices& m : meshes)
        if (m.mesh >= first.size() || m.vertices.size() != model_->meshes[m.mesh].vertices.size()) return false;
    bool ok = true;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        for (const MeshVertices& m : meshes) ok = r::update_vertices(first[m.mesh], m.vertices.data(), m.vertices.size()) && ok;
    }
    for (const MeshVertices& m : meshes) {
        const auto had = std::find_if(moved_.begin(), moved_.end(), [&](const MeshVertices& o) { return o.mesh == m.mesh; });
        if (had == moved_.end()) moved_.push_back(m);
        else had->vertices = m.vertices;
    }
    ++version_;
    redraw();
    return ok;
}

void ModelSurface::frame_box(const float lo[3], const float hi[3]) {
    if (!model_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::frame_box(lo, hi);
    }
    reset_view();
}

// Before every frame: it glides, and the model's middle can change with what it wears.
void ModelSurface::place_camera() {
    if (!game_camera() || !model_ || (free_camera_ && !at_place_)) return;
    r::ViewScope scope(CM_SURFACE_VIEW);
    r::place_character(character_->place(aspect()));
}

void ModelSurface::camera_changed() {
    if (!game_camera()) return reset_view();
    at_place_ = true;
    sync_timer();
    redraw();
}

void ModelSurface::reset_view() {
    if (game_camera()) {
        character_->reset();
        return camera_changed();
    }
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::home_view(aspect());
    }
    redraw();
}

r::Camera ModelSurface::camera() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::camera();
}

void ModelSurface::set_camera(const r::Camera& camera) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_camera(camera);
    }
    redraw();
}

void ModelSurface::set_mode(Mode mode) {
    if (mode == Mode::Shader && !shader_available()) return;
    mode_ = mode;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_mode(render_mode(mode));
    }
    sync_timer();   // Shader mode may show a scrolling material
    redraw();
}

bool ModelSurface::shader_available() const { return model_ && !model_->gameMaterials.empty(); }

void ModelSurface::set_grid(bool on) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_show_grid(on);
    }
    redraw();
}

void ModelSurface::set_look_at_camera(bool on) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_look_at_camera(on);
    }
    redraw();   // the paint starts the timer that turns it
}

bool ModelSurface::looks_at_camera() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::looks_at_camera();
}

bool ModelSurface::can_look_at_camera() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && r::can_look_at_camera();
}

void ModelSurface::set_in_combat(bool on) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (r::in_combat() == on) return;
        r::set_in_combat(on);
    }
    ++version_;
    sync_timer();
    redraw();
}

bool ModelSurface::in_combat() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::in_combat();
}

bool ModelSurface::has_combat_look() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && r::has_combat_look();
}

void ModelSurface::set_ground(const castlemist::extract::SlopedGround& ground) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (ground.on && !r::ground().on) r::set_show_grid(true);   // it shows the slope
        r::set_ground(ground);
    }
    redraw();
}

bool ModelSurface::grid() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::show_grid();
}

void ModelSurface::set_skeleton(bool on) {
    skeleton_ = on;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_show_skeleton(on && r::has_skeleton());
    }
    redraw();
}

bool ModelSurface::has_skeleton() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && r::has_skeleton();
}

int ModelSurface::clip_count() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ ? r::animation_count() : 0;
}

std::string ModelSurface::clip_name(int index) const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    const char* n = r::animation_name(index);
    return n ? n : "";
}

float ModelSurface::clip_duration(int index) const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::animation_duration(index);
}

void ModelSurface::play_clip(int index) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (!model_ || index < 0 || index >= r::animation_count()) {
            r::set_playing(false);
            r::set_animation(-1);
        } else {
            r::set_animation(index);
            r::set_anim_time(0.0f);
            r::set_playing(true);
        }
    }
    sync_timer();
    redraw();
}

int ModelSurface::clip() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ ? r::current_animation() : -1;
}

bool ModelSurface::playing() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && r::is_playing();
}

void ModelSurface::set_playing(bool on) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_playing(on && model_ && r::current_animation() >= 0);
    }
    sync_timer();
    redraw();
}

void ModelSurface::set_clips(const ModelPreview& carrier) {
    if (!model_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_model_clips(carrier);
    }
    sync_timer();
    redraw();
}

void ModelSurface::pose_clip(int clip, float seconds) {
    if (!model_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_playing(false);
        if (clip < 0 || clip >= r::animation_count()) {
            r::set_animation(-1);
        } else {
            if (r::current_animation() != clip) r::set_animation(clip);
            const float length = r::animation_duration(clip);
            const bool sane = std::isfinite(seconds) && std::isfinite(length) && length > 0;
            r::set_anim_time(sane ? std::clamp(seconds, 0.0f, length) : 0.0f);
        }
    }
    sync_timer();
    redraw();
}

void ModelSurface::seek(float seconds) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (!model_ || r::current_animation() < 0) return;
        r::set_anim_time(seconds < 0.0f ? 0.0f : seconds);
    }
    redraw();
}

void ModelSurface::set_speed(float speed) { speed_ = std::isfinite(speed) ? std::clamp(speed, 0.0f, 8.0f) : 1.0f; }

float ModelSurface::clip_time() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && r::current_animation() >= 0 ? r::anim_time() : 0.0f;
}

void ModelSurface::set_light(const preview::Light& light) {
    light_ = light;
    light_.clamp();
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_light_follow(light_.follow);
        r::set_light_angle(light_.height);
        r::set_light_turn(light_.turn);
        r::set_light_intensity(light_.brightness);
        r::set_sun_scale(light_.brightness);
        r::set_ambient(light_.ambient);
    }
    redraw();
}

ModelSurface::Snapshot ModelSurface::snapshot() const {
    Snapshot s;
    s.model = model_;
    s.moved = moved_;
    s.mode = mode_;
    s.light = light_;
    r::ViewScope scope(CM_SURFACE_VIEW);
    s.camera = r::camera();
    s.home = r::at_home_view();
    s.in_combat = r::in_combat();
    s.clip = model_ ? r::current_animation() : -1;
    s.time = s.clip >= 0 ? r::anim_time() : 0.0f;
    s.playing = s.clip >= 0 && r::is_playing();
    if (const auto* mine = r::hand_pose()) s.by_hand = std::make_shared<const castlemist::extract::PoseEditor>(*mine);
    return s;
}

void ModelSurface::show(const Snapshot& s) {
    set_model(s.model);
    if (!s.moved.empty()) update_vertices(s.moved);
    set_mode(s.mode);
    set_light(s.light);
    if (s.studio) set_studio_light(*s.studio);
    if (!s.model) return;
    set_in_combat(s.in_combat);
    if (s.look) set_look(*s.look);
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (!s.home && !game_camera()) r::set_camera(s.camera);
        r::set_riders(s.riders);
    }
    if (s.clip >= 0) {
        pose_clip(s.clip, s.time);
        if (s.playing) set_playing(true);
    }
    if (s.by_hand) in_view([&] { r::show_hand_pose(*s.by_hand); }, true);
}

bool ModelSurface::in_view(const std::function<void()>& what, bool edits) {
    if (!model_ || down_ || (edits && shot_)) return false;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        what();
    }
    if (edits) {
        sync_timer();
        redraw();
    }
    return true;
}

void ModelSurface::set_look(const r::ModelLook& look) {
    if (!model_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_model_look(look);
    }
    sync_timer();
    redraw();
}

void ModelSurface::set_studio_light(const r::StudioLight& light) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_studio_light(light);
    }
    redraw();
}

r::StudioLight ModelSurface::studio_light() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::studio_light();
}

void ModelSurface::refresh_materials() {
    if (!model_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::refresh_model_materials(*model_);
    }
    sync_timer();
    redraw();
}

void ModelSurface::set_backdrop(const r::Backdrop& backdrop) {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_backdrop(backdrop);
    }
    redraw();
}

void ModelSurface::turn(float yaw, float pitch) {
    place_camera();   // from where a glide has come to
    at_place_ = false;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::orbit_in_focus(-yaw, -pitch);   // the model follows the drag (orbit_by_drag)
    }
    redraw();
}

void ModelSurface::zoom(float factor) {
    place_camera();
    at_place_ = false;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::zoom(factor);
    }
    redraw();
}

void ModelSurface::move(float right, float up) {
    place_camera();
    at_place_ = false;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::move_view(right, up);
    }
    redraw();
}

bool ModelSurface::begin_photo(int width, int height, bool clear, std::string& error) {
    if (!model_) {
        error = "There is no model to take a picture of yet.";
        return false;
    }
    place_camera();
    r::ViewScope scope(CM_SURFACE_VIEW);
    // Without a graphics card a big frame takes seconds.
    shot_ = r::PhotoShot::begin(width, height, clear, r::drawn_in_software() ? 4 : 16, error);
    return shot_ != nullptr;
}

bool ModelSurface::step_photo(std::string& error) {
    if (!shot_) return false;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (shot_->step()) return true;
    }
    error = shot_->error();
    drop_photo();
    return false;
}

r::PhotoSums ModelSurface::take_photo() {
    r::PhotoSums sums = shot_ ? shot_->take() : r::PhotoSums{};
    drop_photo();
    return sums;
}

void ModelSurface::drop_photo() {
    shot_.reset();
    redraw();
}

bool ModelSurface::can_soft_light() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return model_ && !down_ && r::soft::can_light();
}

static r::PhotoShot::Layered layered(const std::shared_ptr<const ModelPreview>& model, int width, int height, bool floor, float time) {
    r::PhotoShot::Layered what;
    what.model = model;
    what.width = width;
    what.height = height;
    what.floor = floor;
    what.time = time;
    return what;
}

bool ModelSurface::begin_layers(int width, int height, bool clear, bool floor, std::string& error) {
    RECT rc{};
    if (!model_ || !hwnd_ || !GetClientRect(hwnd_, &rc)) return false;
    place_camera();
    r::ViewScope scope(CM_SURFACE_VIEW);
    layers_ = r::PhotoShot::begin_layers(static_cast<int>(rc.right), static_cast<int>(rc.bottom), clear, r::drawn_in_software() ? 2 : 8,
                                         layered(model_, width, height, floor, -1), error);
    return layers_ != nullptr;
}

bool ModelSurface::step_layers(std::string& error) {
    if (!layers_) return false;
    r::ViewScope scope(CM_SURFACE_VIEW);
    if (layers_->step()) return true;
    error = layers_->error();
    layers_.reset();
    return false;
}

static ModelSurface::LayerShot taken(std::unique_ptr<r::PhotoShot> shot) {
    if (!shot) return {};
    return {shot->take_layers(), shot->scene(), shot->time()};
}

ModelSurface::LayerShot ModelSurface::take_layers() { return taken(std::move(layers_)); }

bool ModelSurface::begin_layer_photo(int width, int height, bool clear, bool floor, float time, std::string& error) {
    if (!model_) return false;
    place_camera();
    r::ViewScope scope(CM_SURFACE_VIEW);
    shot_ = r::PhotoShot::begin_layers(width, height, clear, r::drawn_in_software() ? 4 : 16, layered(model_, width, height, floor, time), error);
    return shot_ != nullptr;
}

ModelSurface::LayerShot ModelSurface::take_layer_photo() {
    LayerShot out = taken(std::move(shot_));
    redraw();
    return out;
}

uint64_t ModelSurface::change() {
    place_camera();
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::picture_key();
}

void ModelSurface::set_still(const r::PhotoPixels* picture) {
    if (!picture && !has_still()) return;
    still_of_ = picture ? change() : 0;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::set_still(picture);
    }
    sync_timer();
    redraw();
}

bool ModelSurface::has_still() const {
    r::ViewScope scope(CM_SURFACE_VIEW);
    return r::has_still();
}

ModelSurface::Stats ModelSurface::stats() const {
    Stats s;
    if (!model_) return s;
    s.meshes = static_cast<int>(model_->meshes.size());
    s.triangles = static_cast<int>(model_->totalTris);
    s.vertices = static_cast<int>(model_->totalVerts);
    s.joints = static_cast<int>(model_->joints.size());
    s.clips = static_cast<int>(model_->animClips.size());
    s.textures = static_cast<int>(model_->textures.size());
    if (s.triangles == 0 || s.vertices == 0) {
        // A composed model does not always carry the totals: count them.
        size_t tris = 0, verts = 0;
        for (const ModelMeshCPU& m : model_->meshes) {
            tris += m.indices.size() / 3;
            verts += m.vertices.size();
        }
        s.triangles = static_cast<int>(tris);
        s.vertices = static_cast<int>(verts);
    }
    return s;
}

bool ModelSurface::save_frame(const std::string& bmp_path, RECT& screen_rect) {
    if (!hwnd_ || !IsWindowVisible(hwnd_)) return false;
    place_camera();
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::save_screenshot(bmp_path.c_str());
    }
    GetWindowRect(hwnd_, &screen_rect);
    return true;
}

// The frame timer runs only while something moves by itself, as the main view's does
// (sync_anim_timer): render::moves_by_itself. Every paint asks again.
void ModelSurface::sync_timer() {
    if (!hwnd_) return;
    bool moving = false;
    if (model_) {
        r::ViewScope scope(CM_SURFACE_VIEW);
        moving = !r::has_still() && r::moves_by_itself();
    }
    ticker_.run_while(hwnd_, moving || (game_camera() && character_->moving()));
}

// As check_lost_views, for this view.
void ModelSurface::check_device() {
    if (down_) return;
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        if (!r::device_lost()) return;
        down_ = lost_again(last_loss_) || !r::recover_device(hwnd_, model_.get());
        if (down_) r::shutdown();
    }
    if (down_) return say_view_gone(GetAncestor(hwnd_, GA_ROOT));
    sync_timer();
    redraw();
}

void ModelSurface::redraw() {
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK ModelSurface::proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lparam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    auto* self = reinterpret_cast<ModelSurface*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    // Before the renderer exists (CreateWindow's own messages) and after the surface let go.
    if (!self || !self->view_) {
        if (msg == WM_ERASEBKGND) return 1;
        return DefWindowProcW(hwnd, msg, wparam, lparam);
    }
    return self->handle(msg, wparam, lparam);
}

LRESULT ModelSurface::handle(UINT msg, WPARAM wparam, LPARAM lparam) {
    const HWND hwnd = hwnd_;
    bool taken = false;
    if (!dragging_ && !shot_) in_view([&] { taken = pose_by_mouse(hwnd, msg, wparam, lparam); }, false);
    if (taken) {
        if (msg == WM_LBUTTONDOWN) SetFocus(hwnd);
        return 0;
    }
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        if (shot_) {   // a picture is being taken of this very moment: the last frame stays
            EndPaint(hwnd, &ps);
            return 0;
        }
        {
            FrameMeter meter(MeteredView::Surface);
            place_camera();
            r::ViewScope scope(CM_SURFACE_VIEW);
            if (r::has_still() && r::picture_key() != still_of_) r::set_still(nullptr);
            // The renderer runs a clip in real time: at another speed, what the frame added is scaled.
            const float before = r::anim_time();
            r::render();
            const float added = r::anim_time() - before;
            if (speed_ != 1.0f && added > 0.0f) r::set_anim_time(before + added * speed_);
        }
        ++frames_;
        EndPaint(hwnd, &ps);
        sync_timer();
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE: {
        bool resized = false;
        {
            r::ViewScope scope(CM_SURFACE_VIEW);
            resized = r::on_resize(LOWORD(lparam), HIWORD(lparam));
            if (resized && model_ && !game_camera()) r::refit_home_view(aspect());
        }
        if (resized) redraw();
        return 0;
    }
    case WM_TIMER:
        if (wparam == kDeviceTimer) check_device();
        return 0;
    case WM_MOUSEWHEEL: {
        if (game_camera() && !free_camera_) {
            character_->wheel(wheel_notches(wparam));
            redraw();
            return 0;
        }
        place_camera();
        at_place_ = false;
        r::ViewScope scope(CM_SURFACE_VIEW);
        zoom_by_wheel(wheel_notches(wparam));
        redraw();
        if (on_view) on_view(false);
        return 0;
    }
    case WM_KEYDOWN:
        if (on_key && on_key(wparam)) return 0;
        break;
    case WM_RBUTTONDOWN:
        if (!free_camera_ || dragging_) break;
        [[fallthrough]];
    case WM_LBUTTONDOWN:
        if (dragging_) return 0;
        SetFocus(hwnd);   // the wheel goes to the window with the focus
        SetCapture(hwnd);
        dragging_ = true;
        moving_ = free_camera_ && (msg == WM_RBUTTONDOWN || (wparam & MK_SHIFT));
        drag_last_ = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            const POINT now{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            if (shot_) {
                drag_last_ = now;
                return 0;
            }
            if (game_camera() && !free_camera_) {
                character_->drag(static_cast<float>(now.x - drag_last_.x));
            } else {
                place_camera();
                at_place_ = false;
                r::ViewScope scope(CM_SURFACE_VIEW);
                if (moving_) {
                    RECT rc{};
                    GetClientRect(hwnd, &rc);
                    const float h = static_cast<float>(std::max(1L, rc.bottom));
                    r::move_view(static_cast<float>(now.x - drag_last_.x) / h, static_cast<float>(drag_last_.y - now.y) / h);
                } else if (free_camera_) {
                    r::orbit_in_focus(static_cast<float>(drag_last_.x - now.x) * 0.01f, static_cast<float>(drag_last_.y - now.y) * 0.01f);
                } else {
                    orbit_by_drag(drag_last_, now);
                }
            }
            drag_last_ = now;
            redraw();
            if (on_view) on_view(false);
        }
        return 0;
    case WM_RBUTTONUP:
    case WM_LBUTTONUP:
        if (dragging_ && !(free_camera_ && (wparam & (MK_LBUTTON | MK_RBUTTON)))) {
            dragging_ = false;
            ReleaseCapture();
        }
        if (msg == WM_RBUTTONUP) break;
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        reset_view();
        if (on_view) on_view(true);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

#undef CM_SURFACE_VIEW

} // namespace castlemist::ui
