/// @file
/// @brief What a character shows around itself and leaves behind, against the real Gw2.dat: the weapon skins and their
///        footprints, the emotes, the steps of every race, the dyed glows; and that a file has none of it.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/extract/trail.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/worn_live.h"

#include "internal.h"
#include "ripper_real_data.h"
#include "worn_live_fixture.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ripper;
namespace cmp = castlemist::composite;
namespace cmap = castlemist::cmap;
namespace ex = castlemist::extract;
using By = ex::WornEffect::By;

namespace {

uint64_t tok(const char* s) { return castlemist::model::tokenizeBoneName(s); }

struct Real {
    Gw2Dat dat;
    decltype(load_composite(dat)) comp;
    Real() {
        load_dat_file(dat, castlemist::test_ripper::real_dat());
        comp = load_composite(dat);
        CHECK(comp.has_value());
    }
    std::vector<std::string> bones(const std::string& name) {
        for (const cmp::CompositeRace& race : comp->races) {
            if (race.name != name) continue;
            const auto chest = race.file_data.find(race.skin_styles.at(0)[0]);
            std::vector<std::string> out;
            if (chest == race.file_data.end()) return out;
            const auto m = detail::load_model(dat, chest->second.mesh_base, false);
            if (m)
                for (const ModelJoint& j : m->joints) out.push_back(j.name);
            return out;
        }
        return {};
    }
};

bool shows(const ex::WornEffect& e) { return e.model && (e.model->hasEffects() || !e.model->meshes.empty()); }

castlemist::character::ManifestPiece weapon(uint32_t skin, const char* slot) {
    castlemist::character::ManifestPiece p;
    p.slot = slot;
    p.skin_id = skin;
    p.skin_name = "skin " + std::to_string(skin);
    p.skin_type = "Weapon";
    p.file_ids = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, skin);
    p.status = castlemist::character::PieceStatus::Ok;
    return p;
}

}  // namespace

CM_TEST(left_behind_dat, every_weapon_that_glows_has_its_models) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    const std::vector<std::string> body = r.bones("HumanMale");
    CHECK(!body.empty());
    WornReader reader(r.dat, true);
    size_t glow = 0, steps = 0, in_combat = 0, some_races = 0, empty = 0;
    std::set<uint32_t> files, nothing, dyed;
    std::map<std::string, size_t> bones;
    for (uint32_t skin = 1; skin < 20000; ++skin) {
        const auto& around = cmap::weapon_effects(skin);
        const auto& foot = cmap::weapon_steps(skin);
        if (around.empty() && foot.empty()) continue;
        glow += !around.empty();
        steps += !foot.empty();
        for (const cmap::ShownEffect& s : around) {
            in_combat += (s.shows.when & cmap::ArmorEffect::kInCombat) != 0;
            some_races += s.races != 0x1f;
        }
        ex::WornLive live;
        reader.weapon("WeaponA1", skin, false, true, "HumanMale", body, live);
        reader.weapon("WeaponA2", skin, true, true, "HumanMale", body, live);
        for (const ex::WornEffect& e : live.effects) {
            files.insert(e.file);
            if (!shows(e)) nothing.insert(e.file), ++empty;
            if (e.dyed) dyed.insert(e.file);
            ++bones[e.by == By::Step ? "(step)" : e.bone.empty() ? "nothing" : e.bone];
        }
    }
    std::printf("    %zu weapon skins glow, %zu leave steps, %zu effects in combat, %zu of some races; %zu files, %zu of them empty, %zu take dyes\n", glow,
                steps, in_combat, some_races, files.size(), nothing.size(), dyed.size());
    for (const auto& [b, n] : bones) std::printf("    on %s: %zu\n", b.c_str(), n);
    for (const uint32_t f : dyed) std::printf("    takes dyes: %u\n", f);
    for (const uint32_t f : nothing) std::printf("    empty: %u\n", f);
    CHECK(glow >= 240);
    CHECK(steps >= 160);
    CHECK(nothing.size() * 10 < files.size());
}

