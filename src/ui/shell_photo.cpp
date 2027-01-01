/// @file
/// @brief Photo mode's controller (castlemist/ui/shell_photo.h).

#include "castlemist/ui/shell_photo.h"

#include <commctrl.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <new>
#include <sstream>
#include <utility>

#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/render/pose_view.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"

namespace castlemist::ui::shell {
namespace {

constexpr UINT_PTR kShootTimer = 1, kSoftTimer = 2;
constexpr float kDegree = 3.14159265f / 180.0f;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string why_not(DWORD error) {
    switch (error) {
    case ERROR_ACCESS_DENIED:
    case ERROR_WRITE_PROTECT:
    case ERROR_PRIVILEGE_NOT_HELD: return "Castlemist may not write there. Pick another folder.";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "The disk is full.";
    case ERROR_PATH_NOT_FOUND:
    case ERROR_FILE_NOT_FOUND:
    case ERROR_BAD_NETPATH:
    case ERROR_NOT_READY: return "That folder is not there any more.";
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return "Another program has that file open.";
    case ERROR_INVALID_NAME: return "Windows does not allow that file name.";
    case ERROR_FILENAME_EXCED_RANGE: return "That file name is too long.";
    default: return "Windows gave error " + std::to_string(error) + ".";
    }
}

} // namespace

// ---- what there is to pick from ---------------------------------------------------------

std::vector<PhotoPose> photo_poses(const std::vector<std::string>& clips, const std::vector<float>& seconds,
                                   const std::string& filter) {
    std::vector<std::string> words;
    std::istringstream in(lower(filter));
    for (std::string w; in >> w;) words.push_back(w);

    std::vector<PhotoPose> out;
    const auto take = [&](PhotoPose p) {
        const std::string hay = lower(p.label + ' ' + p.clip_name + (p.emote ? " emote" : ""));
        for (const std::string& w : words)
            if (hay.find(w) == std::string::npos) return;
        out.push_back(std::move(p));
    };
    PhotoPose rest;
    rest.label = "Rest pose";
    take(std::move(rest));
    const auto first = static_cast<std::ptrdiff_t>(out.size());
    for (size_t i = 0; i < clips.size(); ++i) {
        PhotoPose p;
        p.clip = static_cast<int>(i);
        p.clip_name = castlemist::ripper::clean_clip_name(clips[i]);
        p.label = castlemist::ripper::emote_label(clips[i]);
        p.emote = !p.label.empty();
        if (!p.emote) p.label = p.clip_name;
        p.seconds = i < seconds.size() ? seconds[i] : 0.0f;
        take(std::move(p));
    }
    std::stable_sort(out.begin() + first, out.end(), [](const PhotoPose& a, const PhotoPose& b) {
        if (a.emote != b.emote) return a.emote;
        const std::string x = lower(a.label), y = lower(b.label);
        return x != y ? x < y : a.clip_name < b.clip_name;
    });
    return out;
}

const std::vector<PhotoSize>& photo_sizes() {
    static const std::vector<PhotoSize> sizes = {
        {"Wide, Full HD", 1920, 1080}, {"Wide, 4K", 3840, 2160}, {"Tall, Full HD", 1080, 1920},
        {"Tall, 4K", 2160, 3840},      {"Square", 2048, 2048},   {"Square, big", 3840, 3840},
        {"Portrait 4:5", 2160, 2700},
    };
    return sizes;
}

const std::vector<PhotoLight>& photo_lights() {
    // A light turned the positive way shines on the left of the picture.
    //                                       turn  height bright around follow
    static const std::vector<PhotoLight> lights = {
        {"As in the preview", {}},
        {"From the front", preview::Light{0.0f, 0.22f, 1.0f, 1.0f, true}},
        {"From the left", preview::Light{60.0f, 0.30f, 1.2f, 0.7f, true}},
        {"From the right", preview::Light{-60.0f, 0.30f, 1.2f, 0.7f, true}},
        {"From above", preview::Light{0.0f, 0.85f, 1.3f, 0.6f, true}},
        {"From behind", preview::Light{155.0f, 0.35f, 2.2f, 0.5f, true}},
        {"Soft", preview::Light{0.0f, 0.30f, 0.5f, 1.5f, true}},
        {"Dark and moody", preview::Light{70.0f, 0.40f, 1.6f, 0.2f, true}},
    };
    return lights;
}

std::optional<uint32_t> parse_colour(const std::string& text) {
    std::string s;
    for (const char c : text)
        if (!std::isspace(static_cast<unsigned char>(c))) s += c;
    if (!s.empty() && s[0] == '#') s.erase(0, 1);
    if (s.size() != 6 || !std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isxdigit(c); })) return std::nullopt;
    return static_cast<uint32_t>(std::stoul(s, nullptr, 16));
}

