/// @file
/// @brief The "Move" panel's session and bridge (castlemist/ui/shell_move.h).

#include "castlemist/ui/shell_move.h"

#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ripper/blend_tree.h"
#include "castlemist/ui/shell_controls.h"

#include "detail/app_state.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>

namespace castlemist::ui::shell {

namespace rp = castlemist::ripper;
namespace ex = castlemist::extract;

// --------------------------------------------------------------- session --

struct MoveSession::Impl : std::enable_shared_from_this<MoveSession::Impl> {
    struct Job {
        uint64_t gen = 0;
        std::vector<uint32_t> files;
        uint32_t graph = 0;
        char stance = 0;
    };
    AnimSession::Env env;
    MoveState state;    // UI thread
    bool dead = false;  // UI thread
    std::atomic<uint64_t> gen{0};

    std::thread thread;
    std::mutex m;
    std::condition_variable cv;
    std::optional<Job> job;   // the newest one; an older one that waits is dropped
    bool stop = false;

    // The worker's own.
    std::unique_ptr<AnimSource> source;
    std::shared_ptr<const ex::AnimGraphView> graph;
    uint32_t graph_base = 0;
    std::shared_ptr<const rp::MoveLibrary> library;

    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock<std::mutex> lock(m);
                cv.wait(lock, [this] { return stop || job.has_value(); });
                if (stop) return;
                j = std::move(*job);
                job.reset();
            }
            auto model = std::make_shared<rp::MoveModel>();
            try {
                *model = load(j);
            } catch (const std::exception&) {
                *model = {};
                model->error = "This model's movement could not be read.";
            }
            if (gen.load() != j.gen || !env.post) continue;
            env.post([self = shared_from_this(), g = j.gen, model] {
                if (self->dead || self->gen.load() != g) return;
                self->state.busy = false;
                self->state.model = model;
                if (self->env.changed) self->env.changed();
            });
        }
    }

    rp::MoveModel load(const Job& j) {
        const auto stopped = [this, &j] { return gen.load() != j.gen; };
        rp::MoveModel none;
        const std::shared_ptr<const nlohmann::json> tpl = env.tpl ? env.tpl() : nullptr;
        if (!source && env.open) source = env.open();
        if (!tpl || !source) {
            none.error = "The archive could not be read.";
            return none;
        }
        if (j.graph && (!graph || graph_base != j.graph)) {
            graph = std::make_shared<const ex::AnimGraphView>(ex::read_anim_graph(source->read_base(j.graph), *tpl));
            graph_base = j.graph;
        }
        if (!j.graph || !graph || !graph->ok) {
            none.error = "This archive has no movement list.";
            return none;
        }
        const ex::AnimReadFile read = [this](uint32_t file) { return source->read_file(file); };
        const auto trees = [&] {
            if (!library) library = rp::read_move_library(read, stopped);
            return library;
        };
        uint32_t file = j.files.empty() ? 0 : j.files.front();
        for (const uint32_t f : j.files)
            if (rp::machine_of_model(*graph, f, 0) >= 0) {
                file = f;
                break;
            }
        return rp::load_move_model(file, *graph, trees, *tpl, read, stopped, j.stance);
    }
};

MoveSession::MoveSession(AnimSession::Env env) : impl_(std::make_shared<Impl>()) { impl_->env = std::move(env); }

MoveSession::~MoveSession() {
    impl_->dead = true;
    ++impl_->gen;
    {
        std::lock_guard<std::mutex> lock(impl_->m);
        impl_->stop = true;
    }
    impl_->cv.notify_all();
    if (impl_->thread.joinable()) impl_->thread.join();
}

const MoveState& MoveSession::state() const { return impl_->state; }

void MoveSession::open(std::vector<uint32_t> files, uint32_t graph_base, char stance) {
    Impl& i = *impl_;
    i.state = {};
    i.state.busy = true;
    const uint64_t g = ++i.gen;
    {
        std::lock_guard<std::mutex> lock(i.m);
        i.job = Impl::Job{g, std::move(files), graph_base, stance};
        if (!i.thread.joinable()) i.thread = std::thread([p = &i] { p->run(); });
    }
    i.cv.notify_one();
}

