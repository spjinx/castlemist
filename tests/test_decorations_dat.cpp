/// @file
/// @brief Real-data checks for homestead and guild hall decorations: the two lists, and over every
///        piece what its states change. Needs Gw2.dat (GW2_TEST_DAT) and the struct template.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/clip_material_anim.h"
#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/native/granny_pose.hpp"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/world/anim.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/piece_sounds.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace cs = castlemist::cschema;
namespace ex = castlemist::extract;
namespace w = castlemist::world;

namespace {

Gw2Dat& archive() {
    static Gw2Dat dat;
    static bool open = false;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    if (!open) load_dat_file(dat, path);
    open = true;
    return dat;
}

const cs::DecorationTable& table() {
    static const cs::DecorationTable t = w::read_decoration_table(archive());
    return t;
}

/// What the end of a state's last clip shows, to compare states by.
struct Look {
    std::vector<int> hidden;
    std::vector<castlemist::granny::PoseXform> pose;
    std::map<std::pair<uint32_t, uint32_t>, std::array<float, 4>> materials;   ///< material and constant, or UV set
    std::set<uint64_t> hiddenBones;                                             ///< emitters and lights hang on them
};

Look look_at(const ModelPreview& m, uint64_t token, int clip, bool end) {
    Look l;
    l.hidden = castlemist::exportgltf::placed_hidden_parts(m, token);
    std::vector<castlemist::granny::PoseBone> bones(m.joints.size());
    for (size_t j = 0; j < bones.size(); ++j)
        bones[j] = {m.joints[j].name.c_str(), m.joints[j].parent, m.joints[j].localPos, m.joints[j].localQuat, m.joints[j].localScale, m.joints[j].invWorld};
    if (clip < 0) {
        castlemist::granny::composePose(bones, nullptr, 0, l.pose, nullptr);
        return l;
    }
    const auto c = static_cast<size_t>(clip);
    const float t = end ? std::nextafter(m.animClips[c].duration, 0.0f) : 0.0f;
    const auto tracks = castlemist::granny::trackIndexByName(m.animClips[c]);
    castlemist::granny::composePose(bones, &m.animClips[c], t, l.pose, &tracks);
    if (c < m.animClipConsts.size())
        for (const ModelMatConstAnimCPU& k : m.animClipConsts[c])
            ex::sample_clip_track(k.hasTrack, k.curve, k.initial, t, l.materials[{k.materialId, k.constToken}].data());
    if (c < m.animClipUvs.size())
        for (const ModelUvAnimCPU& k : m.animClipUvs[c])
            ex::sample_clip_track(k.hasTrack, k.curve, k.initial, t, l.materials[{UINT32_MAX - k.uvAnimId, k.type}].data());
    if (c < m.animClipVis.size())
        for (const auto& [bone, keys] : m.animClipVis[c])
            if (!ex::visible_at(keys, t)) l.hiddenBones.insert(bone);
    return l;
}

bool same_pose(const Look& a, const Look& b) {
    for (size_t j = 0; j < a.pose.size() && j < b.pose.size(); ++j) {
        for (int k = 0; k < 3; ++k)
            if (std::fabs(a.pose[j].pos[k] - b.pose[j].pos[k]) > 0.25f) return false;
        for (int k = 0; k < 9; ++k)
            if (std::fabs(a.pose[j].lin[k] - b.pose[j].lin[k]) > 0.02f) return false;
    }
    return true;
}

bool same_materials(const Look& a, const Look& b) {
    for (const auto& [key, v] : a.materials) {
        const auto o = b.materials.find(key);
        if (o == b.materials.end()) continue;
        for (int k = 0; k < 4; ++k)
            if (std::fabs(v[static_cast<size_t>(k)] - o->second[static_cast<size_t>(k)]) > 0.02f) return false;
    }
    return true;
}

struct Piece {
    uint32_t model = 0;
    bool loaded = false, dyed = false, ownClip = false, ownWhole = false;
    size_t states = 0, hiddenSets = 0;
    bool onOff = false, openClose = false;
    bool parts = false, bones = false, materials = false, effects = false;   ///< what differs between two of its states
    bool hasEffects = false, hasLights = false;
    bool restBones = false, restMaterials = false, restEmitters = false, rest = false, restEnds = false;
};

/// The rest clip, whole or in parts.
int rest_clip(const ModelPreview& m) {
    const auto c = w::resolve_prop_sequence(m.animClipTokens, castlemist::model::tokenizeBoneName("zeropose"));
    return c.empty() ? -1 : c.back();
}

Piece read_piece(Gw2Dat& dat, const cs::Decoration& d) {
    Piece p;
    p.model = d.model;
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, d.model, false);
    if (!m) return p;
    p.loaded = !m->meshes.empty() || m->hasEffects();
    p.dyed = castlemist::ripper::has_shader_dyes(*m);
    p.ownClip = d.clip != 0;
    p.ownWhole = !w::resolve_prop_sequence(m->animClipTokens, d.clip).empty();
    p.hasEffects = !m->emitters.empty() || !m->lightning.empty();
    p.hasLights = !m->effectLights.empty();
    const std::vector<ex::GadgetState> states = ex::gadget_states(*m);
    p.states = states.size();
    std::set<std::string> words;
    std::set<std::vector<int>> sets;
    std::vector<Look> looks;
    for (const ex::GadgetState& s : states) {
        words.insert(s.words);
        looks.push_back(look_at(*m, s.token, s.loop, !s.repeat));
        sets.insert(looks.back().hidden);
    }
    p.onOff = words.count("On") && words.count("Off");
    p.openClose = words.count("Open") && words.count("Closed");
    p.hiddenSets = sets.size();
    std::set<uint64_t> effectBones;
    for (const auto& e : m->emitters)
        if (e.boneJoint >= 0) effectBones.insert(castlemist::model::tokenizeBoneName(m->joints[static_cast<size_t>(e.boneJoint)].name));
    for (const auto& e : m->effectLights)
        if (e.boneJoint >= 0) effectBones.insert(castlemist::model::tokenizeBoneName(m->joints[static_cast<size_t>(e.boneJoint)].name));
    for (size_t a = 0; a < looks.size(); ++a)
        for (size_t b = a + 1; b < looks.size(); ++b) {
            p.parts |= looks[a].hidden != looks[b].hidden;
            p.bones |= !same_pose(looks[a], looks[b]);
            p.materials |= !same_materials(looks[a], looks[b]);
            for (const uint64_t bone : effectBones) p.effects |= looks[a].hiddenBones.count(bone) != looks[b].hiddenBones.count(bone);
        }
    if (const int r = rest_clip(*m); r >= 0) {
        p.rest = true;
        const float length = m->animClips[static_cast<size_t>(r)].duration;
        for (const float part : {0.13f, 0.29f, 0.47f, 0.61f, 0.83f, 1.0f}) {
            for (const auto& t : m->animClips[static_cast<size_t>(r)].tracks) {
                float u[4] = {0, 0, 0, 1}, v[4] = {0, 0, 0, 1};
                castlemist::granny::sample(t.ori, 0, u, 4);
                castlemist::granny::sample(t.ori, length * part, v, 4);
                p.restBones |= std::fabs(u[0] * v[0] + u[1] * v[1] + u[2] * v[2] + u[3] * v[3]) < 0.9995f;
                castlemist::granny::sample(t.pos, 0, u, 3);
                castlemist::granny::sample(t.pos, length * part, v, 3);
                for (int k = 0; k < 3; ++k) p.restBones |= std::fabs(u[k] - v[k]) > 0.25f;
            }
        }
        const auto c = static_cast<size_t>(r);
        if (c < m->animClipConsts.size()) for (const auto& k : m->animClipConsts[c]) p.restMaterials |= k.hasTrack;
        if (c < m->animClipUvs.size()) for (const auto& k : m->animClipUvs[c]) p.restMaterials |= k.hasTrack;
        if (p.restBones)
            for (const auto& e : m->emitters)
                p.restEmitters |= e.boneJoint >= 0;
        p.restEnds = ex::clip_ends_as_it_began(*m, c);
    }
    return p;
}

} // namespace