// ---- the file ---------------------------------------------------------------------------

std::string save_photo(const castlemist::render::PhotoPixels& picture, bool clear, const std::wstring& path) {
    const std::string failed = "The picture was not saved. ";
    std::vector<uint8_t> png;
    try {
        if (clear) {
            png = castlemist::exportgltf::encode_png_bytes(picture.width, picture.height, 4, picture.rgba.data());
        } else {
            std::vector<uint8_t> rgb(picture.rgba.size() / 4 * 3);
            for (size_t p = 0; p < rgb.size() / 3; ++p) std::copy_n(&picture.rgba[p * 4], 3, &rgb[p * 3]);
            png = castlemist::exportgltf::encode_png_bytes(picture.width, picture.height, 3, rgb.data());
        }
    } catch (const std::bad_alloc&) {
        png.clear();
    }
    if (png.empty()) return failed + "There is not enough memory for a picture this big.";

    // Beside the file first: one that is there stays whole until the new one is.
    const std::wstring part = path + L"." + std::to_wstring(GetCurrentProcessId()) + L".part";
    const HANDLE f = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return failed + why_not(GetLastError());
    DWORD error = 0;
    for (size_t at = 0; at < png.size() && !error;) {
        DWORD wrote = 0;
        const DWORD want = static_cast<DWORD>(std::min<size_t>(png.size() - at, 1u << 20));
        if (!WriteFile(f, png.data() + at, want, &wrote, nullptr)) error = GetLastError();
        else if (wrote == 0) error = ERROR_DISK_FULL;
        at += wrote;
    }
    if (!CloseHandle(f) && !error) error = GetLastError();
    if (!error && !MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) error = GetLastError();
    if (!error) return {};
    DeleteFileW(part.c_str());
    return failed + why_not(error);
}

// A file window has a message loop of its own: on the UI thread it would stop all that is not
// a window message. On its own thread, over our window, the app goes on.
std::function<std::optional<std::wstring>(HWND, const std::wstring&)> PhotoTool::ask = [](HWND owner, const std::wstring& file) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    auto path = pick_save_file(owner, L"Save the picture", L"PNG picture (*.png)\0*.png\0", L"png", file);
    if (SUCCEEDED(com)) CoUninitialize();
    return path;
};

void PhotoSource::follow(std::function<ModelSurface*()> view) {
    version = [view]() -> uint64_t {
        const ModelSurface* v = view();
        return v && v->has_model() ? v->version() : 0;
    };
    look = [view] {
        Look l;
        if (const ModelSurface* v = view()) l.view = v->snapshot();
        return l;
    };
}

struct PhotoTool::Asking {
    std::atomic<DWORD> thread{0};
    HANDLE over = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    ~Asking() { CloseHandle(over); }
};

// ---- the tool ---------------------------------------------------------------------------

PhotoTool::PhotoTool(HWND top, PhotoSource source)
    : top_(top), source_(std::move(source)), surface_(ModelSurface::create(top)), worker_(std::make_unique<ToolWorker>()) {
    worker_->on_timer = [this](UINT_PTR id) {
        if (id == kShootTimer) shoot();
        if (id == kSoftTimer) {
            soft_tick();
            if (soft_on_) worker_->set_timer(kSoftTimer, soft_state_ == SoftState::Drawing ? 1 : 30);
        }
    };
    if (!surface_) {
        status_ = "The 3D view could not be made.";
        return;
    }
    surface_->set_free_camera(true);
    surface_->set_grid(false);
    take_camera();
    surface_->on_key = [this](WPARAM vk) { return key(vk, GetKeyState(VK_SHIFT) < 0); };
    apply_backdrop();
}