CM_TEST(left_behind_dat, twilight_and_bifrost) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    const std::vector<std::string> body = r.bones("NornFemale");
    WornReader reader(r.dat, true);
    for (const auto& [skin, foot, glow] : {std::array<uint32_t, 3>{4680, 339350, 218015}, {4683, 339355, 433193}}) {
        for (const bool in_hand : {true, false}) {
            ex::WornLive live;
            reader.weapon("WeaponA1", skin, false, in_hand, "NornFemale", body, live);
            size_t feet = 0, glows = 0;
            for (const ex::WornEffect& e : live.effects) {
                std::printf("    %u%s: %s %u on %s, when %d, %zu clips, stays %d\n", skin, in_hand ? "" : " put away", e.by == By::Step ? "step" : "glow", e.file,
                            e.bone.c_str(), e.when, e.clips.size(), e.stays);
                feet += e.by == By::Step && e.file == foot && e.stays && !e.clips.empty();
                glows += e.by == By::Worn && e.file == glow;
                if (e.file == 218015) {   // sparks, four mirrors of the night sky, which no sprite can show, and the mist
                    std::string said;
                    for (const ModelMaterialCPU& m : e.model->materials) {
                        const ex::SpriteColour s = ex::sprite_colour(m);
                        said += std::to_string(m.materialFile) + (s.whole ? " whole " : " ") + std::to_string(int(s.gain)) + ";";
                    }
                    CHECK_EQ(said, std::string("19092 2;339340 -1;339340 -1;339340 -1;339340 -1;20760 whole 2;"));
                }
                CHECK(shows(e));
                if (!in_hand) CHECK(!(e.when & cmap::ArmorEffect::kInCombat));
            }
            CHECK_EQ(feet, size_t(1));
            CHECK_EQ(glows, size_t(in_hand ? 1 : 0));
        }
    }
}

CM_TEST(left_behind_dat, every_emotes_effects_have_their_models) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    auto keep = std::shared_ptr<Gw2Dat>(&r.dat, [](Gw2Dat*) {});
    for (const char* race : {"HumanMale", "AsuraFemale", "CharrMale"}) {
        const std::vector<std::string> body = r.bones(race);
        // Every clip name of the race's own clips can be an emote's.
        const auto more = worn_more(keep, race, body, true);
        AssemblyOptions opt;
        opt.animations = true;
        ModelPreview m;
        const std::string name(race);
        const auto who = castlemist::test_worn::somebody(name.starts_with("Human") ? "Human" : name.starts_with("Asura") ? "Asura" : "Charr",
                                                         name.ends_with("Female") ? "Female" : "Male", {});
        const AssemblyReport rep = assemble_character_model(who, castlemist::test_ripper::real_dat(), m, opt);
        if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
        size_t clips = 0, effects = 0, empty = 0, lasting = 0;
        double slowest = 0;
        std::set<uint64_t> seen;
        std::set<std::string> lost;
        for (const uint64_t token : m.animClipTokens) {
            const uint64_t clip = token & ~ex::kClipEnd;
            if (!seen.insert(clip).second) continue;
            const auto from = std::chrono::steady_clock::now();
            const auto live = more->emote(clip);
            const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
            slowest = std::max(slowest, took);
            if (!live) continue;
            if (took > 60) {
                std::printf("    %s: %.0f ms;", castlemist::model::detokenizeName64(clip).c_str(), took);
                for (const ex::WornEffect& e : live->effects) std::printf(" %u", e.file);
                std::printf("\n");
            }
            CHECK(more->emote(clip) == live);
            ++clips;
            for (const ex::WornEffect& e : live->effects) {
                ++effects;
                empty += !shows(e);
                lasting += !e.once();
                CHECK(e.by == By::Emote && e.emote == clip);
                if (e.at && e.bone.empty()) lost.insert(castlemist::model::detokenizeName64(e.at));
            }
        }
        std::printf("    %s: %zu clips, %zu of them with %zu effects (%zu as long as the emote, %zu empty); the slowest read %.0f ms\n", race, m.animClips.size(),
                    clips, effects, lasting, empty, slowest);
        for (const std::string& l : lost) std::printf("    no bone %s\n", l.c_str());
        for (const char* n : {"ugefirebreat", "ugahammer", "dgcgrasp"}) std::printf("    %s: %s\n", n, seen.count(tok(n)) ? "has it" : "has it not");
        CHECK(clips >= 20);
        CHECK(empty * 5 < effects);
    }
    // The dragon's breath: two models, once.
    const auto& fire = cmap::emote_effects(tok("ugefirebreat"));
    CHECK_EQ(fire.size(), size_t(2));
    std::set<uint32_t> of;
    for (const cmap::ShownEffect& s : fire) {
        of.insert(s.shows.file);
        CHECK(s.shows.when & cmap::ArmorEffect::kOnce);
    }
    CHECK((of == std::set<uint32_t>{67819, 602843}));
}