void MoveSession::close() {
    ++impl_->gen;
    impl_->state = {};
    std::lock_guard<std::mutex> lock(impl_->m);
    impl_->job.reset();
}

// ----------------------------------------------------------------- words --

std::string move_clip_label(const std::string& name) {
    std::string out;
    for (const char c : name)
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

std::string move_transition_label(const rp::MoveStatus& s) {
    if (s.transition.empty()) return "No change clip: one blends into the other.";
    std::string out = s.transition;
    if (!s.transitionName.empty()) out += ", \"" + s.transitionName + "\"";
    return out + (s.changing ? " (plays now)" : " (done)");
}

std::string move_blend_label(const rp::MoveStatus& s) {
    if (s.blendIn < 0.005f && s.blendOut < 0.005f) return "Changes at once, without a blend.";
    char b[64];
    std::snprintf(b, sizeof b, "Blends in %.2f s, out %.2f s", s.blendIn, s.blendOut);
    return b;
}

std::string move_fall_label(float inches, const castlemist::model::AnimMachine* machine) {
    std::string name = rp::landing_name(inches);
    if (name == "Land Hard" && machine) {
        const bool hard = std::any_of(machine->states.begin(), machine->states.end(), [](const auto& s) {
            return std::any_of(s.transitions.begin(), s.transitions.end(), [](const auto& t) { return t.name == "Land Hard"; });
        });
        if (!hard) name = "Land";
    }
    return std::to_string(static_cast<int>(inches + 0.5f)) + " inches: " + (name.empty() ? "no landing" : name);
}

std::string move_about_label(const rp::MoveModel& model) {
    if (model.mount)
        return "Speeds, turning, jumps, falls and trees are the game's, with all masteries off. "
               "Likely, but not proven: a key to the side turns the mount that way.";
    std::string limits;
    if (!model.player)
        limits = model.own_gaits ? "The speed limits are worked out from this model's own walk and run. "
                                 : "This model's clips hold no speed, so the speed limits are the player's. ";
    return limits + "States, blends, speeds, jumps and falls are the game's.";
}

float move_top_speed(const rp::GaitLimits& limits) { return std::max(limits.sprint, limits.run) * 1.45f; }

std::string pad_place_label(const rp::MovePlace& p) {
    if (p.speed() <= 0.0f) return "Standing";
    std::string s = p.state.rfind("Ground ", 0) == 0 ? p.state.substr(7) : p.state;
    std::transform(s.begin() + 1, s.end(), s.begin() + 1, [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (const size_t gap = s.find(' '); gap != std::string::npos) s.insert(gap, ",");
    return s;
}

std::string pad_clip_label(const rp::MovePlace& p, const std::string& clip) {
    const int turn = static_cast<int>(std::lround(std::fabs(p.yaw)));
    std::string s = move_clip_label(clip);
    if (turn) s += ", turned " + std::to_string(turn) + "\xC2\xB0" + (turn == 180 ? "" : p.yaw > 0.0f ? " left" : " right");
    return s;
}

std::string pad_speed_label(float right, float ahead) {
    static constexpr const char* kWays[] = {"forward", "forward right", "right", "backward right",
                                            "backward", "backward left", "left", "forward left"};
    const float speed = std::hypot(right, ahead);
    if (speed < 0.05f) return "Standing";
    const long way = std::lround(std::atan2(right, ahead) / 0.78539816f);
    char b[64];
    std::snprintf(b, sizeof b, "%.1f m/s, %s", speed, kWays[(way + 8) % 8]);
    return b;
}

std::string stance_choice(char stance) {
    switch (stance) {   // by the game's table of letters (char_poses.h)
    case 'b': return "Bow";
    case 'c': return "Scepter";
    case 'l': return "Spear";
    case 'p': return "Polearm";
    case 'q': return "Bundle";
    case 'r': return "Rifle";
    case 't': return "Pistol";
    default: return rp::stance_label(stance);
    }
}

std::string pad_about_label() {
    return "This is how the movement tree of the Unity export mixes the clips. "
           "The game does not mix them: it plays one and changes to the next.";
}

std::vector<std::string> pad_notes(const rp::GroundTree& tree) {
    std::vector<std::string> out;
    const auto none = [&tree](bool by_feet) {
        return std::any_of(tree.places.begin(), tree.places.end(),
                           [&](const rp::MovePlace& p) { return p.speed() > 0.0f && !p.ownSpeed && p.byFeet == by_feet; });
    };
    if (none(true)) out.push_back("Some clips hold no speed. Theirs is measured from the feet here. The export puts them at 5 m/s.");
    if (none(false)) out.push_back("Some clips hold no speed, and their feet do not show it. They are at 5 m/s, as in the export.");
    if (std::any_of(tree.places.begin(), tree.places.end(), [](const rp::MovePlace& p) { return p.from == rp::ClipFrom::Guess; }))
        out.push_back("Some clips are borrowed from another stance. That is our pick, not the game's.");
    return out;
}

// ---------------------------------------------------------------- bridge --

std::vector<castlemist::granny::MixLayer> mix_layers(const std::vector<rp::MoveLayer>& play) {
    std::vector<castlemist::granny::MixLayer> layers;
    for (const rp::MoveLayer& l : play) layers.push_back({l.clip, l.time, l.weight, l.additive, l.yaw * 0.01745329f});
    return layers;
}

namespace {

/// One pose for both 3D views, and the ground under it.
bool show_mix(const std::vector<rp::MoveLayer>& play, float yaw, float pitch, float roll, float ahead, float aside) {
    constexpr float kRadians = 0.01745329f;
    const std::vector<castlemist::granny::MixLayer> layers = mix_layers(play);
    castlemist::render::set_pose_mix(layers, yaw * kRadians, pitch * kRadians, roll * kRadians);
    castlemist::gw2bgfxview::set_pose_mix(layers, yaw * kRadians, pitch * kRadians, roll * kRadians);
    // The models look along -y with their left at +x; the ground goes the other way.
    castlemist::render::set_ground_offset(-aside, ahead);
    castlemist::gw2bgfxview::set_ground_offset(-aside, ahead);
    if (g_app && g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app && g_app->bgfx_view_active && g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
    return castlemist::render::pose_mixing();
}

}  // namespace

void move_begin(const rp::MoveModel& model) {
    if (!g_app || !model.clips) return;
    if (control_state(Control::AnimPlay).checked) control_click(Control::AnimPlay);
    control_set(Control::AnimClip, 0, true);   // the rest pose: the mix lies over it
    castlemist::render::begin_pose_mix(model.clips, model.clip_parts);
    castlemist::gw2bgfxview::begin_pose_mix(model.clips, model.clip_parts);
}

bool move_pose(const rp::MoveRunner& runner, float ahead, float aside) {
    return show_mix(runner.layers(), runner.yaw(), runner.pitch(), runner.roll(), ahead, aside);
}

bool move_pose(const rp::MovePad& pad, float ahead, float aside) { return show_mix(pad.layers(), 0, 0, 0, ahead, aside); }

void move_end() {
    castlemist::render::end_pose_mix();
    castlemist::gw2bgfxview::end_pose_mix();
    castlemist::render::set_ground_offset(0.0f, 0.0f);
    castlemist::gw2bgfxview::set_ground_offset(0.0f, 0.0f);
    if (g_app && g_app->hwnd_model) InvalidateRect(g_app->hwnd_model, nullptr, FALSE);
    if (g_app && g_app->bgfx_view_active && g_app->hwnd_model_bgfx) InvalidateRect(g_app->hwnd_model_bgfx, nullptr, FALSE);
}

}  // namespace castlemist::ui::shell