PhotoTool::~PhotoTool() {
    if (source_.stop_load && loading_) source_.stop_load();
    if (asking_) {
        // The file window is ours and open on its own thread: cancel it, and answer what it
        // sends us meanwhile, or it would wait for us while we wait for it.
        const ULONGLONG until = GetTickCount64() + 3000;
        while (GetTickCount64() < until) {
            if (const DWORD thread = asking_->thread)
                EnumThreadWindows(thread, [](HWND w, LPARAM) -> BOOL {
                    if (!IsWindowVisible(w) || !IsWindowEnabled(w)) return TRUE;
                    // "Replace this file?" lies over the file window and has no Cancel: No, and the
                    // file window's Cancel on a later turn.
                    const HWND under = GetWindow(w, GW_OWNER);
                    const bool question = under && GetWindowThreadProcessId(under, nullptr) == GetWindowThreadProcessId(w, nullptr);
                    if (question) PostMessageW(w, TDM_CLICK_BUTTON, IDNO, 0);
                    else PostMessageW(w, WM_COMMAND, IDCANCEL, 0);
                    return TRUE;
                }, 0);
            if (MsgWaitForMultipleObjects(1, &asking_->over, FALSE, 100, QS_SENDMESSAGE) == WAIT_OBJECT_0) break;
            MSG m;
            PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | (QS_SENDMESSAGE << 16));
        }
    }
    soft_job_.reset();
    worker_.reset();
    surface_.reset();
}

void PhotoTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void PhotoTool::say(std::string text) {
    status_ = std::move(text);
    emit(Status);
}

void PhotoTool::start() {
    if (!surface_) return emit(~0u);
    show_source();
    load_moves();
    emit(~0u);
}

void PhotoTool::poll() {
    if (!surface_ || busy_ == Busy::Shooting) return;
    unsigned bent = bent_;
    surface_->in_view([&] { bent = castlemist::render::hand_pose_version(); }, false);
    if (std::exchange(bent_, bent) != bent || playing()) emit(Pose);
    // A picture that is taken already is saved first.
    if (busy_ == Busy::No && source_.gone && source_.gone()) {
        if (on_leave) on_leave();
        return;
    }
    const uint64_t now = source_.version ? source_.version() : 0;
    if (now == 0 || now == seen_) return;
    const auto before = shown_;
    show_source();
    if (shown_ != before) load_moves();
}

// The source's camera, and the place Reset view goes back to; again when it shows another race.
void PhotoTool::take_camera() {
    if (!source_.character) return;
    const CharacterView now = source_.character();
    const auto& had = surface_->character_view();
    if (had && had->race() == now.race()) return;
    surface_->set_character_view(std::make_shared<CharacterView>(now));
    if (now.on()) surface_->camera_changed();
}

void PhotoTool::show_source() {
    seen_ = source_.version ? source_.version() : 0;
    if (seen_ == 0 || !source_.look) return;
    const PhotoSource::Look now = source_.look();
    const ModelSurface::Snapshot& s = now.view;
    if (!s.model) return;
    const bool first = !surface_->has_model(), edited = now.edits != edits_;
    const auto edits = std::exchange(edits_, now.edits);
    if (!now.name.empty()) source_.name = now.name;
    surface_->set_in_combat(s.in_combat);
    if (first) {
        if (s.camera.portrait.on) width_ = height_ = 2048;   // the game's portraits are square
        surface_->show(s);
        light_ = source_light_ = surface_->light();
        source_studio_ = s.studio;
        fill_poses();
    } else if (now.subject != subject_) {
        // The light, the background, the size and how it is drawn are the user's by now.
        ModelSurface::Snapshot next = s;
        next.mode = surface_->mode();
        next.light = light_;
        next.studio.reset();
        const auto studio = surface_->studio_light();
        surface_->show(next);
        surface_->set_studio_light(studio);
        fill_poses();
    } else if (s.model != shown_ || now.edits.upload != edits.upload) {
        const Held pose = held();
        surface_->set_model(s.model, true);
        take_camera();
        surface_->update_vertices(s.moved);
        if (s.look) surface_->set_look(*s.look);
        fill_poses();
        hold(pose);
    } else {
        if (edited && now.edits.materials != edits.materials) surface_->refresh_materials();
        if (edited && now.edits.clips != edits.clips) {
            const Held pose = held();
            surface_->set_clips(*s.model);
            fill_poses();
            hold(pose);
        }
        if (!edited || now.edits.vertices != edits.vertices) surface_->update_vertices(s.moved);
        if (s.look) surface_->set_look(*s.look);
        if (edited) emit(Poses | Pose | Look);
        return;
    }
    shown_ = s.model;
    subject_ = now.subject;
    emit(Name | Poses | Pose | Light | Look);
}

