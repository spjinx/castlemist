/// @file
/// @brief PathFigure (castlemist/ripper/path_figure.h).

#include "castlemist/ripper/path_figure.h"

#include "castlemist/extract/rider_scene.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <cmath>

namespace castlemist::ripper {

namespace cm = castlemist::model;
namespace cw = castlemist::world;
using cw::PathDoing;

namespace {

constexpr float kDegrees = 57.29578f;
constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
constexpr float kTiltTime = 0.5f;    // the game's: seconds until 90 % of a tilt is there
constexpr float kBlend = 0.2f;       // ours

/// "ugmwalk   f" as "ugmwalkf".
std::string bare(uint64_t token) {
    std::string out;
    for (const char c : cm::labelName64(token & kName))
        if (c != ' ') out += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return out;
}

/// How well a clip's name fits @p move, 0 the best, -1 not at all. A usual name has the letter of the weapon before it.
int fits(const std::string& name, const std::string& move) {
    const std::string usual = name.size() > 3 ? name.substr(1) : std::string();
    if (usual == "gm" + move || usual == "gm" + move + "f") return name[0] == 'u' ? 0 : 1;
    if (name == move) return 2;
    return name.find(move) != std::string::npos && name.find("mount") == std::string::npos ? 3 + static_cast<int>(name.size()) : -1;
}

int best(const std::vector<uint64_t>& tokens, const char* move) {
    int at = -1, rank = 0;
    for (size_t i = 0; i < tokens.size(); ++i) {
        const int r = fits(bare(tokens[i]), move);
        if (r >= 0 && (at < 0 || r < rank)) at = static_cast<int>(i), rank = r;
    }
    return at;
}

}  // namespace

std::string path_state(const cm::AnimMachine& machine, const GaitLimits& gaits, const cw::PathNow& now) {
    const auto has = [&](const char* n) { return find_state(machine, n) != nullptr; };
    const bool goes = now.speed > 1.0f;
    switch (now.doing) {
    case PathDoing::Goes: return gait_state(now.speed, MoveDir::Forward, gaits);
    case PathDoing::Turns: {
        const char* turn = now.turn > 0 ? "Ground Turn Left" : "Ground Turn Right";
        return has(turn) ? turn : "Ground Idle";
    }
    case PathDoing::Falls:
        // One that has no fall goes on as it did.
        if (goes && has("Air Fall Forward")) return "Air Fall Forward";
        return has("Air Fall") ? "Air Fall" : goes ? gait_state(now.speed, MoveDir::Forward, gaits) : "Ground Idle";
    case PathDoing::Swims: return "Water Surface Swim Forward";
    case PathDoing::Floats: return "Water Surface Idle";
    default: return "Ground Idle";
    }
}

NamedMoves named_moves(const std::vector<uint64_t>& tokens) { return {best(tokens, "idle"), best(tokens, "walk"), best(tokens, "run")}; }

MoveModel named_move_model(const ModelPreview& model) {
    MoveModel out;
    std::vector<uint64_t> tokens;
    for (size_t i = 0; i < model.animClips.size(); ++i) tokens.push_back(castlemist::extract::clip_name_token(model, i));
    const NamedMoves named = named_moves(tokens);
    if (named.stand < 0 && !named.goes()) {
        out.error = "This model has no clip to stand, walk or run with.";
        return out;
    }
    auto machine = std::make_shared<cm::AnimMachine>();
    auto clips = std::make_shared<std::vector<castlemist::granny::Anim>>();
    auto parts = std::make_shared<std::vector<castlemist::extract::ClipVisTracks>>();
    const auto state = [&](const char* name, int clip) {
        if (clip < 0) return;
        const size_t at = static_cast<size_t>(clip);
        cm::AnimMachineAction play;
        play.kind = cm::AnimMachineAction::PlayAnimation;
        play.sequence = tokens[at] & kName;
        play.blendInTime = play.blendOutTime = kBlend;
        cm::AnimMachineState s;
        s.name = name;
        s.actions.push_back(play);
        machine->states.push_back(std::move(s));
        MoveClip c;
        c.token = tokens[at];
        c.name = bare(tokens[at]);
        c.duration = model.animClips[at].duration;
        if (at < model.animClipMoveSpeed.size()) c.speed = model.animClipMoveSpeed[at];
        out.setup.clips.push_back(std::move(c));
        clips->push_back(model.animClips[at]);
        parts->push_back(at < model.animClipVis.size() ? model.animClipVis[at] : castlemist::extract::ClipVisTracks{});
    };
    state("Ground Idle", named.stand >= 0 ? named.stand : named.walk >= 0 ? named.walk : named.run);
    state("Ground Walk Forward", named.walk);
    state("Ground Run Forward", named.run);
    out.setup.machine = std::move(machine);
    out.clips = std::move(clips);
    out.clip_parts = std::move(parts);
    return out;
}

bool can_go(const MoveSetup& setup) {
    if (!setup.machine) return false;
    MoveRunner r(setup);
    const auto plays = [&](const char* state, float speed) {
        MoveDrive d;
        d.state = state;
        d.speed = speed;
        for (int i = 0; i < 40; ++i) r.drive(d, 1 / 20.0f);
        const auto& l = r.layers();
        const auto most = std::ranges::max_element(l, {}, [](const MoveLayer& one) { return one.additive ? 0.0f : one.weight; });
        return most == l.end() ? -1 : most->clip;
    };
    const int stands = plays("Ground Idle", 0);
    for (const char* state : {"Ground Walk Forward", "Ground Run Forward"})
        if (const int clip = plays(state, setup.gaits.run); clip >= 0 && (clip != stands || setup.clips.size() == 1)) return true;
    return false;
}

void PathFigure::step(const cw::PathNow& now, const cw::PathStep& came, float dt) {
    if (!runner_.setup().machine) return;
    MoveDrive d;
    d.state = path_state(*runner_.setup().machine, runner_.setup().gaits, now);
    d.landed = came.landed;
    if (came.landed) d.landing = landing_name(came.fell);
    d.speed = now.speed;
    d.turn = now.turn;
    d.grounded = now.grounded;

    // The ground's tilt against the way it looks; up is -z.
    const float a = now.heading / kDegrees, up = std::max(-now.normal[2], 0.1f);
    const float ahead = -(now.normal[0] * std::cos(a) + now.normal[1] * std::sin(a)) / up;
    const float left = -(now.normal[1] * std::cos(a) - now.normal[0] * std::sin(a)) / up;
    d.slope = std::atan(ahead) * kDegrees;
    const float pitch = std::clamp(d.slope, -ahead_, back_), roll = std::clamp(-std::atan(left) * kDegrees, -side_, side_);
    const float share = started_ ? 1 - std::pow(0.1f, dt / kTiltTime) : 1.0f;
    pitch_ += (pitch - pitch_) * share;
    roll_ += (roll - roll_) * share;
    started_ = true;
    runner_.drive(d, dt);
}

}  // namespace castlemist::ripper
