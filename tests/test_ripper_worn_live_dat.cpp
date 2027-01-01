/// @file
/// @brief The armor that lives, against the real Gw2.dat: every piece whose bones move by themselves has a clip that moves
///        them on its race's body, every skin's effect has a model and a bone, and a character in some of them is built
///        as before with what lives beside it.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/worn_live.h"

#include "internal.h"
#include "ripper_real_data.h"
#include "worn_live_fixture.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cmp = castlemist::composite;
namespace cmap = castlemist::cmap;
namespace ex = castlemist::extract;

namespace {

const std::set<std::string> kPlayable = {"AsuraMale", "AsuraFemale", "CharrMale", "CharrFemale", "HumanMale",
                                         "HumanFemale", "NornMale", "NornFemale", "SylvariMale", "SylvariFemale"};

std::vector<std::string> names_of(const std::vector<ModelJoint>& joints) {
    std::vector<std::string> out;
    for (const ModelJoint& j : joints) out.push_back(j.name);
    return out;
}

/// The race's rig, as the assembly takes it: from the bare chest.
std::vector<ModelJoint> rig_of(Gw2Dat& dat, const cmp::CompositeRace& race) {
    const auto chest = race.file_data.find(race.skin_styles.at(0)[0]);
    if (chest == race.file_data.end()) return {};
    auto m = detail::load_model(dat, chest->second.mesh_base, false);
    return m ? m->joints : std::vector<ModelJoint>{};
}

ModelPreview built(const castlemist::character::CharacterManifest& who, bool live) {
    AssemblyOptions opt;
    opt.hide_covered_body = opt.keep_covered_body = true;
    opt.game_materials = true;
    opt.live = live;
    ModelPreview model;
    const AssemblyReport rep = assemble_character_model(who, castlemist::test_ripper::real_dat(), model, opt);
    if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
    return model;
}

}  // namespace

CM_TEST(worn_live_dat, every_piece_of_a_role_has_its_clips) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    size_t pieces = 0, moving = 0, refitted = 0, with_vis = 0;
    std::map<std::string, size_t> without;
    std::map<uint32_t, std::set<std::string>> by_file;
    for (const cmp::CompositeRace& race : comp->races) {
        if (!kPlayable.count(race.name)) continue;
        const std::vector<ModelJoint> rig = rig_of(dat, race);
        CHECK(!rig.empty());
        const std::vector<std::string> body = names_of(rig);
        std::string missing;
        for (const char* at : {"aura", "root", "head", "headgear", "eyel", "eyer", "mouth", "wristl", "wristr", "cog", "spine03"})
            if (ex::effect_bone(body, castlemist::model::tokenizeBoneName(at)) < 0) missing += std::string(" ") + at;
        std::printf("    %s: %zu bones; none named%s\n", race.name.c_str(), rig.size(), missing.empty() ? " (all there)" : missing.c_str());
        WornReader reader(dat, false);
        std::set<uint64_t> seen;
        for (const cmp::CompositeFileData& fd : race.file_data_entries) {
            if (!fd.anim_role_override || !seen.insert(fd.token).second) continue;
            ++pieces;
            const std::string id = race.name + " " + castlemist::model::detokenizeName64(fd.token);
            const uint32_t file = role_file(race, comp->shared_race(race), fd.anim_role_override);
            auto model = detail::load_model(dat, fd.mesh_base ? fd.mesh_base : fd.mesh_overlap, false);
            if (!model || !file) {
                ++without[id + (file ? ": no model" : ": no file")];
                continue;
            }
            ex::WornMotion m = reader.motion("Coat", fd.anim_role_override, file, own_bones(names_of(model->joints), body));
            if (m.clips.empty()) {
                ++without[id + (m.bones.empty() ? ": no bones of its own" : ": no clip moves its bones")];
                continue;
            }
            ++moving;
            refitted += fit_motion(m, model->joints, rig) ? 1 : 0;
            bool vis = false;
            for (const ModelMeshCPU& mesh : model->meshes) vis |= mesh.visBone != 0;
            with_vis += vis;
            std::string clips;
            for (const uint64_t t : m.tokens) clips += " " + castlemist::model::detokenizeName64(t);
            by_file[file].insert(clips + (m.fights() ? " (fights)" : ""));
        }
    }
    std::printf("    %zu pieces, %zu move, %zu refitted, %zu with a visibility bone\n", pieces, moving, refitted, with_vis);
    for (const auto& [what, n] : without) std::printf("    still: %s\n", what.c_str());
    for (const auto& [file, clips] : by_file)
        for (const std::string& c : clips) std::printf("    role file %u:%s\n", file, c.substr(0, 160).c_str());
    CHECK(pieces >= 1046);
    CHECK(moving + without.size() == pieces);
    // The others stand still in the game too: runic armor has no bones of its own, three shoulders are an empty cube, three
    // hats name only the body's clips, and a charr's braids have none.
    CHECK(moving >= 811);
}