CM_TEST(decorations_dat, the_two_lists) {
    const auto t0 = std::chrono::steady_clock::now();
    const cs::DecorationTable& t = table();
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    CHECK_EQ(t.error, std::string());
    size_t sound[2] = {}, clip = 0, other[2] = {}, bare[2] = {};
    for (int g = 0; g < 2; ++g)
        for (const auto& [id, d] : g ? t.guild : t.homestead) {
            sound[g] += d.sound != 0;
            clip += d.clip != 0;
            other[g] += d.own_model && d.own_model != d.model;
            bare[g] += d.model == 0;
            if (d.own_model != d.model && d.own_model) std::printf("    %s %u: own model %u, in the world %u\n", g ? "guild hall" : "homestead", id, d.own_model, d.model);
        }
    std::printf("    homestead %zu (%zu with sound, %zu with a clip, %zu with another model, %zu without), guild hall %zu (%zu, %zu, %zu), %zu doors, %.0f ms\n",
                t.homestead.size(), sound[0], clip, other[0], bare[0], t.guild.size(), sound[1], other[1], bare[1], t.doors.size(), ms);
    CHECK(t.homestead.size() >= 1300 && t.guild.size() >= 1100);
    CHECK(sound[0] >= 460 && clip >= 10);
    CHECK(t.find(false, 450) && t.find(false, 450)->model == 1769459);
    // The preview in the list is another file than what stands in the world.
    CHECK(t.find(false, 1066) && t.find(false, 1066)->model == 3729484);
    CHECK(t.find(false, 950) && t.find(false, 950)->model == 3695858);
    CHECK(t.door(3729528) && t.door(3729528)->dyes == (std::array<uint32_t, 4>{100, 62, 336, 1550}));
}

