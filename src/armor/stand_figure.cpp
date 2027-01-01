#include "castlemist/armor/stand_figure.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

#include "castlemist/native/gw2model_types.hpp"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/saved_look.h"
#include "castlemist/ripper/skeleton_merge.h"
#include "castlemist/ripper/thumbnail.h"

namespace castlemist::armor {
namespace {

using cmap::SkinFacts;
using Mat3 = std::array<std::array<float, 3>, 3>;

/// Column vectors: p' = m p + t.
struct Affine {
    Mat3 m{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    std::array<float, 3> t{};
};

std::array<float, 3> turned(const Mat3& m, const std::array<float, 3>& v) {
    std::array<float, 3> o{};
    for (size_t r = 0; r < 3; ++r) o[r] = m[r][0] * v[0] + m[r][1] * v[1] + m[r][2] * v[2];
    return o;
}
Affine operator*(const Affine& a, const Affine& b) {
    Affine o;
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) o.m[r][c] = a.m[r][0] * b.m[0][c] + a.m[r][1] * b.m[1][c] + a.m[r][2] * b.m[2][c];
    o.t = turned(a.m, b.t);
    for (size_t r = 0; r < 3; ++r) o.t[r] += a.t[r];
    return o;
}
float det(const Mat3& m) {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}
/// The other way round; as it is where there is no way back.
Affine inverse(const Affine& a) {
    const float d = det(a.m);
    if (!(std::fabs(d) > 1e-9f)) return {};
    Affine o;
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) {
            const size_t r1 = (c + 1) % 3, r2 = (c + 2) % 3, c1 = (r + 1) % 3, c2 = (r + 2) % 3;
            o.m[r][c] = (a.m[r1][c1] * a.m[r2][c2] - a.m[r1][c2] * a.m[r2][c1]) / d;
        }
    o.t = turned(o.m, a.t);
    for (float& v : o.t) v = -v;
    return o;
}

/// Model -> the joint named @p name (without its "actionpoint:"); nothing moved where there is none.
Affine to_joint(const ModelPreview& m, const char* name) {
    const uint64_t want = model::tokenizeBoneName(name);
    for (const ModelJoint& j : m.joints) {
        if (model::tokenizeBoneName(j.name) != want) continue;
        Affine a;   // invWorld is for row vectors
        for (size_t r = 0; r < 3; ++r) {
            for (size_t c = 0; c < 3; ++c) a.m[r][c] = j.invWorld[c * 4 + r];
            a.t[r] = j.invWorld[12 + r];
        }
        return a;
    }
    return {};
}

void move_vertices(std::vector<GVertex>& vertices, const Affine& a) {
    const Affine back = inverse(a);
    const float side = det(a.m) < 0 ? -1.0f : 1.0f;
    const auto unit = [](std::array<float, 3> v) {
        const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        if (n > 1e-12f)
            for (float& x : v) x /= n;
        return v;
    };
    Mat3 normals{};   // the inverse, on its side
    for (size_t r = 0; r < 3; ++r)
        for (size_t c = 0; c < 3; ++c) normals[r][c] = back.m[c][r] * side;
    for (GVertex& v : vertices) {
        std::array<float, 3> p = turned(a.m, {v.px, v.py, v.pz});
        v.px = p[0] + a.t[0], v.py = p[1] + a.t[1], v.pz = p[2] + a.t[2];
        p = unit(turned(normals, {v.nx, v.ny, v.nz}));
        v.nx = p[0], v.ny = p[1], v.nz = p[2];
        p = unit(turned(a.m, {v.tx, v.ty, v.tz}));
        v.tx = p[0], v.ty = p[1], v.tz = p[2];
        p = unit(turned(a.m, {v.bx, v.by, v.bz}));
        v.bx = p[0], v.by = p[1], v.bz = p[2];
    }
}

/// No rig, no clips; where its middle is and how far it reaches.
void settle(ModelPreview& m) {
    m.joints.clear();
    m.hasAnimation = false;
    m.animationTokens.clear();
    m.animClips.clear();
    m.animClipBank.clear();
    m.animClipTokens.clear();
    m.animClipMoveSpeed.clear();
    m.animClipVis.clear();
    m.animClipConsts.clear();
    m.animClipUvs.clear();
    m.animClipEffectTracks.clear();
    m.lodOverride[0] = m.lodOverride[1] = 0;
    m.hasLodOverride = false;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (ModelMeshCPU& mesh : m.meshes) {
        mesh.hasSkin = false;
        mesh.visBone = 0;
        for (GVertex& v : mesh.vertices) {
            std::fill_n(v.bidx, 4, 0u);
            v.bwt[0] = 1;
            v.bwt[1] = v.bwt[2] = v.bwt[3] = 0;
            const float p[3] = {v.px, v.py, v.pz};
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        }
    }
    if (hi[0] < lo[0]) return;
    float r = 0;
    for (int k = 0; k < 3; ++k) {
        m.center[k] = (lo[k] + hi[k]) / 2;
        r += (hi[k] - lo[k]) * (hi[k] - lo[k]) / 4;
    }
    m.radius = std::sqrt(r);
}

constexpr Affine kNothing{};

/// The rotation of the game's three turns, by way of its quaternion.
Mat3 euler(float x, float y, float z) {
    const float sx = std::sin(x / 2), cx = std::cos(x / 2), sy = std::sin(y / 2), cy = std::cos(y / 2),
                sz = std::sin(z / 2), cz = std::cos(z / 2);
    const float qx = sz * sy * cx + cz * cy * sx, qy = sz * cy * sx - cz * sy * cx, qz = cz * sy * sx - sz * cy * cx,
                qw = cz * cy * cx + sz * sy * sx;
    return {{{1 - 2 * (qy * qy + qz * qz), 2 * (qx * qy - qz * qw), 2 * (qx * qz + qy * qw)},
             {2 * (qx * qy + qz * qw), 1 - 2 * (qx * qx + qz * qz), 2 * (qy * qz - qx * qw)},
             {2 * (qx * qz - qy * qw), 2 * (qy * qz + qx * qw), 1 - 2 * (qx * qx + qy * qy)}}};
}

struct ByHand {
    uint32_t skin;
    std::array<float, 3> at, turn;
};
constexpr ByHand kByHand[] = {{700, {}, {0.52f, 0, 0}},  {1947, {}, {0.52f, 0, 0}}, {3408, {}, {0.52f, 0, 0}},
                              {5179, {}, {0.52f, 0, 0}}, {5299, {}, {0.52f, 0, 0}}, {6913, {}, {0.52f, 0, 0}},
                              {8702, {}, {0.52f, 0, 0}}, {7151, {}, {-0.09f, 0, 0}}, {5606, {}, {-0.18f, 0, 0.5525f}},
                              {12422, {}, {-0.18f, 0, 0.5525f}}, {12989, {-18.9f, -33.3f, 31.0f}, {-1.81f, 0.67f, 1.03f}},
                              {3547, {}, {-0.36f, 0, 0}}, {12275, {}, {0.07f, 0, 0}}, {1207, {0, -6, 0}, {0, 0.26f, 0}}};

std::string dye_words(const std::array<uint16_t, 4>& dyes) {
    std::string s;
    for (const uint16_t d : dyes) {
        if (d <= look::kDyeRemover) continue;
        std::string name = ripper::color_name(d);
        if (name.empty()) name = "dye " + std::to_string(d);
        if ((", " + s + ", ").find(", " + name + ", ") != std::string::npos) continue;   // once each
        s += (s.empty() ? "" : ", ") + name;
    }
    return s;
}

std::string skin_words(const DressSource& skins, uint32_t id) {
    const auto skin = skins.skin ? skins.skin(id) : std::nullopt;
    return skin && !skin->name.empty() ? skin->name : "skin " + std::to_string(id);
}

}  // namespace

