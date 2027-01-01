/// @file
/// @brief The dust and the prints under the walker's and the mounts' feet (detail/map_window_steps.h).

#include "detail/map_window_steps.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/ride_live.h"
#include "castlemist/ripper/worn_live.h"

#include <map>
#include <utility>

namespace castlemist::ui {

namespace ex = castlemist::extract;
namespace rn = castlemist::render;

ex::StepGround dust_ground(const std::string& code) {
    static constexpr std::pair<const char*, ex::StepGround> kGrounds[] = {
        {"dirt", ex::StepGround::Dirt}, {"grass", ex::StepGround::Grass}, {"mud", ex::StepGround::Mud},      {"sand", ex::StepGround::Sand},
        {"snow", ex::StepGround::Snow}, {"water", ex::StepGround::Water}, {"wading", ex::StepGround::Wading}};
    for (const auto& [kind, ground] : kGrounds)
        if (code == kind) return ground;
    return ex::StepGround::Other;
}

ex::StepGround wet_ground(ex::StepGround ground, float deep, float tall) {
    constexpr float kWading = 0.35f;   // of the body's height
    if (!(deep > 0)) return ground;
    return deep <= kWading * tall ? ex::StepGround::Water : ex::StepGround::Wading;
}

namespace {

/// Models with their textures under numbers of their own. One model can be there for several grounds.
struct Numbered {
    uint32_t& next;
    int most;
    ModelTextures& textures;
    std::map<const ModelPreview*, std::shared_ptr<const ModelPreview>> known;

    std::shared_ptr<const ModelPreview> operator()(const std::shared_ptr<const ModelPreview>& model) {
        auto& own = known[model.get()];
        if (!own && model) {
            auto copy = std::make_shared<ModelPreview>(*model);
            for (auto& t : own_model_textures(*copy, next, most)) textures.push_back(std::move(t));
            own = std::move(copy);
        }
        return own;
    }
};

rn::StageFxDraw run_of(const ex::Trail::Left& l, const ex::WornEffect& e, const std::shared_ptr<const rn::StageEffect>& effect) {
    rn::StageFxDraw d;
    d.effect = effect;
    d.run = l.id, d.age = l.age, d.loop = l.loop, d.stop = l.stop, d.speed = e.speed;
    std::array<float, 16> place{};
    for (size_t c = 0; c < 3; ++c) {
        for (size_t r = 0; r < 3; ++r) place[c * 4 + r] = l.at.lin[r * 3 + c];
        place[12 + c] = l.at.pos[c];
    }
    place[15] = 1;
    d.at = [place](double) { return place; };
    return d;
}

}   // namespace

std::shared_ptr<const StepSet> read_steps(std::shared_ptr<Gw2Dat> dat, const std::string& race, const std::vector<castlemist::granny::PoseBone>& bones,
                                          uint32_t& next, int most) {
    std::vector<std::string> names;
    for (const auto& b : bones) names.emplace_back(b.name ? b.name : "");
    auto out = std::make_shared<StepSet>();
    const auto more = castlemist::ripper::worn_more(std::move(dat), race, std::move(names), false);
    const std::shared_ptr<const ex::WornLive> live = more->steps();
    if (!live) return nullptr;
    out->live = live;
    Numbered numbered{next, most, out->textures, {}};
    for (const ex::WornEffect& e : live->effects) out->effects.push_back(rn::StageEffect::make(numbered(e.model), e.clips));
    if (live->prints) out->picture = numbered(live->prints->picture);
    return out;
}

void MapWinSteps::set(std::shared_ptr<const StepSet> set) {
    set_ = std::move(set);
    trail_.clear();
    if (set_) trail_.set(set_->live);
}

void MapWinSteps::clear() { set(std::exchange(set_, nullptr)); }

void MapWinSteps::add_to(rn::WorldFootsteps& out) const {
    if (!set_) return;
    out.prints.push_back({trail_.prints(), set_->picture});
    for (const ex::Trail::Left& l : trail_.left())
        if (set_->effects[l.effect]) out.runs.push_back(run_of(l, set_->live->effects[l.effect], set_->effects[l.effect]));
}

std::shared_ptr<const RideStepSet> read_ride_steps(Gw2Dat& dat, const ex::RideMarks& marks, const std::vector<castlemist::granny::PoseBone>& bones,
                                                   const std::vector<uint64_t>& clips, uint32_t& next, int most) {
    std::vector<std::string> names;
    for (const auto& b : bones) names.emplace_back(b.name ? b.name : "");
    auto out = std::make_shared<RideStepSet>();
    out->live = castlemist::ripper::ride_live(dat, marks, names, clips);
    if (!out->live) return nullptr;
    out->from = next;
    Numbered numbered{next, most, out->textures, {}};
    for (const ex::WornEffect& e : out->live->live->effects) out->effects.push_back(rn::StageEffect::make(numbered(e.model), e.clips));
    if (out->live->picture) out->picture = numbered(out->live->picture);
    out->to = next;
    return out;
}

void MapWinRideSteps::set(std::shared_ptr<const RideStepSet> set) {
    set_ = std::move(set);
    trail_.set(set_ ? set_->live : nullptr);
}

void MapWinRideSteps::add_to(rn::WorldFootsteps& out) const {
    if (!set_) return;
    if (set_->picture) out.prints.push_back({trail_.prints(), set_->picture});
    for (const ex::Trail::Left& l : trail_.left())
        if (set_->effects[l.effect]) out.runs.push_back(run_of(l, set_->live->live->effects[l.effect], set_->effects[l.effect]));
}

}   // namespace castlemist::ui
