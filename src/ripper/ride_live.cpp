/// @file
/// @brief Reads what a mount leaves behind (castlemist/ripper/ride_live.h).

#include "castlemist/ripper/ride_live.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ripper/worn_live.h"

#include <algorithm>
#include <utility>

namespace castlemist::ripper {

namespace ex = castlemist::extract;

namespace {
bool shows(const ModelPreview& m) { return m.hasEffects() || !m.lightning.empty(); }
}  // namespace

std::shared_ptr<const ex::RideLive> ride_live(Gw2Dat& dat, const ex::RideMarks& marks, const std::vector<std::string>& bones,
                                              const std::vector<uint64_t>& clips) {
    constexpr uint64_t kName = 0x0FFFFFFFFFFFFFFFull;
    auto all = std::make_shared<ex::RideMarks>(marks);
    std::erase_if(all->marks, [&](const ex::RideMark& m) {
        return std::none_of(clips.begin(), clips.end(), [&](uint64_t c) { return (c & kName) == (m.clip & kName); });
    });
    if (all->marks.empty()) return nullptr;

    // Only what those can show is read.
    std::vector<char> effects(all->effects.size(), 0), pictures(all->pictures.size(), 0);
    const auto use = [](std::vector<char>& of, int i) {
        if (i >= 0 && static_cast<size_t>(i) < of.size()) of[static_cast<size_t>(i)] = 1;
    };
    for (const ex::RideMark& m : all->marks) {
        use(effects, m.effect);
        if (m.by_ground >= 0)
            for (const int e : all->dust[static_cast<size_t>(m.by_ground)]) use(effects, e);
        if (m.print >= 0)
            for (const int p : all->prints[static_cast<size_t>(m.print)]) use(pictures, p);
    }

    auto out = std::make_shared<ex::RideLive>();
    auto live = std::make_shared<ex::WornLive>();
    WornReader reader(dat, false);
    out->shows.resize(all->effects.size());
    bool any = false;
    for (size_t i = 0; i < all->effects.size(); ++i) {
        if (!effects[i]) continue;
        for (const ex::RideShow& s : all->effects[i]) {
            const size_t before = live->effects.size();
            cmap::ArmorEffect e;
            e.file = s.file, e.at = s.at, e.clip = s.clip, e.scale = s.scale, e.speed = s.speed;
            reader.effects({}, {e}, bones, {}, *live);
            // One without anything a sprite draws is a sound's or a mesh's.
            if (live->effects.size() > before && !shows(*live->effects.back().model)) live->effects.resize(before);
            out->shows[i].push_back(live->effects.size() > before ? static_cast<int>(before) : -1);
            any |= live->effects.size() > before;
        }
    }
    auto picture = std::make_shared<ModelPreview>();
    out->material.assign(all->pictures.size(), -1);
    for (size_t i = 0; i < all->pictures.size(); ++i) {
        if (!pictures[i]) continue;
        // The left and the right foot have the same one.
        for (size_t k = 0; k < i && out->material[i] < 0; ++k)
            if (all->pictures[k].file == all->pictures[i].file) out->material[i] = out->material[k];
        if (out->material[i] < 0) out->material[i] = add_print_picture(dat, all->pictures[i].file, *picture);
    }
    if (!picture->materials.empty()) out->picture = std::move(picture);
    if (!any && !out->picture) return nullptr;
    out->marks = std::move(all);
    out->live = std::move(live);
    return out;
}

}  // namespace castlemist::ripper