void PhotoTool::load_moves() {
    if (!source_.load) return;
    if (loading_ && source_.stop_load) source_.stop_load();
    loading_ = true;
    const unsigned mine = ++load_;
    emit(Poses);
    source_.load([this, mine, life = std::weak_ptr<int>(life_)](std::shared_ptr<const ModelPreview> model, const std::string& error) {
        if (life.expired() || mine != load_) return;
        loaded(std::move(model), error);
    });
}

void PhotoTool::loaded(std::shared_ptr<const ModelPreview> model, const std::string& error) {
    loading_ = false;
    if (!model) {
        say((surface_->has_model() ? "The poses could not be loaded: " : "There is nothing to show: ") + error);
        return emit(Poses);
    }
    if (busy_ == Busy::Shooting) {   // new clips would change the picture half way
        surface_->drop_photo();
        save_waits_ = false;
        busy_ = Busy::No;
        say("The poses came in while the picture was taken. Click Save picture again.");
    }
    const Held pose = held();
    if (!surface_->has_model()) {
        surface_->set_model(model);
        surface_->set_mode(ModelSurface::Mode::Shader);
        light_ = source_light_ = surface_->light();
    } else if (model != shown_) {
        surface_->set_clips(*model);
    }
    fill_poses();
    hold(pose);
    emit(Poses | Pose | Light | Look);
}

// ---- the pose ---------------------------------------------------------------------------

void PhotoTool::fill_poses() {
    clip_names_.clear();
    clip_seconds_.clear();
    for (int i = 0; i < surface_->clip_count(); ++i) {
        clip_names_.push_back(surface_->clip_name(i));
        clip_seconds_.push_back(surface_->clip_duration(i));
    }
    poses_ = photo_poses(clip_names_, clip_seconds_, filter_);
}

void PhotoTool::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    poses_ = photo_poses(clip_names_, clip_seconds_, filter_);
    emit(Poses | Pose);
}

PhotoTool::Held PhotoTool::held() const {
    Held h;
    h.by_hand = surface_->snapshot().by_hand;
    const int clip = surface_->clip();
    if (clip < 0 || static_cast<size_t>(clip) >= clip_names_.size()) return h;
    h.clip = clip_names_[static_cast<size_t>(clip)];
    h.time = surface_->clip_time();
    h.playing = surface_->playing();
    return h;
}

void PhotoTool::hold(const Held& pose) {
    const auto at = pose.clip.empty() ? clip_names_.end() : std::find(clip_names_.begin(), clip_names_.end(), pose.clip);
    if (at == clip_names_.end()) {
        surface_->pose_clip(-1, 0);
    } else {
        surface_->pose_clip(static_cast<int>(at - clip_names_.begin()), pose.time);
        if (pose.playing) surface_->set_playing(true);
    }
    if (pose.by_hand) surface_->in_view([&] { castlemist::render::show_hand_pose(*pose.by_hand); }, true);
}

bool PhotoTool::by_hand() const {
    bool on = false;
    if (surface_) surface_->in_view([&] { on = castlemist::render::hand_pose() != nullptr; }, false);
    return on;
}