bool weapon_hold(uint8_t type, uint32_t skin, WeaponHold& out) {
    // By SkinFacts::part; 9 is no weapon of a player's, but the game has a place for it.
    static constexpr float kHeight[] = {-27, -60, -58, -48, -25, -36, -42, -25, -28, -11, -25,
                                        -27, -68, -27, -20, -28, -35, 0,   0,   -68, -25, -68};
    if (type >= std::size(kHeight) || type == 17 || type == 18) return false;
    Affine a;
    a.t = {type == 10 || type == 20 ? 8.0f : type == 15 ? 6.0f : 0.0f, 0, kHeight[type]};
    if (type == 10 || type == 20) a.m = {{{0, -1, 0}, {1, 0, 0}, {0, 0, 1}}};
    else if (type == 15) a.m = {{{0, 1, 0}, {1, 0, 0}, {0, 0, -1}}};
    else a.m = {{{0, 0, 1}, {1, 0, 0}, {0, 1, 0}}};
    for (const ByHand& h : kByHand) {
        if (h.skin != skin) continue;
        Affine turn;
        turn.m = euler(h.turn[0], h.turn[1], h.turn[2]);
        Affine only = a;
        only.t = {};
        a.m = (turn * only).m;
        for (size_t k = 0; k < 3; ++k) a.t[k] += h.at[k];
    }
    out.turn = a.m;
    out.at = a.t;
    return true;
}