CM_TEST(worn_live_dat, every_skins_effects_have_a_model) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const castlemist::test_worn::ContentMap map(dat);
    const auto comp = load_composite(dat);
    CHECK(comp.has_value());
    std::vector<std::string> body;
    for (const cmp::CompositeRace& race : comp->races)
        if (race.name == "HumanMale") body = names_of(rig_of(dat, race));
    WornReader reader(dat, true);
    size_t skins = 0, shown = 0, other = 0;
    std::map<uint32_t, std::string> files;
    for (const cmap::ArmorSkinFacts& s : cmap::armor_skins()) {
        const std::vector<cmap::ArmorEffect>& effects = cmap::armor_effects(s.skin_id);
        if (effects.empty()) continue;
        ++skins;
        const std::vector<cmap::ArmorEffect>& by_piece = cmap::armor_effects_of(s.token);   // all that Character Creation knows
        const bool same = by_piece.size() == effects.size() &&
                          std::equal(by_piece.begin(), by_piece.end(), effects.begin(), [](const cmap::ArmorEffect& a, const cmap::ArmorEffect& b) { return a.file == b.file && a.when == b.when && a.at == b.at; });
        if (!same) ++other, std::printf("    skin %u: other effects than the first skin of its piece\n", s.skin_id);
        ex::WornLive live;
        reader.effects("Coat", effects, body, {}, live);
        bool shows = !live.glows.empty();
        for (const ex::WornEffect& e : live.effects) {
            // 52747 is a placeholder of the game's: its one particle has an opacity of 1 in 255.
            const bool has = e.file != 52747 && (e.model->hasEffects() || !e.model->meshes.empty());
            shows |= has;
            std::string line = std::to_string(e.model->meshes.size()) + " meshes, " + std::to_string(e.model->emitters.size()) + " emitters, " +
                               std::to_string(e.model->streaks.size()) + " bolts, " + std::to_string(e.model->effectLights.size()) + " lights, clips " +
                               std::to_string(e.clips.size()) + ", on " + (e.bone.empty() ? "nothing" : e.bone) + ", tail " + std::to_string(e.tail);
            for (const double l : e.lengths) line += " " + std::to_string(l);
            files[e.file] = line;
        }
        shown += shows;
        if (!shows) std::printf("    nothing to see: skin %u\n", s.skin_id);
    }
    std::printf("    %zu skins, %zu show something, %zu not known by their piece\n", skins, shown, other);
    for (const auto& [f, line] : files) std::printf("    %u: %s\n", f, line.c_str());
    CHECK(skins >= 80);
    CHECK(shown >= 60);
}

// Shackles (their own bones and sparks), a raid helm (its own bones and a fight), a halo, a tail and legendary gloves, on two bodies: the same
// character as without, and beside it what lives.
CM_TEST(worn_live_dat, a_character_in_living_armor) {
    Gw2Dat dat;
    load_dat_file(dat, castlemist::test_ripper::real_dat());
    const castlemist::test_worn::ContentMap map(dat);
    for (const auto& [race, gender] : {std::pair{"Human", "Male"}, {"Charr", "Female"}}) {
        std::vector<uint32_t> skins = castlemist::test_worn::skins_named({"firehalohlih", "snaktailhil", "legendglhig"});
        CHECK_EQ(skins.size(), size_t{3});
        skins.insert(skins.end(), {6487u, 7157u});
        for (const uint32_t skin : skins) {
            const auto who = castlemist::test_worn::somebody(race, gender, {skin});
            const ModelPreview plain = built(who, false), live = built(who, true);
            CHECK(!plain.live);
            CHECK(live.live != nullptr);   // its steps, at least
            if (live.live->motions.empty() && live.live->effects.empty() && live.live->glows.empty()) {
                std::printf("    %s %s, skin %u: nothing lives\n", race, gender, skin);
                CHECK(skin != 6487 && skin != 7157);
                continue;
            }
            for (const ex::WornMotion& m : live.live->motions) {
                std::printf("    %s: file %u, bones", m.piece.c_str(), m.file);
                for (const std::string& b : m.bones) std::printf(" %s", b.c_str());
                for (size_t k = 0; k < m.clips.size(); ++k)
                    std::printf("; %s %.2f s, %zu tracks", castlemist::model::detokenizeName64(m.tokens[k]).c_str(), m.clips[k].duration, m.clips[k].tracks.size());
                std::printf("\n");
            }
            for (const ex::WornEffect& e : live.live->effects)
                std::printf("    %s: effect %u on %s, when %d, x%.2f, speed %.2f, %zu clips, %zu emitters\n", e.piece.c_str(), e.file, e.bone.c_str(), e.when, e.scale,
                            e.speed, e.clips.size(), e.model->emitters.size());
            CHECK_EQ(plain.meshes.size(), live.meshes.size());
            CHECK_EQ(plain.joints.size(), live.joints.size());
            CHECK(live.animClips.empty());
            for (size_t i = 0; i < plain.meshes.size(); ++i) CHECK_EQ(plain.meshes[i].vertices.size(), live.meshes[i].vertices.size());
            std::printf("    %s %u: %zu motions, %zu effects, %zu glows\n", race, skin, live.live->motions.size(), live.live->effects.size(), live.live->glows.size());
            if (skin == 6487) CHECK(!live.live->effects.empty() && !live.live->effects[0].bone.empty());
            else CHECK(!live.live->motions.empty());
            if (skin == 7157) {
                CHECK(live.live->motions[0].file == (std::string(race) == "Human" ? 1674569u : 1673994u));
                CHECK(live.live->fights());
            }
        }
    }
}
