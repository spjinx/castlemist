/// @file
/// @brief Dust, splashes and prints of the walker on a map (world_steps.h).

#include "world_steps.h"

#include "castlemist/extract/model_types.h"
#include "detail/trail_sprites.h"
#include "world_fx.h"

#include <algorithm>

namespace castlemist::render {

void WorldSteps::show(WorldFootsteps steps, fx::Vec3 wind) {
    fx_.set_wind(wind);
    fx_.show(steps.runs);
    prints_ = std::move(steps.prints);
    std::erase_if(prints_, [](const WorldFootsteps::Prints& p) { return p.prints.empty() || !p.picture; });
    std::erase_if(materials_, [&](const auto& m) {
        return std::none_of(prints_.begin(), prints_.end(), [&](const WorldFootsteps::Prints& p) { return p.picture == m.first; });
    });
    for (const WorldFootsteps::Prints& p : prints_)
        if (!materials_.count(p.picture)) materials_[p.picture] = fx_materials(*p.picture);
}

int WorldSteps::draw_prints(const SpritePainter::Target& target) {
    int draws = 0;
    for (const WorldFootsteps::Prints& p : prints_) {
        if (!painter_.ready(target.dev)) break;
        const std::vector<FxMaterial>& materials = materials_[p.picture];
        const SpriteSet set = print_sprites(p.prints);
        std::vector<FxSpan> spans;
        for (const SpriteSpan& s : set.spans)
            if (s.material >= 0 && static_cast<size_t>(s.material) < materials.size()) spans.push_back({&materials[static_cast<size_t>(s.material)], s.start, s.count, s.rule});
        draws += painter_.draw(target, set.vtx, spans);
    }
    return draws;
}

void WorldSteps::reset() {
    fx_.reset();
    painter_.reset();
}

}  // namespace castlemist::render
