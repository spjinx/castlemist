/// @file
/// @brief The evade time of a skill's animation (castlemist/extract/evade_times.h).

#include "castlemist/extract/evade_times.h"

#include "castlemist/extract/anim_docs.h"

#include <algorithm>
#include <map>
#include <memory>
#include <utility>

namespace castlemist::extract {

skills::Times skill_times(const std::vector<uint8_t>& anic, const nlohmann::json& tpl) {
    constexpr uint32_t kEvades = 0xF;   // any of the four marks of a step
    const AnimSequencesDoc doc = read_anim_sequences(anic, tpl);
    if (!doc.ok) return {};
    auto times = std::make_shared<std::map<std::pair<uint64_t, uint64_t>, skills::Timing>>();
    for (const auto& s : doc.sequences)
        for (const auto& clip : s.animationData) {
            uint32_t ms = 0;
            for (const auto& step : clip.steps)
                if (step.flags & kEvades) ms += sequence_step_ms(step);
            skills::Timing t;
            t.evade_ms = static_cast<int>(ms);
            for (const auto& mark : clip.triggers)
                if (mark.trigger == 0 && mark.time <= 0x7fffffff) t.cast_ms = std::max(t.cast_ms, static_cast<int>(mark.time));
            if (ms || t.cast_ms >= 0) times->emplace(std::pair{s.sequence, clip.token}, t);
        }
    return [times](uint64_t sequence, uint64_t clip) {
        const auto it = times->find({sequence, clip});
        return it == times->end() ? skills::Timing{} : it->second;
    };
}

std::function<int(uint64_t, uint64_t)> evade_times(const std::vector<uint8_t>& anic, const nlohmann::json& tpl) {
    auto times = skill_times(anic, tpl);
    if (!times) return {};
    return [times](uint64_t seq, uint64_t clip) { return times(seq, clip).evade_ms; };
}

}  // namespace castlemist::extract