bool PhotoTool::pose_ok() const {
    bool ok = false;
    if (surface_) surface_->in_view([&] { ok = castlemist::render::can_pose_by_hand(); }, false);
    return ok;
}

PoseView PhotoTool::pose_view() {
    PoseView v;
    v.run = [this, life = std::weak_ptr<int>(life_)](const std::function<void()>& what, bool edits) {
        return !life.expired() && surface_ && surface_->in_view(what, edits);
    };
    v.name = [this, life = std::weak_ptr<int>(life_)] { return life.expired() ? std::string() : source_.name; };
    return v;
}

int PhotoTool::pose_row() const {
    if (by_hand()) return -1;
    const int clip = surface_ ? surface_->clip() : -1;
    for (size_t i = 0; i < poses_.size(); ++i)
        if (poses_[i].clip == clip) return static_cast<int>(i);
    return -1;
}

void PhotoTool::pick_pose(int row) {
    if (!surface_ || busy_ == Busy::Shooting || row < 0 || static_cast<size_t>(row) >= poses_.size()) return;
    surface_->play_clip(poses_[static_cast<size_t>(row)].clip);
    emit(Pose);
}

std::string PhotoTool::pose_name() const {
    if (by_hand()) return "Your own pose";
    if (!has_clip()) return "Rest pose";
    const std::string& raw = clip_names_[static_cast<size_t>(surface_->clip())];
    const std::string label = castlemist::ripper::emote_label(raw);
    return label.empty() ? castlemist::ripper::clean_clip_name(raw) : label;
}

bool PhotoTool::has_clip() const {
    if (!surface_) return false;
    const int clip = surface_->clip();
    return clip >= 0 && static_cast<size_t>(clip) < clip_names_.size();
}

bool PhotoTool::playing() const { return has_clip() && surface_->playing(); }

void PhotoTool::toggle_playing() {
    if (!has_clip() || busy_ == Busy::Shooting) return;
    surface_->set_playing(!surface_->playing());
    emit(Pose);
}

int PhotoTool::frame_count() const {
    return has_clip() ? preview::frame_count(clip_seconds_[static_cast<size_t>(surface_->clip())]) : 1;
}

int PhotoTool::frame() const {
    return has_clip() ? preview::frame_at(surface_->clip_time(), clip_seconds_[static_cast<size_t>(surface_->clip())]) : 0;
}

void PhotoTool::set_frame(int frame) {
    if (!has_clip() || busy_ == Busy::Shooting) return;
    surface_->pose_clip(surface_->clip(), preview::frame_time(frame, clip_seconds_[static_cast<size_t>(surface_->clip())]));
    emit(Pose);
}

// ---- the camera -------------------------------------------------------------------------

void PhotoTool::turn(float yaw_degrees, float pitch_degrees) {
    if (surface_) surface_->turn(yaw_degrees * kDegree, pitch_degrees * kDegree);
}
void PhotoTool::zoom(float factor) {
    if (surface_) surface_->zoom(factor);
}
void PhotoTool::move(float right, float up) {
    if (surface_) surface_->move(right, up);
}
void PhotoTool::reset_view() {
    if (surface_) surface_->reset_view();
}

bool PhotoTool::key(WPARAM vk, bool shift) {
    const float x = vk == VK_LEFT ? -1.0f : vk == VK_RIGHT ? 1.0f : 0.0f, y = vk == VK_UP ? 1.0f : vk == VK_DOWN ? -1.0f : 0.0f;
    if (x != 0 || y != 0) {
        if (shift) move(0.03f * x, 0.03f * y);
        else turn(5.0f * x, -5.0f * y);
        return true;
    }
    switch (vk) {
    case VK_ADD:
    case VK_OEM_PLUS: zoom(0.9f); return true;
    case VK_SUBTRACT:
    case VK_OEM_MINUS: zoom(1.0f / 0.9f); return true;
    case VK_HOME: reset_view(); return true;
    case VK_ESCAPE:
        if (on_leave) on_leave();
        return true;
    default: return false;
    }
}

