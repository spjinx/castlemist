#include "castlemist/world/anim.h"

#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <cmath>

namespace castlemist::world {

int resolve_prop_clip(const std::vector<uint64_t>& clipTokens, uint64_t animSequence) {
    if (animSequence == 0) return -1;
    for (size_t i = 0; i < clipTokens.size(); ++i)
        if (clipTokens[i] == animSequence) return int(i);
    return -1;
}

std::vector<int> resolve_prop_sequence(const std::vector<uint64_t>& clipTokens, uint64_t animSequence, bool once) {
    const int exact = resolve_prop_clip(clipTokens, animSequence);
    if (exact >= 0) return {exact};
    if (animSequence == 0) return {};
    constexpr uint64_t kBase = 0x0FFFFFFFFFFFFFFFull;
    int intro = -1, loop = -1, out12 = -1;
    for (size_t i = 0; i < clipTokens.size(); ++i) {
        if ((clipTokens[i] & kBase) != animSequence) continue;
        const uint64_t suffix = clipTokens[i] >> 60;
        if (suffix == 4 && intro < 0) intro = int(i);
        else if (suffix == 8 && loop < 0) loop = int(i);
        else if (suffix == 12 && out12 < 0) out12 = int(i);
    }
    std::vector<int> out;
    if (intro >= 0) out.push_back(intro);
    if (loop >= 0) out.push_back(loop);
    if (once && out12 >= 0) out.push_back(out12);
    return out;
}

uint64_t rest_clip_token() {
    static const uint64_t token = castlemist::model::tokenizeBoneName("zeropose");
    return token;
}

namespace {

float clip_length(int c, const std::vector<float>& durations) {
    const float d = c >= 0 && static_cast<size_t>(c) < durations.size() ? durations[static_cast<size_t>(c)] : 0.0f;
    return std::isfinite(d) && d > 0 ? d : 0.0f;
}

} // namespace

double prop_play_length(const PropPlay& play, const std::vector<float>& durations) {
    double t = 0;
    for (size_t i = 0; i < play.clips.size(); ++i)
        if (play.once || i + 1 < play.clips.size()) t += clip_length(play.clips[i], durations);
    return t;
}

PropClipAt prop_play_at(const PropPlay& play, const std::vector<float>& durations, double seconds) {
    if (play.clips.empty()) return {};
    const auto length = [&](int c) { return clip_length(c, durations); };
    double t = std::isfinite(seconds) ? std::max(seconds - play.from, 0.0) : 0.0;
    for (size_t i = 0; i + 1 < play.clips.size(); ++i) {
        const double d = length(play.clips[i]);
        if (t < d) return {play.clips[i], t};
        t -= d;
    }
    const int last = play.clips.back();
    // Just short of the end: a clip's time wraps at its duration.
    if (play.once) t = std::min(t, static_cast<double>(std::nextafter(length(last), 0.0f)));
    return {last, t};
}

} // namespace castlemist::world
