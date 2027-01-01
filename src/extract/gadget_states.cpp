/// @file
/// @brief The states of a gadget out of its model's clips (castlemist/extract/gadget_states.h).

#include "castlemist/extract/gadget_states.h"

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/native/granny_anim.hpp"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <set>

namespace castlemist::extract {
namespace {

// A clip name's number, in the top four bits: 1 to 3 tell variants apart, 4 is a start, 8 a loop and 12 an
// end. So "bone01" plays bone05, bone09, bone13. All 1,062 names in parts of the gadgets' models obey.
constexpr int kNumberShift = 60;
constexpr uint64_t kStart = 4, kLoop = 8, kEnd = 12;
uint64_t part_of(uint64_t token, uint64_t part) { return token + (part << kNumberShift); }
uint64_t name_of_part(uint64_t token) { return token & ~(uint64_t{12} << kNumberShift); }

struct Word {
    const char* name;
    const char* words;
    bool act;   ///< it happens once and stays
};
// The names the most gadgets have, in the order the list shows them. Only names that say what they are.
constexpr Word kWords[] = {
    {"close", "Closed", true},
    {"closed", "Closed", true},
    {"open", "Open", true},
    {"loot", "Looted", true},
    {"empty", "Empty", false},
    {"off", "Off", false},
    {"on", "On", false},
    {"disabled", "Disabled", false},
    {"enabled", "Enabled", false},
    {"base", "Base", false},
    {"half", "Half", false},
    {"full", "Full", false},
    {"grey", "Grey", false},
    {"white", "White", false},
    {"whiteflash", "White, flashing", false},
    {"blue", "Blue", false},
    {"blueflash", "Blue, flashing", false},
    {"red", "Red", false},
    {"redflash", "Red, flashing", false},
    {"green", "Green", false},
    {"greenflash", "Green, flashing", false},
    {"up", "Up", false},
    {"down", "Down", false},
    {"launch", "Launch", true},
    {"launchdamage", "Launch, damaged", true},
    {"reload", "Reload", true},
    {"reloaddamage", "Reload, damaged", true},
    {"hit", "Hit", true},
    {"hitdamage", "Hit, damaged", true},
    {"damage", "Damaged", false},
    {"disrupted", "Disrupted", false},
    {"broken", "Broken", false},
    {"destroy", "Destroyed", true},
    {"demolish", "Demolished", true},
    {"repair", "Repair", true},
    {"rebuild", "Rebuild", true},
    {"reset", "Reset", true},
};

size_t word_at(uint64_t token) {
    static const std::vector<uint64_t> tokens = [] {
        std::vector<uint64_t> t;
        for (const Word& w : kWords) t.push_back(castlemist::model::tokenizeBoneName(w.name));
        return t;
    }();
    return static_cast<size_t>(std::find(tokens.begin(), tokens.end(), token) - tokens.begin());
}

bool near(const float* a, const float* b, int n, float least) {
    for (int i = 0; i < n; ++i)
        if (!(std::fabs(a[i] - b[i]) <= least)) return false;
    return true;
}

bool same_pose(const castlemist::granny::Track& t, float from, float to) {
    float a[9] = {0, 0, 0}, b[9] = {0, 0, 0};
    castlemist::granny::sample(t.pos, from, a, 3);
    castlemist::granny::sample(t.pos, to, b, 3);
    if (!near(a, b, 3, 0.25f)) return false;                // game units: a quarter of an inch
    float p[4] = {0, 0, 0, 1}, q[4] = {0, 0, 0, 1};
    castlemist::granny::sample(t.ori, from, p, 4);
    castlemist::granny::sample(t.ori, to, q, 4);
    const float dot = p[0] * q[0] + p[1] * q[1] + p[2] * q[2] + p[3] * q[3];
    if (std::fabs(dot) < 0.9995f) return false;             // under four degrees
    const float one[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    std::copy(one, one + 9, a);
    std::copy(one, one + 9, b);
    castlemist::granny::sample(t.sca, from, a, 9);
    castlemist::granny::sample(t.sca, to, b, 9);
    return near(a, b, 9, 0.02f);
}

/// Whether clip @p clip looks the same at both times: bones, materials, what is shown and hidden.
bool same_look(const ModelPreview& model, size_t clip, float from, float to) {
    for (const auto& t : model.animClips[clip].tracks)
        if (!same_pose(t, from, to)) return false;
    if (clip < model.animClipUvs.size())
        for (const ModelUvAnimCPU& u : model.animClipUvs[clip]) {
            if (u.type != kUvAnimTypeU && u.type != kUvAnimTypeV) continue;   // not applied, so not seen
            float a[4], b[4];
            sample_clip_track(u.hasTrack, u.curve, u.initial, from, a);
            sample_clip_track(u.hasTrack, u.curve, u.initial, to, b);
            const float turns = b[0] - a[0];   // a picture moved by its whole length looks the same
            if (std::fabs(turns - std::round(turns)) > 0.01f) return false;
        }
    if (clip < model.animClipConsts.size())
        for (const ModelMatConstAnimCPU& m : model.animClipConsts[clip]) {
            float a[4], b[4];
            sample_clip_track(m.hasTrack, m.curve, m.initial, from, a);
            sample_clip_track(m.hasTrack, m.curve, m.initial, to, b);
            if (!near(a, b, 4, 0.02f)) return false;
        }
    if (clip < model.animClipVis.size())
        for (const auto& [bone, keys] : model.animClipVis[clip])
            if (visible_at(keys, from) != visible_at(keys, to)) return false;
    return true;
}

/// The whole model at one moment of a clip.
struct Look {
    std::vector<castlemist::granny::PoseXform> pose;
    std::map<std::pair<uint32_t, uint32_t>, std::array<float, 4>> materials;   ///< material and constant, or UV set and axis
    std::set<uint64_t> hidden;                                                  ///< of the bones that carry something
};

Look look_at(const ModelPreview& model, int clip, float t, const std::set<uint64_t>& carriers) {
    Look l;
    std::vector<castlemist::granny::PoseBone> bones(model.joints.size());
    for (size_t j = 0; j < bones.size(); ++j) {
        const ModelJoint& b = model.joints[j];
        bones[j] = {b.name.c_str(), b.parent, b.localPos, b.localQuat, b.localScale, b.invWorld};
    }
    if (clip < 0) {
        castlemist::granny::composePose(bones, nullptr, 0, l.pose, nullptr);
        return l;
    }
    const auto c = static_cast<size_t>(clip);
    const auto tracks = castlemist::granny::trackIndexByName(model.animClips[c]);
    castlemist::granny::composePose(bones, &model.animClips[c], t, l.pose, &tracks);
    if (c < model.animClipConsts.size())
        for (const ModelMatConstAnimCPU& k : model.animClipConsts[c])
            sample_clip_track(k.hasTrack, k.curve, k.initial, t, l.materials[{k.materialId, k.constToken}].data());
    if (c < model.animClipUvs.size())
        for (const ModelUvAnimCPU& k : model.animClipUvs[c])
            if (k.type == kUvAnimTypeU || k.type == kUvAnimTypeV)
                sample_clip_track(k.hasTrack, k.curve, k.initial, t, l.materials[{UINT32_MAX - k.uvAnimId, k.type}].data());
    if (c < model.animClipVis.size())
        for (const auto& [bone, keys] : model.animClipVis[c])
            if (carriers.count(bone) && !visible_at(keys, t)) l.hidden.insert(bone);
    return l;
}

bool same(const Look& a, const Look& b) {
    if (a.hidden != b.hidden) return false;
    for (size_t j = 0; j < a.pose.size() && j < b.pose.size(); ++j)
        if (!near(a.pose[j].pos, b.pose[j].pos, 3, 0.25f) || !near(a.pose[j].lin, b.pose[j].lin, 9, 0.02f)) return false;
    for (const auto& [key, v] : a.materials)
        if (const auto o = b.materials.find(key); o != b.materials.end() && !near(v.data(), o->second.data(), 4, 0.02f)) return false;
    return true;
}

} // namespace

// The places are uneven, so that a wave is not met at its beat.
bool clip_is_still(const ModelPreview& model, size_t clip) {
    if (clip >= model.animClips.size()) return true;
    const float d = model.animClips[clip].duration;
    for (const float at : {0.13f, 0.29f, 0.47f, 0.61f, 0.83f, 1.0f})
        if (!same_look(model, clip, 0, d * at)) return false;
    return true;
}

int gadget_state_at_rest(const ModelPreview& model, const std::vector<GadgetState>& states) {
    std::set<uint64_t> carriers;
    for (const ModelMeshCPU& mesh : model.meshes) carriers.insert(mesh.visBone);
    const auto carry = [&](int joint) {
        if (joint >= 0 && static_cast<size_t>(joint) < model.joints.size())
            carriers.insert(castlemist::model::tokenizeBoneName(model.joints[static_cast<size_t>(joint)].name));
    };
    for (const auto& e : model.emitters) carry(e.boneJoint);
    for (const auto& e : model.effectLights) carry(e.boneJoint);
    const uint64_t zero = castlemist::model::tokenizeBoneName("zeropose");
    int rest = -1;
    for (const uint64_t token : {zero, part_of(zero, kStart), part_of(zero, kLoop)})
        for (size_t c = 0; rest < 0 && c < std::min(model.animClips.size(), model.animClipTokens.size()); ++c)
            if (model.animClipTokens[c] == token) rest = static_cast<int>(c);
    const Look at = look_at(model, rest, 0, carriers);
    int found = -1;
    for (size_t i = 0; i < states.size(); ++i) {
        const int c = states[i].loop;
        if (c < 0 || static_cast<size_t>(c) >= model.animClips.size()) continue;
        const float t = states[i].repeat ? 0.0f : std::nextafter(model.animClips[static_cast<size_t>(c)].duration, 0.0f);
        if (!same(at, look_at(model, c, t, carriers))) continue;
        if (found >= 0) return -1;
        found = static_cast<int>(i);
    }
    return found;
}

std::string gadget_state_words(uint64_t token) {
    const size_t at = word_at(token);
    return at < std::size(kWords) ? kWords[at].words : std::string();
}

std::vector<int> gadget_state_clips(const std::vector<GadgetState>& states, int next, int clip_on_show) {
    std::vector<int> clips;
    if (next < 0 || static_cast<size_t>(next) >= states.size()) return clips;
    const GadgetState& to = states[static_cast<size_t>(next)];
    if (!to.has(clip_on_show))
        for (const GadgetState& s : states)
            if (s.end >= 0 && s.end != clip_on_show && s.has(clip_on_show)) {
                clips.push_back(s.end);
                break;
            }
    if (to.start >= 0) clips.push_back(to.start);
    if (to.loop >= 0) clips.push_back(to.loop);
    return clips;
}

bool clip_ends_as_it_began(const ModelPreview& model, size_t clip) {
    return clip >= model.animClips.size() || same_look(model, clip, 0, model.animClips[clip].duration);
}

namespace {

/// A clip of the model's own bank. Token 0: another file's clip, which is no state.
struct OwnClip {
    uint64_t token = 0;
    float seconds = 0;
};

/// @p still, @p closes: whether a clip is a pose, and whether it ends as it began.
std::vector<GadgetState> states_of(const std::vector<OwnClip>& clips, const std::function<bool(size_t)>& still,
                                   const std::function<bool(size_t)>& closes) {
    const uint64_t rest = castlemist::model::tokenizeBoneName("zeropose");
    const auto clip_of = [&](uint64_t token) {
        for (size_t i = 0; i < clips.size(); ++i)
            if (clips[i].token == token) return static_cast<int>(i);
        return -1;
    };
    const auto length = [&](int clip) { return clip < 0 ? 0.0f : clips[static_cast<size_t>(clip)].seconds; };

    std::vector<GadgetState> out;
    std::set<uint64_t> seen;
    for (const OwnClip& c : clips) {
        uint64_t token = c.token;
        // A part stands for the whole name, which must have its loop.
        const uint64_t whole = name_of_part(token);
        if (whole != token && clip_of(part_of(whole, kLoop)) >= 0) token = whole;
        if (!token || name_of_part(token) == rest || !seen.insert(token).second) continue;
        GadgetState s;
        s.token = token;
        s.name = castlemist::model::labelName64(token);
        s.words = gadget_state_words(token);
        s.loop = clip_of(token);
        if (s.loop < 0) {
            s.start = clip_of(part_of(token, kStart));
            s.loop = clip_of(part_of(token, kLoop));
            s.end = clip_of(part_of(token, kEnd));
        }
        s.seconds = length(s.start) + length(s.loop);
        const bool parts = s.start >= 0 || s.end >= 0;
        s.still = !parts && still(static_cast<size_t>(s.loop));
        const size_t word = word_at(token);
        s.repeat = parts || (!s.still && !(word < std::size(kWords) && kWords[word].act) &&
                             closes(static_cast<size_t>(s.loop)));
        out.push_back(std::move(s));
    }
    if (out.size() < 2 || std::all_of(out.begin(), out.end(), [](const GadgetState& s) { return s.words.empty(); })) return {};
    std::stable_sort(out.begin(), out.end(),
                     [](const GadgetState& a, const GadgetState& b) { return word_at(a.token) < word_at(b.token); });
    // Two names with the same words ("close" and "closed"): the file's own names tell them apart.
    std::map<std::string, int> uses;
    for (const GadgetState& s : out) ++uses[s.words];
    for (GadgetState& s : out)
        if (uses[s.words] > 1) s.words.clear();
    return out;
}

} // namespace

std::vector<GadgetState> gadget_states(const ModelPreview& model) {
    std::vector<OwnClip> clips(std::min(model.animClips.size(), model.animClipTokens.size()));
    for (size_t i = 0; i < clips.size(); ++i)
        if (i >= model.animClipBank.size() || model.animClipBank[i] == 0) clips[i] = {model.animClipTokens[i], model.animClips[i].duration};
    return states_of(clips, [&](size_t i) { return clip_is_still(model, i); }, [&](size_t i) { return clip_ends_as_it_began(model, i); });
}

std::vector<GadgetState> gadget_states(const AnimFileView& file) {
    std::vector<OwnClip> clips(file.clips.size());
    for (size_t i = 0; i < clips.size(); ++i)
        if (file.clips[i].bankFileId == 0) clips[i] = {file.clips[i].token, file.clips[i].duration};
    // The game's poses are two frames long. The viewer of such a file has a loop switch of its own.
    return states_of(clips, [&](size_t i) { return file.clips[i].frames <= 2; }, [](size_t) { return true; });
}

} // namespace castlemist::extract