// ---- background, light, look ------------------------------------------------------------

void PhotoTool::apply_backdrop() {
    using Backdrop = castlemist::render::Backdrop;
    Backdrop b;
    b.kind = background_ == Backing::Clear      ? Backdrop::Kind::Checker
             : background_ == Backing::Gradient ? Backdrop::Kind::Gradient
                                                : Backdrop::Kind::Flat;
    for (int i = 0; i < 3; ++i) {
        const int shift = 16 - 8 * i;
        b.top[i] = static_cast<float>((colours_[0] >> shift) & 255) / 255.0f;
        b.bottom[i] = static_cast<float>((colours_[1] >> shift) & 255) / 255.0f;
    }
    if (surface_) surface_->set_backdrop(b);
}

void PhotoTool::set_background(Backing kind) {
    if (busy_ == Busy::Shooting) return;
    background_ = kind;
    apply_backdrop();
    emit(Background);
}

void PhotoTool::set_colour(int which, uint32_t rgb) {
    if (busy_ == Busy::Shooting) return;
    colours_[which ? 1 : 0] = rgb & 0xffffff;
    apply_backdrop();
    emit(Background);
}

void PhotoTool::set_light(const preview::Light& light) {
    if (!surface_ || busy_ == Busy::Shooting) return;
    surface_->set_light(light);
    light_ = surface_->light();
    light_preset_ = -1;
    emit(Light);
}

void PhotoTool::pick_light(int preset) {
    if (!surface_ || preset < 0 || static_cast<size_t>(preset) >= photo_lights().size() || busy_ == Busy::Shooting) return;
    set_light(preset == 0 ? source_light_ : photo_lights()[static_cast<size_t>(preset)].light);
    if (preset == 0 && source_studio_) surface_->set_studio_light(*source_studio_);
    light_preset_ = preset;
    emit(Light);
}

bool PhotoTool::in_game_look_available() const { return surface_ && surface_->shader_available(); }
bool PhotoTool::in_game_look() const { return surface_ && surface_->mode() == ModelSurface::Mode::Shader; }

