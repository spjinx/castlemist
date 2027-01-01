/// @file
/// @brief The states of a decoration's model for WorldView (world_prep.h).

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_prep.h"
#include "castlemist/render/world_rest.h"

#include <algorithm>
#include <cmath>

namespace castlemist::render {

namespace {

float length_of(const ModelPreview& m, int clip) {
    const float d = clip >= 0 && static_cast<size_t>(clip) < m.animClips.size() ? m.animClips[static_cast<size_t>(clip)].duration : 0.0f;
    return std::isfinite(d) && d > 0 ? d : 0.0f;
}

} // namespace

WorldModelStates world_model_states(const ModelPreview& m) {
    WorldModelStates out;
    const std::vector<castlemist::extract::GadgetState> states = castlemist::extract::gadget_states(m);
    for (const castlemist::extract::GadgetState& s : states) out.list.push_back({s.token, s.label(), s.start, s.loop, s.end, s.repeat});
    if (!states.empty()) out.atRest = castlemist::extract::gadget_state_at_rest(m, states);
    out.rest = world_rest(m).clip;
    return out;
}

castlemist::world::PropPlay state_play(const WorldPropState* from, const WorldPropState& to) {
    castlemist::world::PropPlay play;
    if (from && from->end >= 0) play.clips.push_back(from->end);
    if (to.start >= 0) play.clips.push_back(to.start);
    if (to.loop >= 0) play.clips.push_back(to.loop);
    play.once = !to.repeat;
    return play;
}

std::vector<WorldPartsStep> play_parts(const ModelPreview& m, const castlemist::world::PropPlay& play) {
    namespace ex = castlemist::extract;
    std::vector<WorldPartsStep> out;
    const auto add = [&](double at, std::vector<int> hidden) {
        if (out.empty() || out.back().hidden != hidden) out.push_back({at, std::move(hidden)});
    };
    double start = 0;
    for (size_t i = 0; i < play.clips.size(); ++i) {
        const int c = play.clips[i];
        const float length = length_of(m, c);
        if (i + 1 == play.clips.size() && !play.once) {
            add(start, castlemist::exportgltf::clips_hidden_parts(m, {c}));
            break;
        }
        std::vector<float> at{0.0f};
        if (static_cast<size_t>(c) < m.animClipVis.size())
            for (const auto& [bone, keys] : m.animClipVis[static_cast<size_t>(c)])
                for (const float k : keys)
                    if (k > ex::kVisKeyEps && k < length - ex::kVisKeyEps) at.push_back(k);   // one at the end is the next round's
        std::sort(at.begin(), at.end());
        for (const float t : at) add(start + t, castlemist::exportgltf::clip_hidden_parts_at(m, c, t));
        start += length;
    }
    return out;
}

} // namespace castlemist::render
