/// @file
/// @brief The pose maker's controller (castlemist/ui/shell_pose.h).

#include "castlemist/ui/shell_pose.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

#include "castlemist/character/key_store.h"
#include "castlemist/exportgltf/vrchat_export.h"
#include "castlemist/extract/pose_file.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ui/shell_controls.h"
#include "castlemist/ui/shell_photo.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"

namespace castlemist::ui::shell {
namespace {

namespace fs = std::filesystem;
namespace r = castlemist::render;
namespace gv = castlemist::gw2bgfxview;
namespace ex = castlemist::extract;

constexpr uintmax_t kBiggest = 1u << 20;   // a pose is a few kilobytes
constexpr size_t kLongestName = 60;

std::string trimmed(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::optional<ex::PoseFile> read_file(const fs::path& file) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(file, ec);
    if (ec || size > kBiggest) return std::nullopt;
    std::ifstream in(file, std::ios::binary);
    const std::string text(std::istreambuf_iterator<char>(in), {});
    return in.bad() ? std::nullopt : ex::read_pose(text);
}

} // namespace

// ---- the model viewer -------------------------------------------------------------------

bool viewer_pose_ok() { return viewer_photo_ok() && r::can_pose_by_hand(); }

void carry_pose_to_game_view() {
    if (!gv::has_model()) return;
    const ex::PoseEditor* mine = r::hand_pose();
    gv::set_hand_pose(mine ? mine->world() : ex::RigPose{});
}

PoseView viewer_pose() {
    PoseView v;
    v.run = [](const std::function<void()>& what, bool edits) {
        if (!viewer_photo_ok()) return false;
        what();
        if (edits) {
            if (g_app->hwnd_anim_play) SendMessageW(g_app->hwnd_anim_play, BM_SETCHECK, r::is_playing() ? BST_CHECKED : BST_UNCHECKED, 0);
            if (r::hand_pose()) gv::set_playing(false);
            carry_pose_to_game_view();
            sync_anim_timer();
            for (const HWND h : {g_app->hwnd_model, g_app->hwnd_model_bgfx})
                if (h) InvalidateRect(h, nullptr, FALSE);
        }
        return true;
    };
    // Game 1:1 shows the pose but has no dots: the same materials in the other view have.
    v.prepare = [] {
        if (!g_app || !g_app->bgfx_view_active) return;
        control_click(control_state(Control::ModeShader).enabled ? Control::ModeShader : Control::ModeFull);
    };
    v.name = [] { return viewer_photo_ok() ? viewer_photo().name : std::string(); };
    return v;
}

fs::path poses_folder() { return castlemist::character::default_key_file().parent_path() / "poses"; }

// ---- the tool ---------------------------------------------------------------------------

PoseTool::PoseTool(PoseView view, fs::path folder) : view_(std::move(view)), folder_(std::move(folder)) {
    read_folder();
    view_.run([] {
        r::PoseDots dots = r::pose_dots();
        dots.on = true;
        r::set_pose_dots(dots);
    }, true);
    look();
}

PoseTool::~PoseTool() {
    view_.run([] {
        r::PoseDots dots = r::pose_dots();
        dots.on = false;
        r::set_pose_dots(dots);
    }, true);
}

void PoseTool::say(std::string text) {
    status_ = std::move(text);
    if (on_change) on_change();
}

void PoseTool::look() {
    State s;
    view_.run([&] {
        s.ok = r::can_pose_by_hand();
        s.can_bring_back = r::can_bring_back_hand_pose();
        s.dots = r::pose_dots();
        if (!s.dots.on) {   // another model came: the view is new, the panel is not
            s.dots.on = true;
            r::set_pose_dots(s.dots);
        }
        const Editor* pose = r::hand_pose();
        if (!pose) return;
        s.posing = true;
        s.can_undo = pose->can_undo();
        s.can_redo = pose->can_redo();
        s.changed = pose->changed();
        s.limits = pose->limits();
        s.feet_stay = pose->feet_stay();
        for (const ex::PoseJoint& j : pose->rig().joints) {
            if (!j.handle) continue;
            s.sides |= j.partner >= 0;
            s.fingers |= j.part == ex::PosePart::Hands && j.finger >= 0;
            s.more |= j.part == ex::PosePart::More;
            s.feet |= j.role == ex::PoseRole::Ankle;
        }
        const int joint = r::picked_joint();
        if (joint < 0) return;
        s.joint = pose->rig().joints[static_cast<size_t>(joint)].label;
        const ex::PoseTurn t = pose->turn(joint);
        const float now[3] = {t.bend, t.side, t.turn};
        for (int i = 0; i < 3; ++i) {
            float low, high;
            pose->range(joint, i, low, high);
            Slider& slider = s.sliders[static_cast<size_t>(i)];
            slider.on = high - low > 1;
            slider.low = static_cast<int>(std::ceil(low));
            slider.high = static_cast<int>(std::floor(high));
            slider.value = std::clamp(static_cast<int>(std::lround(now[i])), slider.low, std::max(slider.low, slider.high));
        }
    }, false);
    if (s == state_) return;
    state_ = std::move(s);
    if (on_change) on_change();
}

/// std::filesystem has whole seconds here, too few to notice two files put there one after the other.
static unsigned long long changed_at(const fs::path& folder) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(folder.c_str(), GetFileExInfoStandard, &d)) return 0;
    return static_cast<unsigned long long>(d.ftLastWriteTime.dwHighDateTime) << 32 | d.ftLastWriteTime.dwLowDateTime;
}