void PhotoTool::set_in_game_look(bool on) {
    if (!surface_ || busy_ == Busy::Shooting) return;
    surface_->set_mode(on ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
    emit(Look);
}

bool PhotoTool::at_camera_available() const { return surface_ && surface_->can_look_at_camera(); }
bool PhotoTool::at_camera() const { return at_camera_available() && surface_->looks_at_camera(); }

void PhotoTool::set_at_camera(bool on) {
    if (!at_camera_available() || busy_ == Busy::Shooting) return;
    surface_->set_look_at_camera(on);
    emit(Look);
}

// ---- the picture ------------------------------------------------------------------------

int PhotoTool::size_row() const {
    const auto& sizes = photo_sizes();
    for (size_t i = 0; i < sizes.size(); ++i)
        if (sizes[i].width == width_ && sizes[i].height == height_) return static_cast<int>(i);
    return -1;
}

void PhotoTool::set_size(int width, int height) {
    if (busy_ == Busy::Shooting) return;
    width_ = std::clamp(width, 16, castlemist::render::PhotoShot::kMaxSide);
    height_ = std::clamp(height, 16, castlemist::render::PhotoShot::kMaxSide);
    emit(Size);
}

RECT PhotoTool::frame_in(const RECT& host) const {
    const LONG w = std::max<LONG>(1, host.right - host.left), h = std::max<LONG>(1, host.bottom - host.top);
    const double scale = std::min(double(w) / width_, double(h) / height_);
    const LONG fw = std::max<LONG>(1, std::lround(width_ * scale)), fh = std::max<LONG>(1, std::lround(height_ * scale));
    RECT r;
    r.left = host.left + (w - fw) / 2;
    r.top = host.top + (h - fh) / 2;
    r.right = r.left + fw;
    r.bottom = r.top + fh;
    return r;
}

void PhotoTool::save() {
    if (busy_ != Busy::No) return;
    if (!surface_) return say("The 3D view could not be made.");
    clear_shot_ = background_ == Backing::Clear;
    if (soft_on_ && surface_->can_soft_light()) {   // of this moment, with the light there is by now
        if (playing()) surface_->set_playing(false);
        soft_tick();
        busy_ = Busy::Shooting;
        save_waits_ = true;
        emit(Pose);
        say("Working out the light for the picture...");
        worker_->set_timer(kShootTimer, 1);
        return;
    }
    std::string error;
    if (!begin_shot(error)) return say(error);
    busy_ = Busy::Shooting;
    say("Taking the picture...");
    worker_->set_timer(kShootTimer, 1);
}

void PhotoTool::set_soft(bool on) {
    if (!surface_ || on == soft_on_ || busy_ == Busy::Shooting) return;
    soft_on_ = on;
    soft_restart();
    if (on) worker_->set_timer(kSoftTimer, 1);
    else soft_state(SoftState::Off);
}

// One frame a turn, so the window answers in between.
void PhotoTool::shoot() {
    if (busy_ != Busy::Shooting) return;
    std::string error;
    if (save_waits_) {
        if (soft_state_ == SoftState::Failed) {
            busy_ = Busy::No;
            save_waits_ = false;
            return say(soft_error_);
        }
        if (soft_progress() >= 0 || soft_state_ == SoftState::Done) emit(Status);
        if (!soft_enough()) return worker_->set_timer(kShootTimer, 30);
        save_waits_ = false;
        if (!begin_shot(error)) {
            busy_ = Busy::No;
            return say(error);
        }
        say("Taking the picture...");
    }
    if (!surface_->step_photo(error)) {
        busy_ = Busy::No;
        return say(error);
    }
    if (!surface_->photo_done()) {
        worker_->set_timer(kShootTimer, 1);
        return emit(Status);
    }
    if (soft_shot_) return ask_and_write(soft_picture());
    ask_and_write([taken = std::make_shared<castlemist::render::PhotoSums>(surface_->take_photo())] { return std::move(*taken); });
}

void PhotoTool::ask_and_write(std::function<castlemist::render::PhotoSums()> make) {
    busy_ = Busy::Asking;
    say("Pick where the picture goes.");
    asking_ = std::make_shared<Asking>();
    const std::wstring file = file_safe_name(utf8_to_wide(source_.name.empty() ? "Model" : source_.name)) + L" photo.png";
    const bool clear = clear_shot_;
    worker_->run([this, clear, file, owner = top_, asking = asking_, make = std::move(make)]() -> ToolWorker::Done {
        asking->thread = GetCurrentThreadId();
        auto picture = std::make_shared<castlemist::render::PhotoPixels>();
        try {
            *picture = castlemist::render::resolve_photo(make());
        } catch (const std::bad_alloc&) {   // the picture stays empty and save_photo says why
        }
        std::optional<std::wstring> path = ask ? ask(owner, file) : std::nullopt;
        SetEvent(asking->over);
        return [this, clear, picture, path = std::move(path)] {
            asking_.reset();
            if (!path) {
                busy_ = Busy::No;
                return say("The picture was not saved.");
            }
            std::filesystem::path to(*path);
            if (lower(wide_to_utf8(to.extension().wstring())) != ".png") {
                to += L".png";   // the file window asked about the name as typed, not about this one
                std::error_code ec;
                if (std::filesystem::exists(to, ec)) {
                    busy_ = Busy::No;
                    return say("The picture was not saved. There is a " + wide_to_utf8(to.filename().wstring()) + " already.");
                }
            }
            busy_ = Busy::Saving;
            say("Saving the picture...");
            worker_->run([this, clear, picture, to = to.wstring()]() -> ToolWorker::Done {
                const std::string error = save_photo(*picture, clear, to);
                return [this, error, to, w = picture->width, h = picture->height] {
                    busy_ = Busy::No;
                    if (!error.empty()) return say(error);
                    say("Saved " + wide_to_utf8(std::filesystem::path(to).filename().wstring()) + " (" + std::to_string(w) + " x " + std::to_string(h) + ")");
                };
            });
        };
    });
}

} // namespace castlemist::ui::shell
