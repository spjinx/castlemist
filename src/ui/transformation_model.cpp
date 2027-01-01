/// @file
/// @brief The model of a transformation (detail/transformation_model.h).

#include "detail/transformation_model.h"

#include "castlemist/armor/dress.h"
#include "castlemist/db/data_status.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/thumbnail.h"

#include <utility>
#include <vector>

namespace castlemist::ui {

using Tool = shell::TransformationTool;

Tool::Answer TransformationModels::load(Gw2Dat& dat, const Tool::Ask& ask) {
    const transform::Transformation& t = ask.what;
    if (!t.body && t.look.empty()) return in_armor(dat, ask);
    collect::Collectible as;
    as.kind = collect::Kind::Mini;
    as.look = t.look;
    if (t.body) as.models.push_back(t.body);
    else as.no_model = collect::NoModel::Dressed;
    shell::CollectibleTool::Answer got = creatures_.load(dat, {std::move(as), t.body, 0, ask.map});
    return {std::move(got.model), std::move(got.note), got.clip, got.lo, got.hi};
}

Tool::Answer TransformationModels::in_armor(Gw2Dat& dat, const Tool::Ask& ask) {
    Tool::Answer out;
    // The same path can be another state of the file.
    if (const std::string now = dat.file_info.file_path + "|" + castlemist::db::fingerprint_of(dat).to_string(); archive_ != now) {
        archive_ = now;
        comp_.reset();
        composer_.clear();
    }
    std::string why;
    if (!comp_) comp_ = ripper::load_composite(dat, &why);
    if (!comp_) {
        out.note = "The game's list of body parts did not read: " + why;
        return out;
    }
    const std::string& body = Tool::bodies()[static_cast<size_t>(ask.body)];
    character::CharacterManifest bare;
    bare.race = body.substr(0, body.find(' '));
    bare.gender = body.ends_with("female") ? "Female" : "Male";
    const armor::DressSource source = armor::dress_source(&*comp_);
    character::DressLook clothes;
    size_t pieces = 0;
    for (const transform::WornItem& w : ask.what.worn) {
        const auto skin = w.skin ? source.skin(w.skin) : std::nullopt;
        if (!skin || skin->facts.type == cmap::SkinFacts::kWeapon) continue;
        for (const armor::DressSlot& slot : armor::kDressSlots) {
            if (!armor::fits_slot(slot.key, skin->facts)) continue;
            character::DressChange piece;
            piece.skin = w.skin;
            clothes.set(slot.key, piece);
            ++pieces;
            break;
        }
    }
    if (!pieces) {
        out.note = "The armor it puts on has no look that can be shown.";
        return out;
    }
    const armor::Dressed on = armor::dress(bare, clothes, source);
    ripper::AssemblyOptions options;
    options.hide_covered_body = true;
    options.game_materials = true;
    options.weapons = ripper::WeaponPlacement::None;
    options.animations = true;
    options.only_clips = {model::tokenizeBoneName("ugmidle")};   // how a race stands
    auto m = std::make_shared<ModelPreview>();
    const ripper::AssemblyReport made = composer_.compose(on.manifest, dat.file_info.file_path, *m, options);
    if (!made.ok || m->meshes.empty()) {
        out.note = "It could not be put together" + (made.error.empty() ? std::string(".") : ": " + made.error);
        return out;
    }
    ripper::glow_into_diffuse(*m);
    fit_model_bounds(*m);
    std::vector<std::pair<std::string, float>> clips;
    for (const granny::Anim& a : m->animClips) clips.emplace_back(a.name, a.duration);
    out.clip = shell::CollectibleTool::standing_clip(clips);
    if (const size_t all = ask.what.worn.size(); pieces < all)
        out.note = std::to_string(all - pieces) + " of its " + std::to_string(all) + " pieces have no look that can be shown.";
    out.model = std::move(m);
    return out;
}

} // namespace castlemist::ui