CM_TEST(left_behind_dat, the_steps_of_every_race) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    auto keep = std::shared_ptr<Gw2Dat>(&r.dat, [](Gw2Dat*) {});
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        for (const char* sex : {"Male", "Female"}) {
            AssemblyOptions opt;
            opt.animations = opt.live = true;
            opt.clip_prefixes = {"ugmwalk", "ugmrun", "ugmjog", "ugmidle"};
            ModelPreview m;
            const AssemblyReport rep = assemble_character_model(castlemist::test_worn::somebody(race, sex, {}), castlemist::test_ripper::real_dat(), m, opt);
            if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
            CHECK(m.live && m.live->more);
            const auto from = std::chrono::steady_clock::now();
            const auto steps = m.live->more->steps();
            const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
            CHECK(steps && steps->prints);
            size_t dust = 0;
            for (const ex::WornEffect& e : steps->effects) dust += e.by == By::Dust && shows(e) && e.stays;
            CHECK_EQ(dust, size_t(6));
            for (const ex::WornEffect& e : steps->effects)
                for (const ParticleCloudCPU& c : e.model->clouds) {
                    const ex::SpriteLaw& law = e.model->materials.at(c.materialIndex).spriteLaw;
                    if (law.known && !law.tint) continue;   // its shader takes no colour from the particle
                    for (const uint32_t i : c.emitterIndices) {   // no red splash: red is an opacity there
                        const float* k = e.model->emitters[i].colorBegin[0];
                        const auto& law = e.model->materials.at(c.materialIndex).spriteLaw;
                        const float white[4] = {1, 1, 1, 1};
                        const std::array<float, 4> drawn = law.known ? law.apply(white, k) : std::array<float, 4>{k[0], k[1], k[2], k[3]};
                        CHECK(drawn[0] == 0 || drawn[1] > 0.3f * drawn[0]);
                    }
                }
            std::printf("    %s %s: steps read in %.0f ms\n", race, sex, took);
            std::vector<castlemist::granny::PoseBone> rig;
            for (const ModelJoint& j : m.joints) {
                auto& b = rig.emplace_back();
                b.name = j.name.c_str();
                b.parent = j.parent;
                b.localPos = j.localPos;
                b.localQuat = j.localQuat;
                b.localScale = j.localScale;
                b.invWorld = j.invWorld;
            }
            size_t walks = 0;
            for (const auto& c : m.animClips) {
                if (!(c.moveSpeed > 1) || c.marks.empty()) continue;
                const auto v = ex::ground_velocity(c, rig);
                const float n = std::hypot(v[0], v[1]);
                ex::Trail trail;
                trail.set(steps);
                std::vector<castlemist::granny::PoseXform> pose;
                float t = 0;
                size_t most = 0;
                double worst = 0;
                for (int i = 0; i < 600; ++i) {
                    t = std::fmod(t + 1 / 60.0f, c.duration);
                    castlemist::granny::composePose(rig, &c, t, pose);
                    const std::vector<ex::TrailClip> playing{{&c, t, 1}};
                    ex::Trail::Now now;
                    now.seconds = 1 / 60.0;
                    now.playing = &playing;
                    now.rig = &rig;
                    now.pose = &pose;
                    now.ground = ex::StepGround::Sand;
                    trail.step(now);
                    most = std::max(most, trail.left().size());
                    for (const auto& p : trail.prints()) worst = std::max(worst, std::fabs(double(p.at[2])));
                }
                std::printf("      %s: speed %.0f, ground %.0f %.0f; %zu prints, %zu puffs at once\n", c.name.c_str(), c.moveSpeed, v[0], v[1], trail.prints().size(), most);
                if (trail.prints().size() < 12) {
                    std::printf("        %.2f s:", c.duration);
                    for (const auto& k : c.marks) std::printf(" %s %.3f", castlemist::model::detokenizeName64(k.token).c_str(), k.at);
                    std::printf("\n");
                }
                CHECK_NEAR(n, c.moveSpeed, 1);
                CHECK(trail.prints().size() >= 4);
                CHECK(most >= 1);
                CHECK(worst < 1);
                ++walks;
            }
            CHECK(walks >= 2);
        }
}

