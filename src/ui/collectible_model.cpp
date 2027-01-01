/// @file
/// @brief The model of a collectible (detail/collectible_model.h).

#include "detail/collectible_model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

#include "castlemist/armor/dress.h"
#include "castlemist/db/data_status.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/npc/catalogue.h"
#include "castlemist/npc/look.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/ripper/thumbnail.h"

namespace castlemist::ui {

namespace {

using Tool = shell::CollectibleTool;

std::vector<character::ManifestDye> own_dyes(const collect::Collectible& c) {
    std::array<ripper::DyeChoice, 4> choices;
    for (size_t i = 0; i < 4; ++i) choices[i] = {c.dyes[i].color, static_cast<int>(c.dyes[i].material)};
    std::vector<character::ManifestDye> out = ripper::preview_dyes(choices);
    // A channel without a dye of its own stays as the model has it.
    std::erase_if(out, [&](const character::ManifestDye& d) { return d.slot < 0 || d.slot > 3 || !c.dyes[static_cast<size_t>(d.slot)].color; });
    return out;
}

/// How it stands, and the box it stands in: a griffon folds the wings its rest spreads.
void stand(Tool::Answer& out) {
    const ModelPreview& m = *out.model;
    std::vector<std::pair<std::string, float>> clips;
    for (const granny::Anim& a : m.animClips) clips.emplace_back(a.name, a.duration);
    std::vector<uint64_t> parts;
    for (const ModelMeshCPU& mesh : m.meshes) parts.push_back(mesh.visBone);
    out.clip = Tool::standing_clip(clips, extract::what_clips_show(m), m.animClipVis, parts);
    const granny::Anim* clip = out.clip >= 0 ? &m.animClips[static_cast<size_t>(out.clip)] : nullptr;

    std::array<float, 3> lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    std::vector<granny::PoseBone> bones;
    for (const ModelJoint& j : m.joints)
        bones.push_back({j.name.c_str(), j.parent, j.localPos, j.localQuat, j.localScale, j.invWorld});
    std::vector<granny::PoseXform> pose;
    for (const float at : {0.0f, 0.5f}) {
        granny::composePose(bones, clip, clip ? at * clip->duration : 0.0f, pose);
        for (const ModelMeshCPU& mesh : m.meshes)
            for (const GVertex& v : mesh.vertices) {
                const float x[3] = {v.px, v.py, v.pz};
                float p[3] = {0, 0, 0}, total = 0;
                for (int k = 0; mesh.hasSkin && k < 4; ++k) {
                    if (v.bwt[k] <= 0 || v.bidx[k] >= pose.size()) continue;
                    const float* inv = m.joints[v.bidx[k]].invWorld;
                    const granny::PoseXform& to = pose[v.bidx[k]];
                    float local[3];
                    for (int c = 0; c < 3; ++c) local[c] = x[0] * inv[c] + x[1] * inv[4 + c] + x[2] * inv[8 + c] + inv[12 + c];
                    for (int c = 0; c < 3; ++c)
                        p[c] += v.bwt[k] * (to.lin[c * 3] * local[0] + to.lin[c * 3 + 1] * local[1] + to.lin[c * 3 + 2] * local[2] + to.pos[c]);
                    total += v.bwt[k];
                }
                for (size_t c = 0; c < 3; ++c) {
                    const float w = total > 0 ? p[c] / total : x[c];
                    lo[c] = std::min(lo[c], w);
                    hi[c] = std::max(hi[c], w);
                }
            }
    }
    for (size_t c = 0; c < 3; ++c)
        if (!(hi[c] >= lo[c]) || !std::isfinite(hi[c] - lo[c])) return;   // the model's own bounds do
    out.lo = lo;
    out.hi = hi;
}

} // namespace

Tool::Answer CollectibleModels::load(Gw2Dat& dat, const Tool::Ask& ask) {
    if (!ask.file) return dressed(dat, ask);
    Tool::Answer out;
    ModelLoadOptions options;
    options.parallel = true;
    options.clothMeshes = true;
    out.model = load_model_by_fileid(dat, ask.file, options);
    if (!out.model) {
        out.note = "Model file " + std::to_string(ask.file) + " did not load.";
        return out;
    }
    if (out.model->meshes.empty()) {
        out.note = "Model file " + std::to_string(ask.file) + " has no shape, only effects or sound. Open model shows what it has.";
        out.model.reset();
        return out;
    }
    if (ask.map) ripper::apply_manifest_dyes(*out.model, own_dyes(ask.what));
    fit_model_bounds(*out.model);
    stand(out);
    return out;
}

Tool::Answer CollectibleModels::dressed(Gw2Dat& dat, const Tool::Ask& ask) {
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
    character::CharacterManifest manifest;
    ripper::AssemblyOptions options;
    if (ask.what.kind == collect::Kind::Outfit) {
        const std::string& body = Tool::bodies()[static_cast<size_t>(ask.body)];
        character::CharacterManifest bare;
        bare.race = body.substr(0, body.find(' '));
        bare.gender = body.ends_with("female") ? "Female" : "Male";
        character::DressLook clothes;
        character::DressChange outfit;
        outfit.skin = ask.what.id;
        // One armor skin is worn alone; anything else is an outfit.
        static constexpr const char* kSlots[] = {"Coat", "Leggings", "Gloves", "Helm", nullptr, "Boots", "Shoulders"};
        const cmap::ArmorSkinFacts* piece = ask.what.skins == std::vector{ask.what.id} ? cmap::armor_skin(ask.what.id) : nullptr;
        const char* slot = piece && piece->slot < std::size(kSlots) ? kSlots[piece->slot] : nullptr;
        clothes.set(slot ? slot : armor::kOutfitSlot, outfit);
        armor::Dressed on = armor::dress(bare, clothes, armor::dress_source(&*comp_));
        if (slot ? on.manifest.pieces.empty() : on.outfit.empty()) {
            out.note = std::string("This ") + (slot ? "piece" : "outfit") + " is not made for a " + body + ".";
            return out;
        }
        manifest = std::move(on.manifest);
    } else {
        const npc::NpcRecord who = npc::character_looks(ask.what.look);
        std::optional<npc::NpcAssembly> as = npc::npc_assembly(who, 0, *comp_, &why);
        if (!as) {
            out.note = who.looks.empty() ? "The game's data names no look for its character." : "Its look was not found: " + why;
            return out;
        }
        manifest = std::move(as->manifest);
        options = std::move(as->options);
        options.painted_skin = true;
    }
    options.hide_covered_body = true;
    options.game_materials = true;
    options.weapons = ripper::WeaponPlacement::None;
    options.animations = true;
    options.only_clips = {model::tokenizeBoneName("ugmidle")};   // how a race stands
    auto m = std::make_shared<ModelPreview>();
    const ripper::AssemblyReport made = composer_.compose(manifest, dat.file_info.file_path, *m, options);
    if (!made.ok || m->meshes.empty()) {
        out.note = "It could not be put together" + (made.error.empty() ? std::string(".") : ": " + made.error);
        return out;
    }
    ripper::glow_into_diffuse(*m);
    fit_model_bounds(*m);
    out.model = std::move(m);
    stand(out);
    return out;
}

} // namespace castlemist::ui