void hold_weapon(ModelPreview& weapon, const ModelPreview& display, const WeaponHold& hold) {
    Affine h;
    h.m = hold.turn;
    h.t = hold.at;
    const Affine a = inverse(to_joint(display, "AttachPoint")) * h * to_joint(weapon, "RGripHand");
    for (ModelMeshCPU& mesh : weapon.meshes) move_vertices(mesh.vertices, a);
    settle(weapon);
}

void drop_wide_effects(ModelPreview& figure) {
    constexpr float kWide = 250;   // the tallest figure is about 125 high
    std::erase_if(figure.meshes, [&](const ModelMeshCPU& mesh) {
        if (mesh.materialIndex >= figure.materials.size() || !figure.materials[mesh.materialIndex].isEffect || mesh.vertices.empty()) return false;
        float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
        for (const GVertex& v : mesh.vertices) {
            const float p[3] = {v.px, v.py, v.pz};
            for (int k = 0; k < 3; ++k) lo[k] = std::min(lo[k], p[k]), hi[k] = std::max(hi[k], p[k]);
        }
        return std::max({hi[0] - lo[0], hi[1] - lo[1], hi[2] - lo[2]}) > kWide;
    });
}

void make_still(ModelPreview& figure, float height, const std::array<float, 3>& at) {
    Affine a = kNothing;
    for (size_t k = 0; k < 3; ++k) a.m[k][k] = height;
    a.t = at;
    for (ModelMeshCPU& mesh : figure.meshes) {
        mesh.vertices = shaped_vertices(mesh);
        mesh.morphs.clear();
        move_vertices(mesh.vertices, a);
    }
    settle(figure);
}