CM_TEST(left_behind_dat, a_glow_in_its_dyes) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    const std::vector<std::string> body = r.bones("HumanMale");
    WornReader reader(r.dat, true);
    ShaderUniforms red = manifest_dye_uniforms({}), blue = red;
    for (size_t ch = 0; ch < 4; ++ch)
        for (size_t row = 0; row < 3; ++row) {
            red[kDyeUniforms[ch][row]] = {0, 0, 0, row == 0 ? 0.9f : 0.1f};
            blue[kDyeUniforms[ch][row]] = {0, 0, 0, row == 2 ? 0.9f : 0.1f};
        }
    std::set<uint32_t> take;
    for (const cmap::ArmorSkinFacts& s : cmap::armor_skins()) {
        const auto& effects = cmap::armor_effects(s.skin_id);
        if (effects.empty()) continue;
        ex::WornLive a, b;
        reader.effects("Coat", effects, body, red, a);
        reader.effects("Coat", effects, body, blue, b);
        CHECK_EQ(a.effects.size(), b.effects.size());
        for (size_t i = 0; i < a.effects.size() && i < b.effects.size(); ++i) {
            CHECK_EQ(a.effects[i].dyed != 0, takes_dyes(*a.effects[i].model));
            if (!a.effects[i].dyed) {
                CHECK(a.effects[i].model == b.effects[i].model);
                continue;
            }
            CHECK(ex::same_effect(a.effects[i], b.effects[i]) && a.effects[i].dyed != b.effects[i].dyed);
            double sums[2][3]{};
            size_t k = 0;
            for (const auto* m : {a.effects[i].model.get(), b.effects[i].model.get()}) {
                for (const auto& e : m->emitters)
                    for (int c = 0; c < 3; ++c) sums[k][c] += e.colorBegin[0][c] + e.colorEnd[0][c];
                ++k;
            }
            if (take.insert(a.effects[i].file).second)
                std::printf("    %u (skin %u): in red %.1f %.1f %.1f, in blue %.1f %.1f %.1f\n", a.effects[i].file, s.skin_id, sums[0][0], sums[0][1], sums[0][2],
                            sums[1][0], sums[1][1], sums[1][2]);
            CHECK(sums[0][0] > sums[1][0] && sums[1][2] > sums[0][2]);
        }
    }
    CHECK((take == std::set<uint32_t>{1701048, 2063399}));
}

// Weapons with a glow and footprints, armor that lives, an emote's clip: a file of the character is what it was.
CM_TEST(left_behind_dat, a_file_has_none_of_it) {
    Real r;
    const castlemist::test_worn::ContentMap map(r.dat);
    const auto dir = std::filesystem::temp_directory_path() / "cm_left_behind";
    std::filesystem::create_directories(dir);
    auto who = castlemist::test_worn::somebody("Human", "Female", {7250, 6487});
    who.pieces.push_back(weapon(4680, "WeaponA1"));
    std::vector<std::string> files;
    for (const bool live : {false, true}) {
        AssemblyOptions opt;
        opt.hide_covered_body = true;
        opt.animations = true;
        opt.clip_prefixes = {"ugmrun", "ugefirebreat"};
        opt.live = live;
        opt.weapons = WeaponPlacement::Hands;
        ModelPreview m;
        const AssemblyReport rep = assemble_character_model(who, castlemist::test_ripper::real_dat(), m, opt);
        if (!rep.ok) ::castlemist::test::fail(__FILE__, __LINE__, rep.error);
        CHECK_EQ(m.live != nullptr, live);
        if (live) {
            size_t glow = 0, step = 0;
            for (const ex::WornEffect& e : m.live->effects) glow += e.file == 218015, step += e.by == By::Step;
            CHECK_EQ(glow, size_t(1));
            CHECK_EQ(step, size_t(1));
        }
        const auto file = dir / "who.glb";
        std::string err;
        CHECK(write_character_glb(m, file.string(), opt, &err));
        std::ifstream in(file, std::ios::binary);
        files.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::printf("    %zu bytes\n", files[0].size());
    CHECK(files[0].size() > 100000);
    CHECK(files[0] == files[1]);
}