void PoseTool::poll() {
    look();
    if (++polls_ % 10 == 0) {   // a file put there or taken away by hand
        if (changed_at(folder_) != read_at_) {
            read_folder();
            if (on_change) on_change();
        }
    }
}

void PoseTool::start() {
    if (state_.posing) return;
    if (view_.prepare) view_.prepare();
    bool ok = false;
    const bool ran = view_.run([&] { ok = r::begin_hand_pose(); }, true);
    if (!ran) return;
    look();
    say(ok ? "" : "This model has no bones to bend.");
}

void PoseTool::bring_back() {
    if (view_.prepare) view_.prepare();
    if (!view_.run([] { r::bring_back_hand_pose(); }, true)) return;
    look();
    say("");
}

void PoseTool::edit(const std::function<bool(Editor&)>& change, const char* unchanged) {
    bool done = false, had = false;
    const bool ran = view_.run([&] {
        Editor* pose = r::hand_pose();
        if (!pose) return;
        had = true;
        done = change(*pose);
        r::hand_pose_changed();
    }, true);
    if (!ran || !had) return;
    look();
    say(done || !unchanged ? "" : unchanged);
}

void PoseTool::undo() {
    edit([](Editor& p) { return p.undo(); });
}
void PoseTool::redo() {
    edit([](Editor& p) { return p.redo(); });
}

void PoseTool::set_slider(int axis, int degrees) {
    if (axis < 0 || axis > 2) return;
    edit([&](Editor& p) {
        const int joint = r::picked_joint();
        if (joint < 0) return false;
        // One pull of a slider is one step, and so is a row of arrow keys on it.
        const std::string& name = p.rig().joints[static_cast<size_t>(joint)].name;
        if (slid_axis_ != axis || slid_joint_ != name || slid_version_ != r::hand_pose_version()) p.begin_step();
        slid_axis_ = axis;
        slid_joint_ = name;
        slid_version_ = r::hand_pose_version() + 1;   // edit() counts this one
        ex::PoseTurn t = p.turn(joint);
        (axis == 0 ? t.bend : axis == 1 ? t.side : t.turn) = static_cast<float>(degrees);
        return p.set_turn(joint, t);
    });
}

void PoseTool::reset_joint() {
    edit([](Editor& p) {
        p.begin_step();
        return p.reset(r::picked_joint());
    });
}
void PoseTool::reset_all() {
    edit([](Editor& p) {
        p.begin_step();
        return p.reset_all();
    });
}

void PoseTool::mirror(Mirror how) {
    edit([how](Editor& p) {
        p.begin_step();
        return how == Mirror::Flip ? p.flip() : p.copy_side(how == Mirror::LeftToRight ? ex::PoseSide::Left : ex::PoseSide::Right);
    }, "Both sides are alike already.");
}

