/// @file
/// @brief A tool window's model preview (castlemist/ui/model_surface.h): a child
///        window drawing castlemist::render on a view state of its own.
///
/// Every call into the renderer here is inside a render::ViewScope for the
/// surface's view, and nothing inside a scope runs another window's code: the
/// main window's model view draws through the same renderer functions, on the
/// state that is current outside any scope.

#include "castlemist/ui/model_surface.h"

#include "detail/app_state.h"
#include "detail/model_view_input.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>

#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"

namespace castlemist::ui {
namespace {

namespace r = castlemist::render;

const wchar_t* const kSurfaceClass = L"Gw2ToolModelWnd";

constexpr UINT_PTR kTickTimer = 1;

// The view a preview starts from and resets to. The renderer's own reset looks
// along the model's up axis (the archive's models stand along -Z, and the camera
// looks down +Z), which shows a character as the top of its head: a preview
// stands the model up and turns it a little, with the renderer's own orbit, and
// steps back until the whole of it is in the frame of @p aspect (width / height).
constexpr float kHomeTilt = 1.5707963f;   // a quarter turn: -Z up becomes the screen's up
constexpr float kHomeTurn = 0.45f;        // then a three-quarter view

void home_view(const ModelPreview* model, float aspect) {
    r::reset_view();
    r::orbit(0.0f, kHomeTilt);
    r::orbit(kHomeTurn, 0.0f);
    if (!model || !(model->radius > 1e-3f)) return;
    // The model's reach from its centre: up and down, and to any side once turned.
    float up = 0.0f, side2 = 0.0f;
    for (const ModelMeshCPU& m : model->meshes)
        for (const GVertex& v : m.vertices) {
            const float dx = v.px - model->center[0], dy = v.py - model->center[1];
            up = std::max(up, std::fabs(v.pz - model->center[2]));
            side2 = std::max(side2, dx * dx + dy * dy);
        }
    const float side = std::sqrt(side2);
    if (up + side <= 1e-3f) return;
    // Far enough that the nearest part of it still fits the frame's height and width.
    const float t = std::tan(0.5f * r::camera_fov_y());
    const float need = side + std::max(up / t, side / (t * std::max(aspect, 0.1f)));
    r::Camera camera = r::camera();
    camera.distance = 1.06f * need / model->radius;
    r::set_camera(camera);
}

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
            home_view(nullptr, 1.0f);
        }
    }
    if (!ok) return nullptr;   // ~ModelSurface destroys the window and the view
    return s;
}

ModelSurface::~ModelSurface() {
    if (hwnd_) {
        KillTimer(hwnd_, kTickTimer);
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
    }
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
        r::set_playing(false);
        if (model) {
            const bool keep = keep_view && model_;
            const r::Camera camera = r::camera();
            r::set_model(*model);   // resets the view
            if (keep) r::set_camera(camera);
            else home_view(model.get(), aspect());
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
    sync_timer();
    redraw();
}

void ModelSurface::reset_view() {
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        home_view(model_.get(), aspect());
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
    {
        r::ViewScope scope(CM_SURFACE_VIEW);
        r::save_screenshot(bmp_path.c_str());
    }
    GetWindowRect(hwnd_, &screen_rect);
    return true;
}

// The frame timer runs only while something moves by itself, as the main view's does
// (sync_anim_timer): a playing clip, baked effects, a scrolling material.
void ModelSurface::sync_timer() {
    if (!hwnd_) return;
    bool moving = false;
    if (model_) {
        r::ViewScope scope(CM_SURFACE_VIEW);
        moving = r::is_playing() || (r::has_effects() && r::show_effects()) || r::has_scrolling_materials();
    }
    if (moving == ticking_) return;
    ticking_ = moving;
    if (moving) SetTimer(hwnd_, kTickTimer, 16, nullptr);
    else KillTimer(hwnd_, kTickTimer);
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
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(hwnd, &ps);
        {
            r::ViewScope scope(CM_SURFACE_VIEW);
            r::render();
        }
        ++frames_;
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SIZE: {
        bool resized = false;
        {
            r::ViewScope scope(CM_SURFACE_VIEW);
            resized = r::on_resize(LOWORD(lparam), HIWORD(lparam));
        }
        if (resized) redraw();
        return 0;
    }
    case WM_TIMER:
        if (wparam == kTickTimer) redraw();
        return 0;
    case WM_MOUSEWHEEL: {
        r::ViewScope scope(CM_SURFACE_VIEW);
        zoom_by_wheel(GET_WHEEL_DELTA_WPARAM(wparam) / WHEEL_DELTA);
        redraw();
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(hwnd);   // the wheel goes to the window with the focus
        SetCapture(hwnd);
        dragging_ = true;
        drag_last_ = POINT{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
        return 0;
    case WM_MOUSEMOVE:
        if (dragging_) {
            const POINT now{GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
            {
                r::ViewScope scope(CM_SURFACE_VIEW);
                orbit_by_drag(drag_last_, now);
            }
            drag_last_ = now;
            redraw();
        }
        return 0;
    case WM_LBUTTONUP:
        if (dragging_) {
            dragging_ = false;
            ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED:
        dragging_ = false;
        return 0;
    case WM_LBUTTONDBLCLK:
        reset_view();
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

#undef CM_SURFACE_VIEW

} // namespace castlemist::ui