StandLook find_stand(const look::StandPayload& payload, const StandSource& source) {
    StandLook out;
    out.payload = payload;
    if (payload.kind == look::StandKind::Weapon && payload.weapon) {
        out.lines.emplace_back("Weapon", skin_words(source.skins, payload.weapon));
        const auto skin = source.skins.skin ? source.skins.skin(payload.weapon) : std::nullopt;
        WeaponHold hold;
        if (!skin || skin->files.empty()) out.notes.push_back("This weapon is not in your game files.");
        else if (skin->facts.type != SkinFacts::kWeapon || !weapon_hold(skin->facts.part, payload.weapon, hold))
            out.notes.push_back("This is no weapon a display can hold.");
        else out.weapon_file = skin->files.front(), out.weapon_type = skin->facts.part;
        return out;
    }
    if (payload.kind != look::StandKind::Armor) return out;
    out.lines.emplace_back("Figure", std::string(payload.look.race()) + ", " + (payload.look.female() ? "female" : "male"));
    for (const DressSlot& s : kDressSlots) {   // as every other list of what someone wears
        const auto at = std::find(look::kStandSlots.begin(), look::kStandSlots.end(), std::string_view(s.key));
        const size_t i = static_cast<size_t>(at - look::kStandSlots.begin());
        if (at == look::kStandSlots.end() || !payload.skins[i]) continue;
        const std::string dyes = dye_words(payload.dyes[i]);
        out.lines.emplace_back(s.label, skin_words(source.skins, payload.skins[i]) + (dyes.empty() ? "" : " (" + dyes + ")"));
    }
    const look::StandPose pose = look::stand_pose(payload.pose);
    out.lines.emplace_back("Pose", pose.known ? pose.name : "one Castlemist does not know");
    const composite::CompositeRace* race = source.comp ? source.comp->race(payload.look.race_key()) : nullptr;
    if (!race) {
        out.notes.push_back("This race is not in your game files.");
        return out;
    }
    ripper::LookLists lists;
    lists.race = race;
    if (source.sliders)
        for (const face::SliderSet& s : *source.sliders)
            if (s.race == payload.look.race_key()) lists.sliders = &s;
    std::vector<std::string> left_out;
    ripper::apply_saved_look(out.options, payload.look, lists, &left_out);
    for (const std::string& s : left_out)
        if (s != "the height") out.notes.push_back("Not shown: " + s + ".");   // a stand's figure has its height
    out.options.weapons = ripper::WeaponPlacement::None;
    out.options.hide_covered_body = true;
    out.options.animations = true;
    for (const char* name : {"statuesalute", "statuecheer", "statuerelax", "statueattack"})
        out.options.only_clips.push_back(model::tokenizeBoneName(look::stand_pose(name).clip));

    character::CharacterManifest bare;
    bare.race = payload.look.race();
    bare.gender = payload.look.gender();
    character::DressLook clothes;
    for (size_t i = 0; i < look::kStandSlots.size(); ++i) {
        if (!payload.skins[i]) continue;
        character::DressChange c;
        c.skin = payload.skins[i];
        for (size_t k = 0; k < 4; ++k) c.dyes[k] = payload.dyes[i][k] <= look::kDyeRemover ? character::kDyeAsWorn : payload.dyes[i][k];
        clothes.set(look::kStandSlots[i], c);
    }
    Dressed dressed = dress(bare, clothes, source.skins);
    out.manifest = std::move(dressed.manifest);
    out.notes.insert(out.notes.end(), dressed.notes.begin(), dressed.notes.end());
    return out;
}

StandBuilder::StandBuilder(std::string dat_path) : dat_path_(std::move(dat_path)) {}

std::shared_ptr<ModelPreview> StandBuilder::figure(const StandLook& look, std::string& why) {
    auto m = std::make_shared<ModelPreview>();
    const ripper::AssemblyReport r = composer_.compose(look.manifest, dat_path_, *m, look.options);
    if (!r.ok || m->meshes.empty()) {
        why = "The figure could not be built" + (r.error.empty() ? std::string(".") : ": " + r.error + ".");
        return nullptr;
    }
    const look::StandPose pose = look::stand_pose(look.payload.pose);
    const uint64_t clip = model::tokenizeBoneName(pose.clip);
    const auto at = std::find(m->animClipTokens.begin(), m->animClipTokens.end(), clip);
    if (at != m->animClipTokens.end()) ripper::pose_at_rest(*m, m->animClips[static_cast<size_t>(at - m->animClipTokens.begin())], 0.0f);
    else why = "Its pose was not found, so it stands as the model is made.";
    drop_wide_effects(*m);
    make_still(*m, look.payload.look.height(), pose.at);
    ripper::glow_into_diffuse(*m);
    return m;
}

bool builds_before(const StandLook& a, const StandLook& b) {
    const auto key = [](const StandLook& s) {
        return std::tuple(s.weapon_file == 0, s.payload.look.race_key(), s.options.physique, s.options.skin_style, s.payload.skins);
    };
    return key(a) < key(b);
}

}  // namespace castlemist::armor