void PoseTool::set_limits(bool on) {
    edit([on](Editor& p) {
        p.set_limits(on);
        return true;
    });
}
void PoseTool::set_feet_stay(bool on) {
    edit([on](Editor& p) {
        p.set_feet_stay(on);
        return true;
    });
}

void PoseTool::set_dots(r::PoseDots dots) {
    dots.on = true;
    if (view_.run([&] { r::set_pose_dots(dots); }, true)) look();
}

void PoseTool::set_hand(Hands which, ex::HandShape shape) {
    edit([&](Editor& p) {
        p.begin_step();
        bool done = false;
        if (which != Hands::Right) done |= r::set_hand_shape(ex::PoseSide::Left, shape);
        if (which != Hands::Left) done |= r::set_hand_shape(ex::PoseSide::Right, shape);
        return done;
    }, "This model has no fingers to bend.");
}

// ---- the files --------------------------------------------------------------------------

void PoseTool::read_folder() {
    saved_.clear();
    read_at_ = changed_at(folder_);
    std::error_code ec;
    for (fs::directory_iterator it(folder_, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code skip;
        if (!it->is_regular_file(skip) || skip || it->path().extension() != L".txt") continue;
        const auto pose = read_file(it->path());
        if (!pose) continue;
        const std::string name = trimmed(pose->name);
        saved_.push_back({name.empty() ? wide_to_utf8(it->path().stem().wstring()) : name, pose->model, it->path()});
    }
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    std::sort(saved_.begin(), saved_.end(), [&](const Saved& a, const Saved& b) {
        const std::string x = lower(a.name), y = lower(b.name);
        return x != y ? x < y : a.file < b.file;
    });
}

PoseTool::Kept PoseTool::save(const std::string& typed, bool replace) {
    const std::string name = trimmed(typed);
    if (name.empty()) return say("Type a name for the pose first."), Kept::No;
    if (name.size() > kLongestName) return say("That name is too long."), Kept::No;
    std::string text;
    view_.run([&] {
        if (const Editor* pose = r::hand_pose()) text = ex::write_pose(ex::keep_pose(*pose, name, view_.name ? view_.name() : ""));
    }, false);
    if (text.empty()) return say("There is no pose of yours to save."), Kept::No;

    const fs::path file = folder_ / (utf8_to_wide(exportgltf::safe_file_name(name)) + L".txt");
    std::error_code ec;
    if (fs::exists(file, ec) && !replace) return say("There is a pose with that name already. Replace it?"), Kept::Ask;
    fs::create_directories(folder_, ec);
    // Beside it first, so that the old one stays whole until the new one is.
    fs::path part = file;
    part += L".part";
    bool ok = false;
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        out << text;
        out.close();
        ok = !out.fail();
    }
    if (ok) fs::rename(part, file, ec), ok = !ec;
    if (!ok) {
        fs::remove(part, ec);
        return say("The pose was not saved. Castlemist could not write to " + wide_to_utf8(folder_.wstring()) + "."), Kept::No;
    }
    read_folder();
    say("Saved \"" + name + "\".");
    return Kept::Yes;
}

void PoseTool::load(int row) {
    if (row < 0 || static_cast<size_t>(row) >= saved_.size()) return;
    const Saved one = saved_[static_cast<size_t>(row)];
    const auto file = read_file(one.file);
    if (!file) {
        read_folder();
        return say("That pose is not there any more, or it is damaged.");
    }
    if (!state_.posing) start();
    if (!state_.posing) return;
    int used = 0;
    bool same = false;
    edit([&](Editor& p) {
        same = file->body == ex::pose_body(p.rig());
        p.begin_step();
        used = ex::apply_pose(p, *file);
        return used > 0;
    });
    if (!used) return say("This model has none of the bones of \"" + one.name + "\".");
    say(same ? "\"" + one.name + "\" is on show."
             : "\"" + one.name + "\" was made on another body, so it may look a bit different here.");
}

} // namespace castlemist::ui::shell