CM_TEST(decorations_dat, what_every_pieces_states_change) {
    Gw2Dat& dat = archive();
    const cs::DecorationTable& t = table();
    const bool verbose = std::getenv("CM_TEST_VERBOSE") != nullptr;
    for (int g = 0; g < 2; ++g) {
        std::vector<const cs::Decoration*> all;
        for (const auto& [id, d] : g ? t.guild : t.homestead) all.push_back(&d);
        std::ranges::sort(all, {}, &cs::Decoration::id);
        std::vector<Piece> pieces(all.size());
        std::atomic<size_t> next{0};
        {
            std::vector<std::jthread> threads;
            for (int i = 0; i < 8; ++i)
                threads.emplace_back([&] {
                    for (size_t k; (k = next++) < all.size();) try {
                            pieces[k] = read_piece(dat, *all[k]);
                        } catch (const std::exception&) {
                        }
                });
        }
        std::map<std::string, size_t> n;
        std::map<size_t, size_t> sets;
        for (size_t k = 0; k < all.size(); ++k) {
            const Piece& p = pieces[k];
            const auto count = [&](const char* what, bool is) { n[what] += is; };
            count("loaded", p.loaded);
            count("dyed in the shader", p.dyed);
            count("own clip", p.ownClip), count("own clip found", p.ownClip && p.ownWhole);
            count("states", p.states >= 2), count("states: on and off", p.onOff), count("states: open and closed", p.openClose);
            const bool s = p.states >= 2;
            count("states change parts", s && p.parts), count("states change bones", s && p.bones);
            count("states change materials", s && p.materials), count("states change materials only", s && p.materials && !p.parts && !p.bones && !p.effects);
            count("states change effects", s && p.effects), count("states change nothing seen", s && !p.materials && !p.parts && !p.bones && !p.effects);
            count("rest clip", p.rest), count("rest moves bones", p.restBones), count("rest moves only materials", p.restMaterials && !p.restBones);
            count("rest moves, with particles", p.restBones && p.restEmitters), count("rest does not close", p.restBones && !p.restEnds);
            if (s) ++sets[p.hiddenSets];
            if (verbose && (s || p.dyed || p.restBones || p.restMaterials || !p.loaded))
                std::printf("@ %d %u %u loaded=%d dyed=%d clip=%d states=%zu sets=%zu onoff=%d open=%d parts=%d bones=%d mat=%d fx=%d emit=%d light=%d rest=%d%d%d\n", g, all[k]->id,
                            p.model, p.loaded, p.dyed, p.ownClip, p.states, p.hiddenSets, p.onOff, p.openClose, p.parts, p.bones, p.materials, p.effects, p.hasEffects, p.hasLights,
                            p.rest, p.restBones, p.restMaterials);
        }
        std::printf("    %s, %zu pieces:\n", g ? "guild hall" : "homestead", all.size());
        for (const auto& [what, count] : n) std::printf("      %5zu %s\n", count, what.c_str());
        for (const auto& [count, models] : sets) std::printf("      %5zu pieces with %zu sets of shown parts\n", models, count);
        CHECK(n["loaded"] + 10 >= all.size());
        CHECK_EQ(n["own clip"], n["own clip found"]);
    }
}

// Which pieces keep sounding, by the scripts their gadgets name, in at least one of their states.
CM_TEST(decorations_dat, how_many_pieces_keep_sounding) {
    Gw2Dat& dat = archive();
    const cs::DecorationTable& t = table();
    const auto read = [&](uint32_t f) { return w::read_file_bytes(dat, f).value_or(std::vector<uint8_t>()); };
    for (const bool guild : {false, true}) {
        std::map<uint32_t, bool> lasts;   // by script: many pieces share one
        size_t named = 0, some = 0;
        for (const auto& [id, d] : guild ? t.guild : t.homestead) {
            if (!d.sound) continue;
            ++named;
            const auto [it, fresh] = lasts.try_emplace(d.sound, false);
            if (fresh) {
                const std::vector<uint8_t> bytes = read(d.sound);
                const auto view = ex::read_sound_script(bytes, *castlemist::tpl::get());
                const auto shared = ex::read_shared_scripts(view, bytes, read, *castlemist::tpl::get(), true);
                std::vector<std::pair<uint32_t, const ex::SoundScriptView*>> others;
                for (const auto& o : shared) others.emplace_back(o.from.fileId, &o.view);
                const w::PieceSounds p = w::piece_sounds(view, ex::sound_run_set(view, others));
                it->second = !p.always.empty() || std::ranges::any_of(p.byClip, [](const auto& c) { return !c.second.empty(); });
            }
            some += it->second;
        }
        std::printf("    %s: %zu pieces name a script (%zu of them), %zu keep sounding in some state\n", guild ? "guild hall" : "homestead", named,
                    lasts.size(), some);
        CHECK(some * 10 >= named * 7);
    }
}
