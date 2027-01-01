/// @file
/// @brief The ring on the ground of a capture point (castlemist/extract/capture_ring.h).

#include "castlemist/extract/capture_ring.h"

#include <algorithm>
#include <cmath>

namespace castlemist::extract {

const float* capture_team_colour(CaptureTeam team) {
    static constexpr float kColours[kCaptureTeams][3] = {
        {0.5f, 0.5f, 0.5f}, {0.0f, 0.29f, 0.4f}, {0.41f, 0.03f, 0.0f}, {0.02f, 0.4f, 0.0f}, {0.4f, 0.4f, 0.0f}};
    const int i = static_cast<int>(team);
    return kColours[i >= 0 && i < kCaptureTeams ? i : 0];
}

std::vector<uint8_t> compose_capture_ring(const ModelTextureCPU& picture, const ModelTextureCPU& sweep, CaptureTeam from,
                                          CaptureTeam to, float progress) {
    const auto whole = [](const ModelTextureCPU& t) {
        return t.width > 0 && t.height > 0 && t.rgba.size() >= size_t(t.width) * size_t(t.height) * 4;
    };
    if (!whole(picture) || !whole(sweep)) return {};
    const float* const a = capture_team_colour(from);
    const float* const b = capture_team_colour(to);
    const float p = std::clamp(progress, 0.0f, 1.0f);
    std::vector<uint8_t> out(size_t(picture.width) * size_t(picture.height) * 4);
    for (int y = 0; y < picture.height; ++y)
        for (int x = 0; x < picture.width; ++x) {
            const size_t at = (size_t(y) * size_t(picture.width) + size_t(x)) * 4;
            const size_t way = (size_t(y) * size_t(sweep.height) / size_t(picture.height) * size_t(sweep.width) +
                                size_t(x) * size_t(sweep.width) / size_t(picture.width)) * 4;
            // The game's shader: red is the way round, and the edge is a tenth of the circle wide. That
            // leaves the end of the circle short at 1, when the game's ring has changed hands already.
            const float sharp = 1.0f - sweep.rgba[way + 2] / 255.0f;
            const float share = p >= 1.0f ? 1.0f
                                          : std::clamp((p * (1.0f + sharp) - sweep.rgba[way] / 255.0f) / (sharp + 0.1f), 0.0f, 1.0f);
            for (size_t c = 0; c < 3; ++c)
                out[at + c] = static_cast<uint8_t>(std::lround(picture.rgba[at + c] * (a[c] + (b[c] - a[c]) * share)));
            out[at + 3] = picture.rgba[at + 3];
        }
    return out;
}

} // namespace castlemist::extract
