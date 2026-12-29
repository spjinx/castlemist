#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/armor_preview.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/extract/back_item.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/see_through.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/dye.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/infusion.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/research.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/ripper/skeleton_merge.h"
#include "castlemist/ripper/thumbnail.h"
#include "castlemist/ripper/vrchat.h"
#include "castlemist/ripper/weld.h"
#include "internal.h"

namespace castlemist::ripper {
namespace {

namespace fs = std::filesystem;
using nlohmann::json;
using character::CharacterManifest;
using character::ManifestPiece;

constexpr int kAtlas = 1024;

// One composite-backed part of the character (body, head or armor).
struct Part {
    std::string name;
    const composite::CompositeFileData* fd = nullptr;
    const ManifestPiece* piece = nullptr;  // dyes come from here (armor only)
    bool keep_mesh = true;                 // false: texture into the atlas only
    bool skin_meshes_are_part = false;     // body parts: their "skin" meshes ARE the part
    std::string hidden_reason;
    bool uv_discard = false;               // under armor, but kept: its meshes are marked uvDiscarded
    bool scalp_only = false;               // hair under a helm: keep its skin (scalp) meshes, drop the strands
    int pattern_slot = -1;                 // which mask of a skin pattern is this part's (chest 0, face 1, ...)
    std::vector<std::string> covered_by;   // a bare part: the worn slots that cover it in game
    std::string hidden_by;                 // an armor piece another one hides: that one's slot
    bool undergarment = false;             // the race's underwear: own colours, no skin tint
};

/// AssemblyOptions::cancel is set; @p rep then says so.
bool stopped(const AssemblyOptions& opt, AssemblyReport* rep = nullptr) {
    if (!opt.cancel || !opt.cancel->load()) return false;
    if (rep) rep->error = "export cancelled";
    return true;
}

bool is_armor(const ManifestPiece& p) {
    return p.skin_type == "Armor" || (p.skin_type.empty() && !p.weight_class.empty());
}

bool aquatic(const std::string& slot) { return slot.find("Aquatic") != std::string::npos; }

/// A mesh drawn with a texture of its own rather than the character atlas (an armour piece's effect mesh).
using detail::own_texture;

/// A mesh on an armour piece's glowing material ("Glow": it samples the atlas and lights it).
bool glow_material(const ModelPreview& m, const ModelMeshCPU& mesh) {
    if (mesh.materialIndex >= m.materials.size()) return false;
    std::string n = m.materials[mesh.materialIndex].materialName;
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return std::tolower(c); });
    return n.find("glow") != std::string::npos;
}

/// The hideFlags bit of the bare chest; feet, hands and legs follow (atlas.h).
constexpr uint32_t kHideFlagChest = 0x800;

const ManifestPiece* find_slot(const CharacterManifest& m, const std::string& slot) {
    for (const ManifestPiece& p : m.pieces)
        if (p.slot == slot && p.status != character::PieceStatus::NoSkin) return &p;
    return nullptr;
}

// Weapon stow joint -> the race skeleton's holster joint.
struct AttachPair {
    const char* weapon;
    const char* body;
};
constexpr AttachPair kStow[] = {{"actionpoint:RStowBack", "actionpoint:RHolsterBack"},
                                {"actionpoint:LStowBack", "actionpoint:LHolsterBack"},
                                {"actionpoint:RStowHip", "actionpoint:RHolsterHip"},
                                {"actionpoint:LStowHip", "actionpoint:LHolsterHip"}};
constexpr AttachPair kBackStow{"actionpoint:CStowBack", "actionpoint:CHolsterBack"};
constexpr AttachPair kRightHand{"actionpoint:RGripHand", "actionpoint:RightHand"};
constexpr AttachPair kLeftHand{"actionpoint:LGripHand", "actionpoint:LeftHand"};

bool has_joint(const ModelPreview& m, const char* name) {
    return std::any_of(m.joints.begin(), m.joints.end(), [&](const ModelJoint& j) { return j.name == name; });
}

// Where the back item goes (extract/back_item.h).
BackPlace place_of_back(const ModelPreview& back, const ModelPreview& body) {
    std::vector<BackJoint> joints(back.joints.size());
    for (size_t i = 0; i < joints.size(); ++i) joints[i] = {back.joints[i].name, back.joints[i].parent < 0};
    for (const ModelMeshCPU& mesh : back.meshes)
        for (const GVertex& v : mesh.vertices)
            for (int k = 0; k < 4; ++k)
                if (v.bwt[k] > 0 && v.bidx[k] < joints.size()) joints[v.bidx[k]].weighted = true;
    return back_place(joints, [&](std::string_view name) { return has_joint(body, std::string(name).c_str()); });
}

// Cloth on guessed bones (detail::add_cloth_meshes): one warning per part, however many outputs.
void note_guessed_cloth(AssemblyReport& rep, const std::string& part, const ModelPreview& m) {
    const size_t pieces = detail::guessed_cloth(m);
    if (!pieces) return;
    std::string w = detail::guessed_cloth_warning(part, pieces);
    if (std::find(rep.warnings.begin(), rep.warnings.end(), w) == rep.warnings.end()) rep.warnings.push_back(std::move(w));
}

std::string sanitize(std::string s) {
    for (char& c : s)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_')) c = '_';
    return s.empty() ? "piece" : s;
}

fs::path from_utf8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

std::string to_utf8(const fs::path& p) {
    std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// The open dat, the Composite and the character's race, shared by every output.
struct Context {
    Gw2Dat dat;
    composite::Composite comp;
    const composite::CompositeRace* race = nullptr;
    std::string race_key;
    ModelPreview skeleton;  // the race skeleton alone (no meshes), seeding every output

    // Every weapon of the kit, loaded once and placed once for all outputs (so
    // separate files don't stack two weapons on one holster).
    struct Weapon {
        const ManifestPiece* piece = nullptr;
        std::optional<ModelPreview> model;
        std::optional<AttachPair> at;
        std::string shares;  // the earlier slot already on that holster
    };
    std::map<std::string, Weapon> weapons;

    // Thumbnails (one look, many builds): bare parts' baked textures by token.
    std::map<uint64_t, std::optional<detail::BakedTextures>> preview_bakes;

    // Parts' models by fileId: thumbnails rebuild the same head many times.
    // @p surfaces: with its see-through surfaces. A bare part's are never shown, and cost time.
    std::map<uint32_t, std::optional<ModelPreview>> models;
    std::set<uint32_t> surfaced;   // the ones in `models` that have theirs
    std::optional<ModelPreview> model(uint32_t file_id, bool surfaces) {
        auto it = models.find(file_id);
        if (it == models.end()) it = models.emplace(file_id, load(file_id, false)).first;
        models_used[file_id] = build_no;
        if (surfaces && it->second && !surfaced.count(file_id)) {
            castlemist::extract::bake_surfaces(*it->second, nullptr, nullptr, stop);
            if (!stop || !stop()) surfaced.insert(file_id);
        }
        return it->second;
    }
    std::function<bool()> stop;   // AssemblyOptions::cancel
    void stop_with(const AssemblyOptions& opt) {
        stop = {};
        if (opt.cancel) stop = [cancel = opt.cancel] { return cancel->load(); };
    }
    castlemist::extract::SurfaceCache surfaces;   // with `keep`: what keep_see_through made
    // CharacterComposer: what was read and baked stays for the next build of the same character.
    bool keep = false;
    unsigned build_no = 0;
    std::map<uint32_t, unsigned> models_used;
    struct Bake {
        std::optional<detail::BakedTextures> tex;
        unsigned used = 0;
    };
    std::map<std::string, Bake> bakes;   // by bake_key()
    struct Texture {
        ModelTextureCPU tex;
        bool ok = false;
        unsigned used = 0;
    };
    std::map<uint32_t, Texture> textures;
    std::optional<ModelPreview> fetch(uint32_t file_id) { return keep ? model(file_id, true) : load(file_id, true); }
    bool decode(uint32_t file_id, ModelTextureCPU& out) {
        if (!keep) return decode_texture_full(dat, file_id, out);
        Texture& t = textures[file_id];
        if (!t.used) t.ok = decode_texture_full(dat, file_id, t.tex);
        t.used = build_no;
        if (t.ok) out = t.tex;
        return t.ok;
    }
    std::optional<detail::BakedTextures> bake(const composite::CompositeFileData& fd,
                                              const std::vector<character::ManifestDye>& dyes,
                                              const std::optional<ColorMatrix>& skin);
    void drop_unused();

    bool game_materials = false;  // AssemblyOptions::game_materials
    std::shared_ptr<const FaceRig> face;  // AssemblyOptions::face_morphs: the race's sliders
    std::optional<ModelPreview> load(uint32_t file_id, bool with_surfaces) {
        std::optional<ModelPreview> m = detail::load_model(dat, file_id, with_surfaces, stop, face != nullptr);
        if (m && face) keep_face_shapes(*m, face.get());
        if (m && !game_materials) m->gameMaterials.clear();
        return m;
    }

    // The race it shares pieces from (variantRefRace: AsuraFemale -> AsuraMale, CharrFemale -> CharrMale).
    const composite::CompositeRace* shared = nullptr;

    // What changed the bind pose under the clips where the clips could not follow within the
    // contract's tolerance (clip_rebase.h; clip_bind_warning).
    std::vector<std::string> clip_bind_changes;

    // Its own piece first, then the shared race's.
    const composite::CompositeFileData* entry(uint64_t token) const {
        if (auto it = race->file_data.find(token); it != race->file_data.end()) return &it->second;
        if (shared)
            if (auto it = shared->file_data.find(token); it != shared->file_data.end()) return &it->second;
        return nullptr;
    }
};

// Everything detail::bake_part() reads, as bytes.
std::string bake_key(const composite::CompositeFileData& fd, const std::vector<character::ManifestDye>& dyes,
                     const std::optional<ColorMatrix>& skin) {
    std::string key;
    const auto put = [&key](const auto& v) { key.append(reinterpret_cast<const char*>(&v), sizeof v); };
    put(fd.texture_base);
    put(fd.texture_normal);
    for (uint32_t m : fd.mask_dye) put(m);
    for (const character::ManifestDye& d : dyes) {
        if (!d.shift) continue;
        put(d.slot);
        for (float x : {d.shift->brightness, d.shift->contrast, d.shift->hue, d.shift->saturation, d.shift->lightness}) put(x);
    }
    if (skin) {
        key += 's';
        put(*skin);
    }
    return key;
}

std::optional<detail::BakedTextures> Context::bake(const composite::CompositeFileData& fd,
                                                   const std::vector<character::ManifestDye>& dyes,
                                                   const std::optional<ColorMatrix>& skin) {
    if (!keep) return detail::bake_part(dat, fd, dyes, skin);
    Bake& b = bakes[bake_key(fd, dyes, skin)];
    if (!b.used) b.tex = detail::bake_part(dat, fd, dyes, skin);
    b.used = build_no;
    return b.tex;
}

// What the last two builds did not use: a piece put back at once is still there.
void Context::drop_unused() {
    const auto old = [this](unsigned used) { return used + 2 <= build_no; };
    std::erase_if(models, [&](const auto& m) { return old(models_used[m.first]); });
    std::erase_if(surfaced, [&](uint32_t id) { return !models.count(id); });
    surfaces.drop_unused();
    std::erase_if(models_used, [&](const auto& m) { return old(m.second); });
    std::erase_if(bakes, [&](const auto& b) { return old(b.second.used); });
    std::erase_if(textures, [&](const auto& t) { return old(t.second.used); });
}

// Loads every weapon of the kit and gives each its attach point: the active
// set in the hands when asked, the rest spread over the holsters.
void plan_weapons(Context& ctx, const CharacterManifest& manifest, const AssemblyOptions& opt) {
    std::vector<std::string> stowed_slots;
    std::vector<std::vector<std::string>> stow_joints;
    for (const char* slot : kWeaponSlots) {
        const ManifestPiece* piece = find_slot(manifest, slot);
        if (!piece || piece->file_ids.empty()) continue;
        Context::Weapon& w = ctx.weapons[slot];
        w.piece = piece;
        if (opt.weapons == WeaponPlacement::None) continue;
        w.model = ctx.fetch(piece->file_ids[0]);
        if (!w.model) continue;
        const std::string s = slot;
        if (opt.weapons == WeaponPlacement::Hands && (s == "WeaponA1" || s == "WeaponA2")) {
            const AttachPair hand = s == "WeaponA2" ? kLeftHand : kRightHand;
            if (has_joint(*w.model, hand.weapon)) w.at = hand;
            else if (has_joint(*w.model, kRightHand.weapon)) w.at = kRightHand;  // off-hands often only carry RGripHand
            if (w.at) continue;
        }
        std::vector<std::string> own;
        for (const AttachPair& p : kStow)
            if (has_joint(*w.model, p.weapon)) own.push_back(p.weapon);
        stowed_slots.push_back(s);
        stow_joints.push_back(std::move(own));
    }
    const std::vector<std::string> chosen = choose_holsters(stowed_slots, stow_joints);
    std::map<std::string, std::string> holder;  // body holster -> first slot on it
    for (size_t i = 0; i < stowed_slots.size(); ++i) {
        Context::Weapon& w = ctx.weapons[stowed_slots[i]];
        for (const AttachPair& p : kStow)
            if (chosen[i] == p.weapon) w.at = p;
        if (!w.at) continue;
        auto [it, fresh] = holder.emplace(w.at->body, stowed_slots[i]);
        if (!fresh) w.shares = it->second;
    }
}

// clip_select's export names replaced by the clips' own (dat) names.
void keep_dat_names(const ModelPreview& m, std::vector<std::pair<uint64_t, std::string>>& keep) {
    std::map<uint64_t, std::string> own;
    for (size_t i = 0; i < m.animClips.size() && i < m.animClipTokens.size(); ++i)
        own.emplace(m.animClipTokens[i], m.animClips[i].name);
    for (auto& [tok, name] : keep)
        if (auto it = own.find(tok); it != own.end()) name = it->second;
}

std::unique_ptr<Context> open_context(const CharacterManifest& manifest, const std::string& dat_path,
                                      const AssemblyOptions& opt, AssemblyReport& rep) {
    auto ctx = std::make_unique<Context>();
    ctx->game_materials = opt.game_materials;
    ctx->stop_with(opt);
    try {
        load_dat_file(ctx->dat, dat_path);
    } catch (const std::exception& e) {
        rep.error = std::string("cannot open the dat: ") + e.what();
        return nullptr;
    }
    std::optional<composite::Composite> comp = load_composite(ctx->dat, &rep.error);
    if (!comp) return nullptr;
    ctx->comp = std::move(*comp);
    ctx->race_key = manifest.race + manifest.gender;
    ctx->race = ctx->comp.race(ctx->race_key);
    if (!ctx->race) {
        rep.error = "unknown race/gender '" + ctx->race_key + "'";
        return nullptr;
    }
    ctx->shared = ctx->comp.shared_race(*ctx->race);
    if (opt.face_morphs) ctx->face = load_face_rig(ctx->dat, *ctx->race, opt.face);
    // The race skeleton, taken from the bare chest (every body part and armor
    // piece of the race shares it).
    if (opt.skin_style >= 0 && static_cast<size_t>(opt.skin_style) < ctx->race->skin_styles.size()) {
        if (const auto* chest = ctx->entry(ctx->race->skin_styles[static_cast<size_t>(opt.skin_style)][0]))
            if (auto m = detail::load_model(ctx->dat, chest->mesh_base, false)) {
                ctx->skeleton.joints = m->joints;
                ctx->skeleton.skeletonVersion = m->skeletonVersion;
                ctx->skeleton.skeletonType = m->skeletonType;
                ctx->skeleton.externalSkeletonRef = m->externalSkeletonRef;
            }
    }
    if (ctx->skeleton.joints.empty()) {
        rep.error = castlemist::tpl::available() ? "the race skeleton could not be loaded"
                                                 : "there is no struct template (dumps/packfile/gw2_packfile.json)";
        return nullptr;
    }
    // The race's animation set lives on its Composite skeleton file (same rig, bound by joint name).
    if (opt.animations && ctx->race->skeleton_file)
        if (auto anims = detail::load_model(ctx->dat, ctx->race->skeleton_file, false)) {
            ctx->skeleton.hasAnimation = anims->hasAnimation;
            ctx->skeleton.animationVersion = anims->animationVersion;
            ctx->skeleton.animationType = anims->animationType;
            ctx->skeleton.animationTokens = std::move(anims->animationTokens);
            ctx->skeleton.animClips = std::move(anims->animClips);
            ctx->skeleton.animClipBank = std::move(anims->animClipBank);
            ctx->skeleton.animClipTokens = std::move(anims->animClipTokens);
            ctx->skeleton.animClipMoveSpeed = std::move(anims->animClipMoveSpeed);
            if (!opt.clip_select.empty()) {
                std::vector<std::pair<uint64_t, std::string>> keep = opt.clip_select;
                if (combined_policy(opt).dat_clip_names) keep_dat_names(ctx->skeleton, keep);  // research: nothing renamed
                select_clips(ctx->skeleton, keep);
            }
            if (!opt.clip_prefixes.empty()) {
                std::vector<std::pair<uint64_t, std::string>> keep;
                for (size_t i = 0; i < ctx->skeleton.animClips.size() && i < ctx->skeleton.animClipTokens.size(); ++i) {
                    const std::string clean = clean_clip_name(ctx->skeleton.animClips[i].name);
                    for (const std::string& p : opt.clip_prefixes)
                        if (clean.rfind(p, 0) == 0) {
                            keep.emplace_back(ctx->skeleton.animClipTokens[i], ctx->skeleton.animClips[i].name);
                            break;
                        }
                }
                select_clips(ctx->skeleton, keep);
            }
        }
    plan_weapons(*ctx, manifest, opt);
    return ctx;
}

void note_clip_bind_change(Context& ctx, const std::string& what) {
    if (std::find(ctx.clip_bind_changes.begin(), ctx.clip_bind_changes.end(), what) == ctx.clip_bind_changes.end())
        ctx.clip_bind_changes.push_back(what);
}

// What goes into one output file.
struct Selection {
    bool body_parts = true;             // false: no bare-body parts at all (head thumbnails)
    bool preview = false;               // thumbnails: reduced textures, no normal maps
    bool body_meshes = true;            // false: bare-body textures only (armor skin patches need them)
    bool hide_body_under_armor = true;  // combined: drop the bare part an armor piece covers
    bool head = true;
    bool hair_under_helm_scalp_only = true;
    std::vector<const ManifestPiece*> armor;  // pieces whose meshes go in
    // Every armor slot the character wears, and the piece in it: a coat for the whole body (an outfit's) is in the
    // gloves', the boots' and the leggings' too.
    std::map<std::string, std::string> worn;
    bool hair_hidden = false;                 // a worn piece's hideFlags hide the hair (kHideFlagHair)
    bool back = false;
    std::vector<std::string> weapons;         // slots
    bool drop_shared_holster = false;         // combined: no two weapons on one holster
    bool pre_armor_body_atlas = false;        // CombinedPolicy's
    bool named_body_parts = false;            // CombinedPolicy's
    bool painted_skin = false;                // CombinedPolicy's
    std::string file;                         // separate mode: recorded on the report's parts
    std::string mark;                         // look_thumbnails: the part whose meshes go in `marked`
    std::vector<size_t>* marked = nullptr;    // where `mark`'s meshes ended up in the result
};

// VRChat: a bare-body part stays (nothing is dropped under armor) and gets a
// UV1 tile for Poiyomi's UV Tile Discard -- tiles count from the bottom-left,
// (0,0) (1,0) (2,0) (3,0), then the row above: head and everything else (0,0),
// chest (1,0), legs (2,0), hands (3,0), feet (0,1), undergarments (1,1), beard (3,3).
// glTF's V runs down (Blender and Unity flip it on import), so a tile row up is a V step down here.
std::array<int, 2> uv_discard_tile(const std::string& part) {
    struct Info { const char* part; int tu, tv; };
    static const Info kParts[] = {{"body chest", 1, 0},      {"body legs", 2, 0},           {"body hands", 3, 0},
                                  {"body feet", 0, 1},       {"undergarment top", 1, 1},    {"undergarment bottom", 1, 1},
                                  {"beard", 3, 3}};
    for (const Info& i : kParts)
        if (part == i.part) return {i.tu, i.tv};
    return {0, 0};
}
void vrchat_body_part(ModelPreview& out, size_t first, const std::string& part) {
    const std::array<int, 2> tile = uv_discard_tile(part);
    const float tu = static_cast<float>(tile[0]), tv = static_cast<float>(tile[1]);
    for (size_t mi = first; mi < out.meshes.size(); ++mi) {
        ModelMeshCPU& mesh = out.meshes[mi];
        mesh.exportUv1 = true;
        for (GVertex& v : mesh.vertices) {
            // Kept just inside the tile, so an edge texel can't land in the next one.
            v.uv1[0][0] = std::clamp(v.u - std::floor(v.u), 1e-4f, 1 - 1e-4f) + tu;
            v.uv1[0][1] = std::clamp(v.v - std::floor(v.v), 1e-4f, 1 - 1e-4f) - tv;
        }
    }
}

std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ", ") + x;
    return s;
}

// The plain combined export: a bare part's meshes (from `first` on) under a name of their own, on the VRChat
// export's UV1 tiles, each saying which worn slots cover it in game -- of the hair, the strands; not the scalp,
// which is_scalp tells.
void name_body_part(ModelPreview& out, size_t first, const std::string& part, const std::vector<std::string>& covered_by,
                    const std::function<bool(const ModelMeshCPU&)>& is_scalp) {
    static const std::map<std::string, std::string> kNames = {
        {"body chest", "Body_Chest"}, {"body legs", "Body_Legs"}, {"body hands", "Body_Hands"}, {"body feet", "Body_Feet"},
        {"undergarment top", "Undergarment_Top"}, {"undergarment bottom", "Undergarment_Bottom"},
        {"face", "Face"}, {"ears", "Ears"}, {"hair", "Hair"}, {"beard", "Beard"}};
    vrchat_body_part(out, first, part);
    for (size_t mi = first; mi < out.meshes.size(); ++mi) {
        ModelMeshCPU& mesh = out.meshes[mi];
        const bool scalp = part == "hair" && is_scalp(mesh);
        mesh.meshName = scalp ? "Hair_Scalp" : kNames.at(part);
        mesh.partNote = MeshPartNote{scalp ? "scalp" : part, scalp ? "" : joined(covered_by), "", uv_discard_tile(part)};
    }
}

// The layers an armor piece's material adds over its base colour (its
// mask_tex / decal_tex, by sampler role) and whether it glows.
struct PieceLayers {
    uint32_t mask = 0;   // R = metal, G = gloss, B = silk / sheen, A = glow (atlas layout)
    uint32_t decal = 0;  // a detail layer: highlights / pattern over the base colour
    bool glow = false;   // the material has glow constants (glow, glowcm): mask A lights up
};
PieceLayers piece_layers(const ModelPreview& m) {
    PieceLayers l;
    for (const ModelMaterialCPU& mat : m.materials) {
        for (const auto& ex : mat.extraTextures) {
            if (ex.role == "mask" && !l.mask) l.mask = ex.fileId;
            if (ex.role == "decal" && !l.decal) l.decal = ex.fileId;
        }
        for (const auto& c : mat.namedConstants)
            if (c.first == "glow" || c.first == "glowcm") l.glow = true;
    }
    return l;
}

bool has_rect(const std::vector<composite::BlitRect>& in, const composite::BlitRect& r) {
    return std::any_of(in.begin(), in.end(), [&](const composite::BlitRect& q) {
        return q.x0 == r.x0 && q.y0 == r.y0 && q.x1 == r.x1 && q.y1 == r.y1;
    });
}

// Calls f(index of the RGBA pixel) for every atlas pixel inside the region's rects.
template <class F>
void for_region(const AtlasRegion& region, int w, int h, F f) {
    for (const composite::BlitRect& r : region.rects)
        for (uint32_t y = r.y0; y < r.y1 && y < static_cast<uint32_t>(h); ++y)
            for (uint32_t x = r.x0; x < r.x1 && x < static_cast<uint32_t>(w); ++x)
                f((static_cast<size_t>(y) * static_cast<size_t>(w) + x) * 4);
}

// A cape: cloth on the body's own bones that hangs from the cape bone. Wings, pets and packs with their own rig
// or stow point are not.
bool is_cape(const ModelPreview& back) {
    return has_joint(back, "bone:COGCape") && !has_joint(back, kBackStow.weapon);
}

// The game shaders' samplers that read the character's atlas, from game material `first` on: the diffuse and normal
// it is on here. Done once each: a later call leaves them. Only the materials on atlas page `page`: the one
// `page_of` names by material index, else the first.
void point_at_atlas(ModelPreview& m, size_t first, int diffuse, int normal,
                    const std::map<uint32_t, size_t>& page_of = {}, size_t page = 0) {
    for (size_t i = first; i < m.gameMaterials.size(); ++i) {
        const auto it = page_of.find(m.gameMaterials[i].index);
        if ((it == page_of.end() ? 0 : it->second) != page) continue;
        for (GameSamplerCPU& s : m.gameMaterials[i].samplers) {
            const int t = s.atlas == 1 ? diffuse : s.atlas == 2 ? normal : -1;
            if (t < 0) continue;
            s.gameTex = t;
            s.global = 0;
            s.atlas = 0;
        }
    }
}

// CharacterManifest::infusion (ripper/infusion.h), and in the report what of it is not in the model.
void put_on_infusion(Context& ctx, const CharacterManifest& manifest, const AssemblyOptions& opt, const GameAlpha& alpha,
                     ModelPreview& out, AssemblyReport& rep) {
    const auto table = infusion::table_of(ctx.dat, ctx.stop);
    if (!table) return;   // stopped
    std::vector<std::string> notes;
    if (const infusion::Infusion* i = table->find(manifest.infusion)) {
        const infusion::Effects& e = i->effects(infusion::race_index(manifest.race), manifest.gender == "Male");
        const InfusionResult done = wear_infusion(out, ctx.dat, {&e, opt.game_materials, &alpha, ctx.stop});
        if (!opt.game_materials) notes = infusion_notes(manifest.infusion_name, e, done);   // a view is no file
    } else {
        notes.push_back("The infusion with item id " + std::to_string(manifest.infusion) + " is not in this Gw2.dat, or does not show.");
    }
    for (std::string& n : notes) {
        if (std::find(rep.warnings.begin(), rep.warnings.end(), n) != rep.warnings.end()) continue;
        rep.warnings.push_back(n);
        rep.infusion_notes.push_back(std::move(n));
    }
}

// Builds one output model on the race skeleton; appends to the report.
ModelPreview build(Context& ctx, const CharacterManifest& manifest, const AssemblyOptions& opt, const Selection& sel,
                   AssemblyReport& rep) {
    const composite::CompositeRace* race = ctx.race;
    auto report = [&](std::string name, std::string status, std::string reason, uint32_t mesh) {
        rep.parts.push_back({std::move(name), std::move(status), std::move(reason), mesh, sel.file});
    };

    // ---- the part list: body, head, armor ---------------------------------------
    std::vector<Part> parts;
    if (sel.body_parts && opt.skin_style >= 0 && static_cast<size_t>(opt.skin_style) < race->skin_styles.size()) {
        const auto& style = race->skin_styles[static_cast<size_t>(opt.skin_style)];
        const char* names[4] = {"body chest", "body feet", "body hands", "body legs"};
        const char* covered_by[4] = {"Coat", "Boots", "Gloves", "Leggings"};
        for (int k = 0; k < 4; ++k) {
            const composite::CompositeFileData* fd = ctx.entry(style[k]);
            if (!fd) {
                if (sel.body_meshes) report(names[k], "dropped", "no body part for " + ctx.race_key, 0);
                continue;
            }
            constexpr int kPatternSlot[4] = {0, 2, 3, 4};  // chest, feet, hands, legs
            Part body{names[k], fd, nullptr, sel.body_meshes, true, {}, false, false, kPatternSlot[k]};
            if (sel.body_meshes && sel.hide_body_under_armor && sel.worn.count(covered_by[k])) {
                body.keep_mesh = body.uv_discard = opt.keep_covered_body;   // false: hide_covered_body asks for a file without it
                body.hidden_reason = "under the " + sel.worn.at(covered_by[k]);
            } else if (sel.body_meshes && sel.hide_body_under_armor && sel.head) {
                // 2026-12-22: the underwear has its own skin, and its hideFlags name the body part it stands in
                // for: both drawn, they flicker through each other. The mesh stays, hidden by its UV tile.
                for (const uint64_t token : {composite::kUndergarmentTopToken, composite::kUndergarmentBottomToken}) {
                    const bool top = token == composite::kUndergarmentTopToken;
                    const composite::CompositeFileData* under = ctx.entry(token);
                    if (!under || sel.worn.count(top ? "Coat" : "Leggings") || !(under->hide_flags & (kHideFlagChest << k)))
                        continue;
                    body.keep_mesh = body.uv_discard = true;
                    body.hidden_reason = "under the underwear";
                }
            }
            if (!sel.body_meshes) body.hidden_reason = "texture only";
            parts.push_back(body);
        }
    }
    if (sel.head) {
        auto head_part = [&](const char* name, const std::vector<uint64_t>& list, int index, int pattern_slot) {
            if (index < 0 || static_cast<size_t>(index) >= list.size()) return;
            if (const composite::CompositeFileData* fd = ctx.entry(list[static_cast<size_t>(index)]))
                // Ears are skin of their own: asura ears are one mesh on the race's skin material, and as the
                // body's skin they were given no place in the atlas (their texture came out beside its UVs).
                parts.push_back(Part{name, fd, nullptr, true, std::string_view(name) == "ears", {}, false, false, pattern_slot});
            else {  // 2026-12-19: NornFemale hair 23-26 name styles with no FileData in any race: the head came out bald
                const std::string why = "style " + std::to_string(index + 1) + " has no model in this Gw2.dat";
                report(name, "dropped", why, 0);
                rep.warnings.push_back(std::string(name) + " left out: " + why);
            }
        };
        head_part("face", race->faces, opt.face, 1);
        head_part("ears", race->ears, opt.ears, 5);
        head_part("hair", race->hair_styles, opt.hair, -1);
        // 2026-11-02: by the worn pieces' hideFlags, not by "a helm is worn": the Mad Prince's horned helm
        // (hideFlags 0) leaves his mohawk; hoods and helmets carry the hair bit.
        if (sel.hair_under_helm_scalp_only && sel.hair_hidden && !parts.empty() && parts.back().name == "hair")
            parts.back().scalp_only = true;
        if (opt.beard != -1) {
            if (opt.beard < 0 || static_cast<size_t>(opt.beard) >= race->beards.size()) {
                report("beard", "dropped", "index " + std::to_string(opt.beard) + " of " +
                       std::to_string(race->beards.size()), 0);
            } else if (const auto* fd = ctx.entry(race->beards[static_cast<size_t>(opt.beard)])) {
                parts.push_back(Part{"beard", fd, nullptr, true, false, {}});
            } else {
                report("beard", "dropped", "no appearance for index " + std::to_string(opt.beard), 0);
            }
        }
    }
    // The undergarments (a top for female races, a bottom for all): where no
    // coat / leggings covers them, as in game -- and always when nothing is
    // hidden under armor (VRChat, the separate body), so the avatar is dressed
    // with its armor toggled off. Painted before the armor, like the body.
    if (sel.body_parts && sel.body_meshes && sel.head) {
        const std::pair<const char*, std::pair<uint64_t, const char*>> under[] = {
            {"undergarment top", {composite::kUndergarmentTopToken, "Coat"}},
            {"undergarment bottom", {composite::kUndergarmentBottomToken, "Leggings"}}};
        for (const auto& [name, what] : under) {
            const composite::CompositeFileData* fd = ctx.entry(what.first);
            if (!fd) continue;
            const bool covered = sel.hide_body_under_armor && sel.worn.count(what.second);
            if (covered && !opt.keep_covered_body) {
                report(name, "hidden", "under the " + sel.worn.at(what.second), fd->mesh_base);
                rep.parts.back().covered_by = {sel.worn.at(what.second)};
                continue;
            }
            Part u{name, fd, nullptr, true, false, {}};
            u.undergarment = true;
            if (covered) {  // keep_covered_body: the mesh stays, on its UV1 tile; it paints nothing
                u.uv_discard = true;
                u.hidden_reason = "under the " + sel.worn.at(what.second);
            }
            parts.push_back(u);
        }
    }
    for (const ManifestPiece* p : sel.armor) {
        const composite::CompositeFileData* fd = p->skin_token ? ctx.entry(p->skin_token) : nullptr;
        if (!fd) {
            report(p->slot, "dropped", "no appearance for " + ctx.race_key, 0);
            continue;
        }
        parts.push_back(Part{p->slot, fd, p, true, false, {}});  // armor paints over the body
    }

    // The atlas slots worn pieces' hideFlags take: first the pieces' own slots, then the skin, which a piece left
    // without some of its own (the Mad Prince's gloves, under his coat) does not claim; the first claim wins.
    std::map<size_t, const composite::CompositeFileData*> taken;
    for (const Part& p : parts)
        if (p.piece)
            for (int bit = 0; bit < 32; ++bit)
                if ((p.fd->hide_flags >> bit) & 1u)
                    if (size_t sl = flag_slot(bit); sl != kNoSlot && !is_skin_slot(sl)) taken.emplace(sl, p.fd);
    for (const Part& p : parts) {
        if (!p.piece) continue;
        bool robbed = false;
        for (size_t sl : armor_slots(p.fd->type, p.fd->mesh_overlap != 0))
            if (auto it = taken.find(sl); it != taken.end() && it->second != p.fd) robbed = true;
        if (robbed) continue;
        for (int bit = 0; bit < 32; ++bit)
            if ((p.fd->hide_flags >> bit) & 1u)
                if (size_t sl = flag_slot(bit); sl != kNoSlot && is_skin_slot(sl)) taken.emplace(sl, p.fd);
    }

    // A piece whose every slot another worn piece's hideFlags take is not drawn: the Mad Prince's long coat
    // (hideFlags 31038) has his hands and boots, and hides the gloves, boots, leggings and shoulders worn with it;
    // a coat taking only the gloves' cuff slot (2080) leaves the gloves.
    for (Part& p : parts) {
        if (!p.piece) continue;
        const std::vector<size_t> own = armor_slots(p.fd->type, p.fd->mesh_overlap != 0);
        const composite::CompositeFileData* by = nullptr;
        bool all = !own.empty();
        for (size_t sl : own) {
            auto it = taken.find(sl);
            if (it == taken.end() || it->second == p.fd) { all = false; break; }
            by = it->second;
        }
        if (all) {
            p.keep_mesh = false;
            for (const Part& q : parts)
                if (q.fd == by && q.piece) {
                    p.hidden_reason = "under the " + q.piece->slot + " (its hideFlags)";
                    p.hidden_by = q.piece->slot;
                }
        }
    }

    // What covers each bare part in game: the worn piece of its slot, or the one hiding that piece (the Mad
    // Prince's coat stands in for his gloves, boots and leggings); hair and beard go by hideFlags.
    constexpr uint32_t kHideFlagBeard = 1u << 17;
    {
        static const std::map<std::string, int> kBareBit = {{"Coat", 0}, {"Boots", 1}, {"Gloves", 2}, {"Leggings", 3}};
        for (Part& p : parts) {
            if (p.piece) continue;
            const uint32_t flag = p.name == "hair" ? kHideFlagHair : p.name == "beard" ? kHideFlagBeard : 0;
            const std::string slot = slot_over(p.name);
            // With nothing worn in that slot, a piece whose hideFlags name the bare part (an outfit's coat).
            uint32_t bare = 0;
            if (!slot.empty() &&
                std::none_of(parts.begin(), parts.end(), [&](const Part& q) { return q.piece && q.piece->slot == slot; }))
                bare = kHideFlagChest << kBareBit.at(slot);
            for (const Part& q : parts) {
                if (!q.piece || !((q.fd->hide_flags & (flag | bare)) || (!slot.empty() && q.piece->slot == slot)))
                    continue;
                if (flag == kHideFlagBeard && !q.keep_mesh) continue;  // as below: a hidden piece hides no beard
                const std::string& by = q.keep_mesh ? q.piece->slot : q.hidden_by;
                if (!by.empty() && std::find(p.covered_by.begin(), p.covered_by.end(), by) == p.covered_by.end())
                    p.covered_by.push_back(by);
            }
        }
    }
    // The underwear has its own skin and stands in for the body part its hideFlags name (above): in the file with the
    // whole body too, where both are meshes in view, the note says so.
    for (Part& p : parts) {
        static const std::map<std::string, int> kBit = {{"body chest", 0}, {"body feet", 1}, {"body hands", 2}, {"body legs", 3}};
        const auto bit = kBit.find(p.name);
        if (p.piece || !p.covered_by.empty() || bit == kBit.end()) continue;
        if (std::any_of(parts.begin(), parts.end(), [&](const Part& q) {
                return q.undergarment && q.covered_by.empty() && (q.fd->hide_flags & (kHideFlagChest << bit->second));
            }))
            p.covered_by.push_back("underwear");
    }
    // The in-game look has no beard or undergarment under armor, nor their paint, so the armor's own skin patches
    // must not show it: those parts are painted last, on the body's atlas only.
    size_t body_only = parts.size();  // the first of them, or the first armor piece
    if (sel.named_body_parts) {
        const auto armor = std::find_if(parts.begin(), parts.end(), [](const Part& p) { return p.piece != nullptr; });
        const auto late = std::stable_partition(parts.begin(), armor, [](const Part& p) {
            return p.covered_by.empty() || !(p.undergarment || p.name == "beard");
        });
        body_only = static_cast<size_t>(late - parts.begin());
    }

    // A visible piece can hide facial hair independently of the scalp hair.
    // Scalp trimming uses the worn kit; a piece hidden by the kit cannot hide the beard.
    if (sel.hide_body_under_armor) {
        const auto beard = std::find_if(parts.begin(), parts.end(), [](const Part& p) { return p.name == "beard"; });
        if (beard != parts.end()) {
            const auto cover = std::find_if(parts.begin(), parts.end(), [](const Part& p) {
                return p.piece && p.keep_mesh && (p.fd->hide_flags & kHideFlagBeard);
            });
            if (cover != parts.end()) {
                report(beard->name, "hidden", "under the " + cover->piece->slot + " (its hideFlags)", beard->fd->mesh_base);
                rep.parts.back().covered_by = {cover->piece->slot};
                parts.erase(beard);
            }
        }
    }

    // ---- textures into the atlas, meshes onto the skeleton -------------------------
    ModelPreview out = ctx.skeleton;
    ImageRgba diffuse{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
    ImageRgba normal;
    if (!sel.preview) normal = ImageRgba{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
    for (size_t i = 0; i < normal.px.size(); i += 4) {
        normal.px[i] = 128;
        normal.px[i + 1] = 128;
        normal.px[i + 2] = 255;
        normal.px[i + 3] = 255;
    }
    // The atlas as the game's shaders read it: the same paint, its alpha as the textures have it (shine, cut-outs).
    std::optional<ImageRgba> game_diffuse;
    if (!sel.preview) game_diffuse = diffuse;  // its alpha is what a see-through material's shaders read (keep_see_through)
    auto paint = [&](const auto&... what) {
        blit(diffuse, what...);
        if (game_diffuse) blit(*game_diffuse, what...);
    };
    // The materials the race's skin draws with.
    std::optional<std::set<uint32_t>> skin_amats;
    auto skin_files = [&]() -> const std::set<uint32_t>& {
        if (!skin_amats) {
            skin_amats.emplace();
            if (!race->skin_styles.empty())
                if (const composite::CompositeFileData* chest = ctx.entry(race->skin_styles[0][0]))
                    if (std::optional<ModelPreview> body = ctx.model(chest->mesh_base, false)) skin_amats = skin_material_files(*body);
        }
        return *skin_amats;
    };
    std::vector<size_t> atlas_meshes;  // indices into out.meshes that sample the atlas
    std::vector<size_t> covered_meshes;  // the same, under armor (uvDiscarded): no say in seams or normals
    std::vector<size_t> glow_meshes;   // the same, on a glowing material ("Glow"): the atlas as their emission
    std::vector<size_t> own_meshes;    // the others: on a material and texture of their own
    // Armor surface maps on the same layout, each piece only inside its own
    // rects (a set's mask covers the whole set; the other pieces' parts of it
    // are left out): glTF metallic-roughness (G = roughness, B = metal) and a
    // detail layer. Bare skin: not metal, fairly rough.
    ImageRgba metal_rough{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 255)};
    for (size_t i = 0; i < metal_rough.px.size(); i += 4) {
        metal_rough.px[i + 1] = 180;
        metal_rough.px[i + 2] = 0;
    }
    std::optional<ImageRgba> detail_map;
    bool any_armor = false;
    // Glow, in the glow colour on the same atlas layout: the skin pattern's
    // masks, and a sylvari's own glow on the face and hair (their model
    // materials' mask_tex -- greyscale spots and veins, sampled by UV0).
    const bool sylvari = ctx.race_key.rfind("Sylvari", 0) == 0;
    const bool glowing = opt.glow_rgb && opt.glow_intensity > 0;
    const bool pattern_glowing = glowing && opt.pattern >= 0 &&
                                 static_cast<size_t>(opt.pattern) < race->skin_patterns.size();
    ImageRgba emissive{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
    bool any_glow = false;
    // A greyscale mask lit in the glow colour.
    auto glow_image = [&](const ModelTextureCPU& mask) {
        ImageRgba glow{mask.width, mask.height, std::vector<uint8_t>(mask.rgba.size())};
        const float k = std::clamp(opt.glow_intensity, 0.0f, 1.0f) / 255.0f;
        for (size_t t = 0; t + 3 < mask.rgba.size(); t += 4) {
            const float w = mask.rgba[t] * k;  // greyscale: R = G = B
            for (int c = 0; c < 3; ++c) glow.px[t + c] = static_cast<uint8_t>((*opt.glow_rgb)[c] * w + 0.5f);
            glow.px[t + 3] = 255;
        }
        return glow;
    };
    // The glow mask of a sylvari face / hair model (0 = none): the mask_tex of
    // the material drawing most of it (hair: the strands, not the scalp under
    // them, whose mask is laid out for the scalp's texture).
    auto own_glow_mask = [&](const ModelPreview& m) -> uint32_t {
        std::map<uint32_t, size_t> tris;
        for (const ModelMeshCPU& mesh : m.meshes) tris[mesh.materialIndex] += mesh.indices.size() / 3;
        uint32_t best = 0;
        size_t most = 0;
        for (const ModelMaterialCPU& mat : m.materials)
            for (const auto& ex : mat.extraTextures)
                if (ex.role == "mask" && ex.fileId && tris[mat.index] > most) {
                    most = tris[mat.index];
                    best = ex.fileId;
                }
        return best;
    };

    // 2026-12-21: every FileData names its own blit set and its mesh UVs are laid out on that set
    // (docs/research/gw2-armor-atlas.md, "Mixed layouts"), so two armor pieces on different sets can
    // sample the same texels: HumanMale Light boots' overlap mesh (ArmorLight slot 2) and gloves on
    // ArmorHeavy (slot 4) share 5,753. One atlas let the later piece overwrite the earlier one's. A
    // piece whose paint would land on texels an armor piece of another set samples, or that would itself
    // sample such a piece's paint, goes onto an atlas
    // page of its own (material CharacterAtlas2, ...), seeded with the first page so its skin meshes
    // still find the body there. The working images above are the current page's.
    struct AtlasPage {
        ImageRgba diffuse, normal, metal_rough, emissive;
        std::optional<ImageRgba> game_diffuse, detail_map;
        bool any_armor = false, any_glow = false;
        std::vector<size_t> atlas_meshes, glow_meshes, own_meshes;
        std::vector<uint8_t> sampled_by;  // per texel: 1 + the blit set of the armor meshes sampling it; 0 = none
        std::vector<uint8_t> painted_by;  // per texel: 1 + the blit set of the armor piece that painted it last; 0 = none
    };
    std::vector<uint8_t> sampled_by(static_cast<size_t>(kAtlas) * kAtlas, 0);
    std::vector<uint8_t> painted_by(static_cast<size_t>(kAtlas) * kAtlas, 0);
    std::optional<AtlasPage> bare;  // the images before any armor
    std::vector<AtlasPage> pages(1);
    size_t page = 0;  // the page in the working images; pages[page] is empty meanwhile
    auto swap_page = [&](AtlasPage& p) {
        std::swap(diffuse, p.diffuse);
        std::swap(game_diffuse, p.game_diffuse);
        std::swap(normal, p.normal);
        std::swap(metal_rough, p.metal_rough);
        std::swap(emissive, p.emissive);
        std::swap(detail_map, p.detail_map);
        std::swap(any_armor, p.any_armor);
        std::swap(any_glow, p.any_glow);
        std::swap(atlas_meshes, p.atlas_meshes);
        std::swap(glow_meshes, p.glow_meshes);
        std::swap(own_meshes, p.own_meshes);
        std::swap(sampled_by, p.sampled_by);
        std::swap(painted_by, p.painted_by);
    };
    auto use_page = [&](size_t k) {
        if (k == page) return;
        swap_page(pages[page]);
        swap_page(pages[k]);
        page = k;
    };
    // Would painting `paint` (a piece on blit set `set`) change texels a piece of another set samples?
    auto collides = [&](uint8_t set, std::initializer_list<const AtlasRegion*> paint) {
        for (const AtlasRegion* r : paint)
            for (const composite::BlitRect& b : r->rects)
                for (uint32_t y = b.y0; y < std::min<uint32_t>(b.y1, kAtlas); ++y)
                    for (uint32_t x = b.x0; x < std::min<uint32_t>(b.x1, kAtlas); ++x)
                        if (const uint8_t by = sampled_by[static_cast<size_t>(y) * kAtlas + x]; by && by != set + 1)
                            return true;
        return false;
    };
    // The texels a w x h texture placed on `r` paints (blit's footprint).
    auto footprint = [&](const AtlasRegion& r, int w, int h, float scale) {
        std::vector<uint8_t> on(static_cast<size_t>(kAtlas) * kAtlas, 0);
        const auto end = [&](uint32_t from, int n) {
            return std::min(static_cast<float>(kAtlas), static_cast<float>(from) + scale * static_cast<float>(n));
        };
        for (const composite::BlitRect& b : r.rects)
            for (uint32_t y = std::max(b.y0, r.ay); y < b.y1 && static_cast<float>(y) + 0.5f <= end(r.ay, h); ++y)
                for (uint32_t x = std::max(b.x0, r.ax); x < b.x1 && static_cast<float>(x) + 0.5f <= end(r.ax, w); ++x)
                    on[static_cast<size_t>(y) * kAtlas + x] = 1;
        return on;
    };
    // The skin a piece paints (over it where solid, or through its cut mask: a helm's face paint) is the body's
    // too, and the body samples the first page. A piece on another page paints it there as well, but not over
    // texels an armor piece of another set samples on the first page (those keep that piece's colour). Only the
    // diffuse: skin regions get no normal, metal / rough or glow from armor.
    auto skin_on_first_page = [&](const ImageRgba& tex, const AtlasRegion& r, float scale, uint8_t set, BlitMode mode) {
        const size_t here = page;
        if (!here || r.rects.empty()) return;
        use_page(0);
        const ImageRgba before = diffuse;
        const std::optional<ImageRgba> game_before = game_diffuse;
        paint(tex, r, scale, mode);
        for_region(r, kAtlas, kAtlas, [&](size_t i) {
            const uint8_t by = sampled_by[i / 4];
            if (!by || by == set + 1) return;
            const auto at = static_cast<std::ptrdiff_t>(i);
            std::copy_n(before.px.begin() + at, 4, diffuse.px.begin() + at);
            if (game_diffuse) std::copy_n(game_before->px.begin() + at, 4, game_diffuse->px.begin() + at);
        });
        use_page(here);
    };

    // An armor piece just painted into the atlas: what its base colour's alpha
    // is (cut-out holes vs a specular / gloss map -- character armor is alpha
    // tested, and the alpha of an opaque piece carries its shine), its metal /
    // gloss / glow mask and detail layer, into the surface atlases. Returns
    // the workflow, for the report.
    auto armor_surface = [&](const ModelPreview& model, const detail::BakedTextures& baked,
                             const AtlasRegion& region, bool skin_meshes) -> std::string {
        (void)baked;
        any_armor = true;
        const PieceLayers layers = piece_layers(model);
        // Holes are counted only where the piece's own triangles sample.
        const std::vector<uint8_t> used = detail::uv_coverage(model, kAtlas, kAtlas, skin_meshes);
        // Masks and decals are sampled by the atlas UVs: they span the whole
        // atlas (a set's mask holds every piece of the set), clipped to the rects.
        AtlasRegion whole = region;
        whole.ax = whole.ay = 0;
        // Alpha: below kHole is a hole; the rest is shine, the texel opaque.
        constexpr uint8_t kHole = 16;
        size_t total = 0, holes = 0, lo = 255, hi = 0;
        for_region(region, kAtlas, kAtlas, [&](size_t i) {
            uint8_t* p = diffuse.px.data() + i;
            const bool sampled = used[i / 4] != 0;
            total += sampled;
            if (p[3] < kHole) {
                holes += sampled;
                p[3] = 0;
                return;
            }
            lo = std::min<size_t>(lo, p[3]);
            hi = std::max<size_t>(hi, p[3]);
            // Shine -> roughness (full shine 0.4, none 1.0); not metal.
            metal_rough.px[i + 1] = static_cast<uint8_t>(255 - p[3] * 6 / 10);
            metal_rough.px[i + 2] = 0;
            p[3] = 255;
        });
        std::string wf;
        ModelTextureCPU mask;
        if (layers.mask && ctx.decode(layers.mask, mask) && mask.width > 0) {
            // Masked PBR: metal and gloss from the mask; glow from its alpha.
            ImageRgba m{mask.width, mask.height, std::move(mask.rgba)};
            ImageRgba tmp{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
            blit(tmp, m, whole, static_cast<float>(kAtlas) / static_cast<float>(m.w));
            size_t metal = 0, glow = 0;
            for_region(region, kAtlas, kAtlas, [&](size_t i) {
                const uint8_t* t = tmp.px.data() + i;
                metal_rough.px[i + 1] = static_cast<uint8_t>(255 - t[1]);
                metal_rough.px[i + 2] = t[0];
                if (t[0] > 127) ++metal;
                if (layers.glow && t[3] > 8 && diffuse.px[i + 3]) {
                    ++glow;
                    for (int c = 0; c < 3; ++c)
                        emissive.px[i + c] = static_cast<uint8_t>(diffuse.px[i + c] * t[3] / 255);
                    emissive.px[i + 3] = 255;
                }
            });
            if (glow) any_glow = true;
            wf = metal ? "metallic (mask: metal R, gloss G)" : "masked gloss (mask: gloss G, no metal)";
            if (glow) wf += ", glow (mask A)";
        } else {
            wf = "legacy (base colour + normal only)";
        }
        if (layers.decal) {
            ModelTextureCPU dec;
            if (ctx.decode(layers.decal, dec) && dec.width > 0) {
                if (!detail_map)
                    detail_map = ImageRgba{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
                blit(*detail_map, ImageRgba{dec.width, dec.height, std::move(dec.rgba)}, whole,
                     static_cast<float>(kAtlas) / static_cast<float>(dec.width));
                wf += ", detail layer (decal)";
            }
        }
        if (total) {
            if (holes * 200 > total) wf += "; alpha = cut-out holes + shine";
            else if (hi > lo + 16) wf += "; alpha = shine (specular), opaque";
            else wf += "; alpha unused, opaque";
        }
        return wf;
    };

    // VRChat: the body and hair get the atlas as it is before any armor paints
    // over it (a helm takes the hair's rect, gloves the hands'...), so with the
    // armor toggled off they still show their own textures. Research and the plain
    // export keep the body under the armor too, so they take the same pre-armor atlas
    // (the plain one only when armor is worn: otherwise it is the one atlas).
    const bool wears_armor = std::any_of(parts.begin(), parts.end(), [](const Part& p) { return p.piece != nullptr; });
    const bool body_atlas = sel.pre_armor_body_atlas && (wears_armor || !sel.named_body_parts);
    struct BeforeCovered { ImageRgba diffuse, normal, emissive; bool any_glow; };
    std::optional<BeforeCovered> before_covered;  // the images without the parts from `body_only` on
    std::set<size_t> bare_covered;              // named_body_parts: the meshes armor covers in game
    std::optional<ImageRgba> body_diffuse, body_normal, body_emissive;
    GameAlpha infusion_alpha;   // for put_on_infusion: what the atlas textures' alpha is in the game
    std::vector<uint8_t> body_alpha;
    bool body_glow = false;
    for (const Part& part : parts) {
        if (stopped(opt)) return {};
        if (body_atlas && !part.piece && static_cast<size_t>(&part - parts.data()) == body_only)
            before_covered = BeforeCovered{diffuse, normal, emissive, any_glow};
        if (body_atlas && part.piece && !body_diffuse) {
            body_diffuse = diffuse;
            if (manifest.infusion && game_diffuse) body_alpha = alpha_of(*game_diffuse);
            body_normal = normal;
            body_emissive = emissive;
            body_glow = any_glow;
            if (before_covered) {
                diffuse = std::move(before_covered->diffuse);
                normal = std::move(before_covered->normal);
                emissive = std::move(before_covered->emissive);
                any_glow = before_covered->any_glow;
            }
        }
        std::optional<ModelPreview> model = ctx.model(part.fd->mesh_base, part.piece != nullptr);
        if (!model) {
            report(part.name, "dropped", "model failed to load", part.fd->mesh_base);
            continue;
        }
        note_guessed_cloth(rep, part.name, *model);
        const composite::BlitRectSet* set =
            part.fd->blit_set < ctx.comp.blit_sets.size() ? &ctx.comp.blit_sets[part.fd->blit_set] : nullptr;
        const std::vector<composite::BlitRect> face_of_set =
            set ? slot_rects(*set, kFaceSlot) : std::vector<composite::BlitRect>{};
        const auto is_scalp = [&](const ModelMeshCPU& mesh) { return is_scalp_mesh(out, mesh, skin_files(), face_of_set); };
        const bool beard = part.name == "beard";
        if (beard && model->meshes.empty()) {
            report(part.name, "dropped", "model has no meshes", part.fd->mesh_base);
            continue;
        }
        if (beard) {
            // A cloth-only beard whose file gives no bone weights has no skinned surface to borrow
            // them from: keep its rest shape on the head joint. (Norn santafb has its own.)
            const auto head = std::find_if(model->joints.begin(), model->joints.end(),
                                          [](const ModelJoint& j) { return j.name == "bone:Head"; });
            if (head != model->joints.end())
                for (ModelMeshCPU& mesh : model->meshes) {
                    if (mesh.hasSkin || mesh.meshName != "cloth") continue;
                    mesh.hasSkin = true;
                    for (GVertex& v : mesh.vertices) {
                        std::fill_n(v.bidx, 4, 0u);
                        std::fill_n(v.bwt, 4, 0.0f);
                        v.bidx[0] = static_cast<uint32_t>(head - model->joints.begin());
                        v.bwt[0] = 1.0f;
                    }
                }
        }
        // A piece's overlap mesh: the part reaching onto a neighbouring slot
        // (gauntlets up the forearm, greaves up the shin). Same texture.
        if (part.piece && part.fd->mesh_overlap)
            if (std::optional<ModelPreview> ov = ctx.model(part.fd->mesh_overlap, true)) merge_into(*model, *ov);
        // Armor keeps its own dyes; bare-body parts, face, ears and the scalp
        // take the skin colour, and hair its colours on its dye channels.
        std::vector<character::ManifestDye> look_dyes;
        std::optional<ColorMatrix> skin;
        if (part.undergarment && sylvari) {
            // Sylvari undergarments are leaves and petals, not cloth, in the
            // character's own colours (matched to in-game screenshots):
            // females -- skin colour on the edges (channel 1), the pattern
            // colour on the leaves (channel 2: the back leaf), white petals
            // (channel 3); males -- the hair colour on channel 1, the body
            // colour on the rest. Texels no mask covers keep their authored colour.
            look_dyes = detail::undergarment_dyes();
            const bool female = ctx.race_key.find("Female") != std::string::npos;
            const character::DyeShift white{40.0f, 1.0f, 0.0f, 0.05f, 1.8f};  // reads white on the dark petals
            const std::optional<character::DyeShift> tints[3] = {
                female ? opt.skin_tint : opt.hair_tint,
                female ? (opt.pattern_tint ? opt.pattern_tint : opt.skin_tint) : opt.skin_tint,
                female ? std::optional<character::DyeShift>(white) : opt.skin_tint};
            for (int ch = 0; ch < 3; ++ch)
                if (tints[ch]) look_dyes[static_cast<size_t>(ch)].shift = tints[ch];
        }
        if (!part.piece && !part.undergarment) {
            // Hair and beard texels outside their dye masks keep their authored colour.
            if (opt.skin_tint && part.name != "hair" && !beard) skin = dye_matrix(*opt.skin_tint);
            if (part.name == "hair" || beard) {
                // Sylvari hair: channel 1 (a mask over the whole style) takes the
                // skin colour and channel 2 the hair colour -- leaves it leaves
                // out (striped fronds, accents) stay skin-toned, as in game.
                // Other races: hair colour, then the second hair colour.
                const bool sylvari_hair = !beard && sylvari;
                const std::optional<character::DyeShift> tints[2] = {
                    sylvari_hair ? opt.skin_tint : opt.hair_tint, sylvari_hair ? opt.hair_tint : opt.hair_tint2};
                for (int ch = 0; ch < 2; ++ch) {
                    const auto& tint = beard && opt.beard_tints[ch] ? opt.beard_tints[ch] : tints[ch];
                    if (!tint) continue;
                    character::ManifestDye d;
                    d.slot = ch;
                    d.shift = tint;
                    look_dyes.push_back(d);
                }
            }
        }
        // A skin pattern rides on dye channel 1 (bare parts have no dye masks of
        // their own), the iris on channel 2 (sylvari faces: the cut mask is it).
        composite::CompositeFileData fd = *part.fd;
        uint32_t pattern_mask = 0;
        if (!part.piece && part.pattern_slot >= 0 && opt.pattern >= 0 &&
            static_cast<size_t>(opt.pattern) < race->skin_patterns.size())
            pattern_mask = race->skin_patterns[static_cast<size_t>(opt.pattern)][static_cast<size_t>(part.pattern_slot)];
        if (pattern_mask) {
            // 2026-12-19: a pattern with its colour left at "default" (no swatch picked, or no content map to
            // resolve one) drew nothing at all; it takes a dark ink instead (kDefaultPatternShift).
            fd.mask_dye = {pattern_mask, 0, 0, 0};
            character::ManifestDye d;
            d.slot = 0;
            d.shift = opt.pattern_tint ? opt.pattern_tint : std::optional<character::DyeShift>(kDefaultPatternShift);
            look_dyes.push_back(d);
        }
        if (!part.piece && part.name == "face" && sylvari && opt.eye_tint && part.fd->mask_cut) {
            fd.mask_dye[1] = part.fd->mask_cut;
            character::ManifestDye d;
            d.slot = 1;
            d.shift = opt.eye_tint;
            look_dyes.push_back(d);
        }
        std::string workflow;  // armor: how its surface is made (for the report)
        std::optional<detail::BakedTextures> baked;
        if (sel.preview) {
            auto it = ctx.preview_bakes.find(part.fd->token);
            if (it == ctx.preview_bakes.end())
                it = ctx.preview_bakes.emplace(part.fd->token, detail::bake_part(ctx.dat, fd, look_dyes, skin, true)).first;
            baked = it->second;
        } else {
            baked = ctx.bake(fd,
                             part.piece                      ? part.piece->dyes
                             : part.undergarment && !sylvari ? detail::undergarment_dyes()
                                                             : look_dyes,
                             skin);
        }
        if (!baked && !beard && !part.piece && !part.fd->texture_base) {
            // 2026-11-02: a head part with no texture of its own (HumanMale's ears, defaultea) is drawn by the face
            // in the atlas: its meshes sample that, as they are. It was dropped, and the Mad Prince had no ears.
            if (!part.keep_mesh) continue;
            for (ModelMeshCPU& mesh : model->meshes)
                for (GVertex& v : mesh.vertices) {
                    v.u = wrap_uv(v.u);
                    v.v = wrap_uv(v.v);
                }
            const size_t first = merge_into(out, *model);
            for (size_t mi = first; mi < out.meshes.size(); ++mi) {
                atlas_meshes.push_back(mi);
                out.meshes[mi].meshName = "Body";
                if (sel.marked && part.name == sel.mark) sel.marked->push_back(mi);
            }
            if (opt.vrchat) vrchat_body_part(out, first, part.name);
            if (sel.named_body_parts) name_body_part(out, first, part.name, part.covered_by, is_scalp);
            report(part.name, "used", "no texture of its own: the face's in the atlas", part.fd->mesh_base);
            continue;
        }
        if (!baked) {
            report(part.name, "dropped", "texture failed to decode", part.fd->mesh_base);
            continue;
        }
        const auto beard_rects = beard && set ? slot_rects(*set, kBeardSlot)
                                              : std::vector<composite::BlitRect>{};
        bool painted_beard = false;
        if (!beard_rects.empty() && part.fd->mask_cut) {
            ModelTextureCPU cut;
            if (ctx.decode(part.fd->mask_cut, cut)) {
                painted_beard = true;
                // The beard texture starts at its own slot and extends down to the face.
                // This layer also draws styles whose MODL has only placeholder geometry.
                const AtlasRegion face{slot_rects(*set, kFaceSlot), beard_rects.front().x0, beard_rects.front().y0};
                const ImageRgba mask = detail::to_image(cut);
                paint(with_mask_alpha(detail::to_image(baked->base), mask), face, baked->scale, BlitMode::Over);
                if (baked->normal)
                    blit(normal, with_mask_alpha(detail::to_image(*baked->normal), mask), face,
                         baked->normal_scale, BlitMode::Over);
            }
        }

        if (beard) {
            // Painted styles can carry a tiny triangle or quad inside the head. Some of
            // those UVs point at the coat, which must never receive the beard texture.
            std::erase_if(model->meshes, [&](const ModelMeshCPU& mesh) {
                if (mesh.vertices.size() <= 4) return true;
                const auto uvs = detail::wrapped_uvs(mesh);
                return std::none_of(uvs.begin(), uvs.end(), [&](const auto& uv) {
                    const float x = uv.first * kAtlas, y = uv.second * kAtlas;
                    return std::any_of(beard_rects.begin(), beard_rects.end(), [&](const auto& rect) {
                        return x >= rect.x0 && x <= rect.x1 && y >= rect.y0 && y <= rect.y1;
                    });
                });
            });
            if (model->meshes.empty()) {
                report(part.name, painted_beard ? "used" : "dropped",
                       painted_beard ? "face layer only (placeholder geometry)" : "no beard geometry or face layer",
                       part.fd->mesh_base);
                continue;
            }
        }

        // The part's own meshes decide where its texture goes; a garment's
        // "skin" meshes sample the body's region instead.
        AtlasRegion region;
        if (beard) {
            region = {beard_rects, beard_rects.front().x0, beard_rects.front().y0};
        } else if (set) {
            std::vector<std::pair<float, float>> uvs;
            for (const ModelMeshCPU& mesh : model->meshes) {
                if (!part.skin_meshes_are_part && detail::is_skin_mesh(*model, mesh)) continue;
                // 2026-12-19: meshes on a texture of their own never sample the atlas (Charr male face 16, bangar:
                // two of its four meshes, UVs over the whole sheet, pulled the face's anchor to (0,0)).
                if (own_texture(*model, mesh)) continue;
                auto w = detail::wrapped_uvs(mesh);
                uvs.insert(uvs.end(), w.begin(), w.end());
            }
            // The seam rule for the character's own parts only; armour keeps every rect it reaches.
            region = region_for(*set, uvs, !part.piece && !part.undergarment ? kSeamPx : 0.0f);
        }
        // 2026-11-02: armour by the blit set's slots (piece_regions): laid out from the corner of every slot it
        // names, it paints its own (less those another piece's hideFlags take: the Mad Prince's long coat paints his
        // gloves, boots, leggings and shoulders) and the skin it names through its cut mask (his helm's face paint).
        // A piece left no slot still samples the atlas. Without a rectIndex: the UV rects, anchor fitted.
        AtlasRegion skin_region, over_region;
        bool by_slots = false;
        std::vector<size_t> lost;  // the slots other pieces' hideFlags take
        if (part.piece && set) {
            for (const auto& [sl, by] : taken)
                if (by != part.fd) lost.push_back(sl);
            PieceRegions pr = piece_regions(*set, part.fd->type, part.fd->hide_flags, part.fd->skin_flags, lost,
                                            baked->base.width, baked->base.height, baked->scale,
                                            part.fd->mesh_overlap != 0);
            // Placed by its slots, it paints what it kept, maybe nothing. 2026-12-21: a piece the slots cannot
            // place goes by its UVs whatever other pieces take, less those slots: HumanMale leggings 0x625A36A6F3
            // (chest and legs skin; their 512x1024 texture cannot reach x = 1024 from x = 384) lost all their
            // paint to boots taking the feet skin, and to any coat taking the chest skin (nearly all do).
            if (pr.placed) {
                region = pr.paint;
                skin_region = pr.skin;
                over_region = pr.over;
                by_slots = true;
            }
        }
        if (!beard && !region.rects.empty() && !by_slots)
            // Scored on the same meshes that chose the rects: an own-textured mesh's UVs over the whole sheet
            // would make the atlas origin win (2026-12-20 review).
            detail::place_texture(region, baked->painted, baked->scale,
                                  detail::uv_coverage(*model, kAtlas, kAtlas, part.skin_meshes_are_part, true));
        // 2026-12-22: underwear paints its own slots; the skin around it only through its cut mask (the shadow at its
        // edges). Its texture there is a filler: near black, and white on a human man's calves.
        if (part.undergarment && set) {
            skin_region = {{}, region.ax, region.ay};
            std::tie(region.rects, skin_region.rects) = split_skin(region.rects, *set);
        }
        const bool in_atlas = by_slots || !region.rects.empty();
        if (part.piece && set && !by_slots) drop_lost_slots(region, *set, part.fd->type, lost, part.fd->mesh_overlap != 0);
        // The face rects a helm paints that must stay bare: also in the one file with the whole body, whose face is on
        // the atlas from before the armor, for the skin the helm brings itself. Not an NPC's (painted_skin).
        std::vector<composite::BlitRect> face_rects;
        if (part.piece && set && !opt.painted_skin) {
            std::vector<composite::BlitRect> face = slot_rects(*set, kFaceSlot);
            for (const composite::BlitRect& r : slot_rects(*set, kBeardSlot)) face.push_back(r);
            for (const AtlasRegion* g : {&skin_region, &over_region})
                for (const composite::BlitRect& r : g->rects)
                    if (has_rect(face, r)) face_rects.push_back(r);
        }
        std::vector<uint8_t> painted_before;  // painted_by without this piece's paint on the skin, when face_rects has any
        std::vector<uint8_t> samples;  // the texels an armor piece's atlas meshes (not its skin, not own-textured) sample
        if (part.piece && in_atlas) {
            ModelPreview sampled;
            sampled.materials = model->materials;
            for (const ModelMeshCPU& mesh : model->meshes)
                if (!own_texture(*model, mesh)) sampled.meshes.push_back(mesh);
            samples = detail::uv_coverage(sampled, kAtlas, kAtlas, false);
            for (const ModelMeshCPU& mesh : model->meshes)  // a trim reads its colour from a few points of the atlas
                if (own_texture(*model, mesh)) detail::mark_dyedots(model->materials[mesh.materialIndex], kAtlas, samples);
            const uint8_t own_set = static_cast<uint8_t>(part.fd->blit_set + 1);
            const std::vector<uint8_t> own = footprint(region, baked->base.width, baked->base.height, baked->scale);
            // Does it sample another set's paint here, where it paints nothing itself?
            auto foreign = [&](size_t i) { return samples[i] && !own[i] && painted_by[i] && painted_by[i] != own_set; };
            auto samples_foreign = [&] {
                for (size_t i = 0; i < samples.size(); ++i)
                    if (foreign(i)) return true;
                return false;
            };
            if (!bare) {
                bare.emplace();
                bare->diffuse = diffuse;
                bare->game_diffuse = game_diffuse;
                bare->normal = normal;
                bare->metal_rough = metal_rough;
                bare->emissive = emissive;
            }
            // The first page where it overwrites no other set's texels and shows no other set's paint; else a new one.
            size_t k = 0;
            for (; k < pages.size(); ++k) {
                use_page(k);
                if (!collides(part.fd->blit_set, {&region, &over_region}) && !samples_foreign()) break;
            }
            if (k == pages.size()) {
                use_page(0);
                AtlasPage fresh;
                fresh.diffuse = diffuse;
                fresh.game_diffuse = game_diffuse;
                fresh.normal = normal;
                fresh.metal_rough = metal_rough;
                fresh.emissive = emissive;
                fresh.detail_map = detail_map;
                fresh.any_armor = any_armor;
                fresh.any_glow = any_glow;
                fresh.sampled_by.assign(static_cast<size_t>(kAtlas) * kAtlas, 0);
                fresh.painted_by = painted_by;
                pages.push_back(std::move(fresh));
                use_page(k);
                // The copy carries the first page's armor: where this piece would show it, back to what was beneath.
                for (size_t i = 0; i < samples.size(); ++i) {
                    if (!foreign(i)) continue;
                    for (size_t c = i * 4; c < i * 4 + 4; ++c) {
                        diffuse.px[c] = bare->diffuse.px[c];
                        if (game_diffuse) game_diffuse->px[c] = bare->game_diffuse->px[c];
                        if (!normal.px.empty()) normal.px[c] = bare->normal.px[c];  // a thumbnail has none
                        metal_rough.px[c] = bare->metal_rough.px[c];
                        emissive.px[c] = bare->emissive.px[c];
                        if (detail_map) detail_map->px[c] = 0;
                    }
                    painted_by[i] = 0;
                }
            }
            for (size_t i = 0; i < own.size(); ++i)
                if (own[i]) painted_by[i] = own_set;
            if (!face_rects.empty()) painted_before = painted_by;
            if (!over_region.rects.empty()) {
                const std::vector<uint8_t> over = footprint(over_region, baked->base.width, baked->base.height, baked->scale);
                for (size_t i = 0; i < over.size(); ++i)
                    if (over[i]) painted_by[i] = own_set;
            }
        }
        // An undergarment under armor is not in the game's picture: kept as a mesh, never painted.
        if (in_atlas && !(part.undergarment && part.uv_discard)) {
            // Hair and bald-scalp layers paint over the face's region the way the
            // game composites them (by their alpha), and so do the undergarments
            // over the bare body where their rects share it; everything else replaces.
            const BlitMode mode = part.name == "hair" || part.undergarment ? BlitMode::Over : BlitMode::Replace;
            // 2026-11-02: hair with a cut mask paints the face through it, not its alpha: over the face rect that
            // alpha is a flat shine value (gothicha: 140 on near-black, which greyed the Mad Prince's white face
            // by half); the cut mask is the scalp shading of shaved sides.
            ModelTextureCPU hair_cut;
            if (part.name == "hair" && set && part.fd->mask_cut && ctx.decode(part.fd->mask_cut, hair_cut) &&
                hair_cut.width > 0) {
                auto [over_face, rest] = split_face(region, *set);
                // Its own rects are the hair's alone: replaced, alpha and all, so the strands' gaps cut (Over
                // kept the larger alpha, and the rect was already opaque: the Mad Prince's mohawk drew as cards).
                paint(detail::to_image(baked->base), rest, baked->scale, BlitMode::Replace);
                paint(with_mask_alpha(detail::to_image(baked->base), detail::to_image(hair_cut)), over_face,
                      baked->scale, mode);
            } else {
                paint(detail::to_image(baked->base), region, baked->scale, mode);
            }
            // 2026-11-02: the eye colour on a face that is not a sylvari's (whose cut mask is the iris; a human
            // face's is a shine map): the atlas texels its eye meshes ("eye_container") sample take the eye colour
            // on the untinted face, not the skin colour. The Mad Prince's amber eyes came out skin-tinted brown.
            if (!part.piece && part.name == "face" && !sylvari && opt.eye_tint) {
                ModelPreview eyes;
                for (const ModelMeshCPU& mesh : model->meshes) {
                    std::string mat = mesh.materialIndex < model->materials.size()
                                          ? model->materials[mesh.materialIndex].materialName : std::string();
                    std::transform(mat.begin(), mat.end(), mat.begin(), [](unsigned char c) { return std::tolower(c); });
                    if (mat.find("eye") != std::string::npos && mat.find("lash") == std::string::npos &&
                        mat.find("shadow") == std::string::npos)
                        eyes.meshes.push_back(mesh);
                }
                ModelTextureCPU raw;
                if (!eyes.meshes.empty() && ctx.decode(part.fd->texture_base, raw) && raw.width > 0) {
                    ImageRgba plain{kAtlas, kAtlas, std::vector<uint8_t>(static_cast<size_t>(kAtlas) * kAtlas * 4, 0)};
                    const float raw_scale = baked->scale * static_cast<float>(baked->base.width) / static_cast<float>(raw.width);
                    blit(plain, detail::to_image(raw), region, raw_scale);
                    const std::vector<uint8_t> cov = detail::uv_coverage(eyes, kAtlas, kAtlas, true);
                    const ColorMatrix em = dye_matrix(*opt.eye_tint);
                    for_region(region, kAtlas, kAtlas, [&](size_t i) {
                        if (!cov[i / 4]) return;
                        const std::array<uint8_t, 3> c = apply_dye(em, {plain.px[i], plain.px[i + 1], plain.px[i + 2]});
                        for (int k = 0; k < 3; ++k) diffuse.px[i + static_cast<size_t>(k)] = c[static_cast<size_t>(k)];
                    });
                }
            }
            if (baked->normal && mode == BlitMode::Replace)
                blit(normal, detail::to_image(*baked->normal), region, baked->normal_scale);
            // 2026-12-22: a character's face stays bare; the paint a helm puts on it is an NPC's
            // look. What the piece's own meshes read there stays: no skin of theirs, that is the face's too.
            const ImageRgba before = face_rects.empty() ? ImageRgba{} : diffuse;
            const std::optional<ImageRgba> game_before = face_rects.empty() ? std::nullopt : game_diffuse;
            // On the first page, where the body reads its skin, that face paint has no piece's mesh to serve.
            const auto off_the_face = [&](AtlasRegion r) {
                std::erase_if(r.rects, [&](const composite::BlitRect& b) { return has_rect(face_rects, b); });
                return r;
            };
            if (!over_region.rects.empty()) {
                const ImageRgba base = detail::to_image(baked->base);
                paint(base, over_region, baked->scale, BlitMode::Cutout);
                skin_on_first_page(base, off_the_face(over_region), baked->scale, part.fd->blit_set, BlitMode::Cutout);
            }
            if (!skin_region.rects.empty() && part.fd->mask_cut) {
                ModelTextureCPU cut;
                if (ctx.decode(part.fd->mask_cut, cut) && cut.width > 0) {
                    const ImageRgba masked = with_mask_alpha(detail::to_image(baked->base), detail::to_image(cut));
                    paint(masked, skin_region, baked->scale, BlitMode::Over);
                    skin_on_first_page(masked, off_the_face(skin_region), baked->scale, part.fd->blit_set, BlitMode::Over);
                }
            }
            if (!face_rects.empty()) {
                ModelPreview own;
                own.materials = model->materials;
                for (const ModelMeshCPU& mesh : model->meshes)   // a flame reads no atlas, whatever its UVs say
                    if (mesh.materialIndex < own.materials.size() && own.materials[mesh.materialIndex].atlasDiffuseUv >= 0 &&
                        !skin_files().count(own.materials[mesh.materialIndex].materialFile))
                        own.meshes.push_back(mesh);
                const std::vector<uint8_t> used = detail::uv_coverage(own, kAtlas, kAtlas, false, true);
                for_region({face_rects, 0, 0}, kAtlas, kAtlas, [&](size_t i) {
                    if (used[i / 4]) return;
                    std::copy_n(&before.px[i], 4, &diffuse.px[i]);
                    if (game_diffuse) std::copy_n(&game_before->px[i], 4, &game_diffuse->px[i]);
                    if (!painted_before.empty()) painted_by[i / 4] = painted_before[i / 4];
                });
            }
            // Glow masks, from the region's top-left. A skin pattern's mask
            // covers the part's texture footprint; a sylvari's own glow mask
            // (face, hair, ears) covers the width of the part's atlas rects,
            // uniformly scaled -- not the texture, which can reach past them
            // (the face's is 512 wide in a 384-wide rect, the hair's the whole
            // atlas). Armor painted over a region puts out the glow beneath it.
            auto blit_glow = [&](uint32_t mask_file, BlitMode m, bool own) {
                ModelTextureCPU mask;
                if (!mask_file || !ctx.decode(mask_file, mask) || mask.width <= 0) return;
                int fw = static_cast<int>(std::lround(baked->scale * static_cast<float>(baked->base.width)));
                int fh = static_cast<int>(std::lround(baked->scale * static_cast<float>(baked->base.height)));
                if (own) {
                    uint32_t x1 = region.ax;
                    for (const composite::BlitRect& r : region.rects) x1 = std::max(x1, r.x1);
                    fw = static_cast<int>(x1 - region.ax);
                    fh = static_cast<int>(std::lround(static_cast<float>(fw) * static_cast<float>(mask.height) /
                                                      static_cast<float>(mask.width)));
                }
                if (fw <= 0 || fh <= 0) return;
                blit(emissive, resize_bilinear(glow_image(mask), fw, fh), region, 1.0f, m);
                any_glow = true;
            };
            if (part.piece) {
                ImageRgba dark{baked->base.width, baked->base.height,
                               std::vector<uint8_t>(static_cast<size_t>(baked->base.width) * baked->base.height * 4, 0)};
                for (size_t t = 3; t < dark.px.size(); t += 4) dark.px[t] = 255;
                blit(emissive, dark, region, baked->scale);
                workflow = armor_surface(*model, *baked, region, part.skin_meshes_are_part);
            } else {
                // Bare skin's alpha (body, face, ears) carries shine, not
                // coverage, like armor's: opaque (2026-11-02: cut at 0.25 it
                // holed the Mad Prince's ears once the atlas was Cutout). Hair
                // and undergarments are cut out at the same 0.25 the glTF uses:
                // opaque from there up, a hole below -- so formats without an
                // alpha mode (FBX) and blended shaders don't show them
                // see-through; hair in its own rects only (over the face it
                // keeps the face's).
                const bool coverage = part.name == "hair" || beard || part.undergarment;
                const AtlasRegion own = part.name == "hair" && set ? split_face(region, *set).second : region;
                for_region(coverage ? own : region, kAtlas, kAtlas, [&](size_t i) {
                    uint8_t& a = diffuse.px[i + 3];
                    a = !coverage || a >= 64 ? 255 : 0;
                });
            }
            // 2026-11-02: the eyelashes ("Eyelashes", AMAT 15206) multiply in game: white leaves the skin, the lashes
            // darken it. On the one cut-out atlas their strip's white drew as a card: the texels their meshes sample
            // take alpha = 255 - brightness, so the lashes stay and the white cuts away.
            if (!part.piece && part.name == "face") {
                ModelPreview lashes;
                for (const ModelMeshCPU& mesh : model->meshes) {
                    std::string mat = mesh.materialIndex < model->materials.size()
                                          ? model->materials[mesh.materialIndex].materialName : std::string();
                    std::transform(mat.begin(), mat.end(), mat.begin(), [](unsigned char c) { return std::tolower(c); });
                    if (mat.find("lash") != std::string::npos) lashes.meshes.push_back(mesh);
                }
                if (!lashes.meshes.empty()) {
                    const std::vector<uint8_t> cov = detail::uv_coverage(lashes, kAtlas, kAtlas, true);
                    for_region(region, kAtlas, kAtlas, [&](size_t i) {
                        if (!cov[i / 4]) return;
                        const int lum = (diffuse.px[i] * 299 + diffuse.px[i + 1] * 587 + diffuse.px[i + 2] * 114) / 1000;
                        diffuse.px[i + 3] = static_cast<uint8_t>(255 - lum);
                    });
                }
            }

            if (pattern_glowing && pattern_mask) blit_glow(pattern_mask, BlitMode::Replace, false);
            if (glowing && sylvari && !part.piece && !part.undergarment)
                blit_glow(own_glow_mask(*model), BlitMode::Add, true);
        } else if (glowing && sylvari && !part.piece && !part.undergarment && part.keep_mesh) {
            // Self-textured hair: its glow on its own UVs.
            ModelTextureCPU mask;
            if (uint32_t f = own_glow_mask(*model); f && ctx.decode(f, mask) && mask.width > 0) {
                int e = detail::add_texture(*model, glow_image(mask), 0, false);
                for (ModelMaterialCPU& mat : model->materials) mat.emissiveTex = e;
            }
        }

        if (!part.keep_mesh) {
            if (sel.body_meshes) {
                report(part.name, "hidden", part.hidden_reason, part.fd->mesh_base);
                rep.parts.back().covered_by = part.covered_by;
            }
            continue;
        }
        if (!in_atlas) {
            // Self-textured (e.g. some hair styles): its own baked texture on its own UVs.
            int d = detail::add_texture(*model, detail::to_image(baked->base), part.fd->texture_base, false);
            int n = baked->normal ? detail::add_texture(*model, detail::to_image(*baked->normal), part.fd->texture_normal, true) : -1;
            for (ModelMaterialCPU& mat : model->materials) {
                mat.diffuseTex = d;
                mat.normalTex = n;
                mat.extraTextures.clear();
            }
            point_at_atlas(*model, 0, d, n);
        } else {
            for (ModelMeshCPU& mesh : model->meshes) {
                if (!beard && own_texture(*model, mesh)) continue;   // its own texture's UVs, not the atlas's
                for (GVertex& v : mesh.vertices) {
                    v.u = wrap_uv(v.u);
                    v.v = wrap_uv(v.v);
                }
            }
        }
        if (part.scalp_only) {
            std::vector<ModelMeshCPU> scalp;
            for (ModelMeshCPU& mesh : model->meshes)
                if (is_scalp_mesh(*model, mesh, skin_files(), face_of_set)) scalp.push_back(std::move(mesh));
            model->meshes = std::move(scalp);
        }
        if (part.piece && in_atlas)
            for (size_t i = 0; i < samples.size(); ++i)
                if (samples[i]) sampled_by[i] = static_cast<uint8_t>(part.fd->blit_set + 1);
        if (!part.piece)  // skin, hair and the undergarments stay on the atlas's material
            for (ModelMaterialCPU& m : model->materials) {
                m.seeThrough.reset();
                m.surfaceTex = -1;
            }
        const size_t first = merge_into(out, *model);
        if (part.uv_discard) {
            // Under armor: all there, on its UV1 tile, and the view discards it.
            for (size_t mi = first; mi < out.meshes.size(); ++mi) {
                out.meshes[mi].meshName = part.undergarment ? "Undergarments" : "Body";
                out.meshes[mi].uvDiscarded = true;
                (in_atlas && !own_texture(out, out.meshes[mi]) ? covered_meshes : own_meshes).push_back(mi);
            }
            vrchat_body_part(out, first, part.name);
            // What each kept mesh is, for the .glb's node extras: the part, the slot over it, its UV1 tile.
            std::vector<std::string> by = part.covered_by;
            if (by.empty() && part.hidden_reason.rfind("under the ", 0) == 0) by = {part.hidden_reason.substr(10)};
            for (size_t mi = first; mi < out.meshes.size(); ++mi)
                out.meshes[mi].partNote = MeshPartNote{part.name, joined(by), "", uv_discard_tile(part.name)};
            report(part.name, "hidden", part.hidden_reason + " (mesh kept, UV discard)", part.fd->mesh_base);
            rep.parts.back().covered_by = by;
            continue;
        }
        // 2026-11-02: a piece's meshes on materials of their own stay apart (the Lunatic Boatmaster's flame
        // leggings: "Armor" and "Glow" sample the atlas, "Flame" its own texture with a perturb): own-textured ones
        // keep their material, "Glow" ones take the glowing atlas material, the rest the atlas.
        for (size_t mi = first; mi < out.meshes.size(); ++mi) {
            const bool own = !in_atlas || (!beard && own_texture(out, out.meshes[mi]));
            (own ? own_meshes : !beard && glow_material(out, out.meshes[mi]) ? glow_meshes : atlas_meshes).push_back(mi);
        }
        // Which avatar piece these meshes belong to: the bare body and head,
        // the hair, or the armor slot (vrchat merges per piece).
        const std::string group = part.piece          ? part.piece->slot
                                  : part.undergarment ? "Undergarments"
                                  : part.name == "hair" ? "Hair"
                                  : beard               ? "Beard"
                                                        : "Body";
        for (size_t mi = first; mi < out.meshes.size(); ++mi) {
            out.meshes[mi].meshName = group;
            if (sel.marked && part.name == sel.mark) sel.marked->push_back(mi);
        }
        if (opt.vrchat) vrchat_body_part(out, first, part.name);
        if (sel.named_body_parts && !part.piece) {
            name_body_part(out, first, part.name, part.covered_by, is_scalp);
            for (size_t mi = first; mi < out.meshes.size(); ++mi)
                if (!out.meshes[mi].partNote->coveredBy.empty()) bare_covered.insert(mi);
            if (!part.covered_by.empty())
                workflow = "whole in the file; in game it is under the " + joined(part.covered_by);
        }
        report(part.name, "used", part.scalp_only ? "scalp only, strands under the Helm" : workflow, part.fd->mesh_base);
        rep.parts.back().covered_by = part.covered_by;
    }

    // One material per atlas page for everything that samples it.
    use_page(0);
    swap_page(pages[0]);  // every page in `pages` now
    std::vector<size_t> on_atlas;
    for (AtlasPage& p : pages) {
        if (p.atlas_meshes.empty() && !p.glow_meshes.empty()) p.atlas_meshes.swap(p.glow_meshes);
        on_atlas.insert(on_atlas.end(), p.atlas_meshes.begin(), p.atlas_meshes.end());
        on_atlas.insert(on_atlas.end(), p.glow_meshes.begin(), p.glow_meshes.end());
    }
    // One normal where separate meshes meet (face, ears, scalp, the coat's neck): the light broke at the jaw
    // and in front of the ears (weld.h).
    // Meshes under armor have no say in what is in view: that welds as in game, then the bare body on its own.
    std::vector<size_t> in_view, bare_in_view, bare_on_atlas;
    for (size_t mi : on_atlas) {
        const bool covered = bare_covered.count(mi) != 0;
        if (!covered) in_view.push_back(mi);
        if (!out.meshes[mi].partNote) continue;
        bare_on_atlas.push_back(mi);
        if (!covered) bare_in_view.push_back(mi);
    }
    if (!in_view.empty()) weld_normals(out, in_view);
    if (!bare_covered.empty()) {
        std::vector<std::vector<GVertex>> keep;
        for (size_t mi : bare_in_view) keep.push_back(out.meshes[mi].vertices);
        weld_normals(out, bare_on_atlas);
        for (size_t i = 0; i < bare_in_view.size(); ++i) out.meshes[bare_in_view[i]].vertices = std::move(keep[i]);
    }
    // Trims on a grey or white texture of their own take their colour from a point of their page's atlas.
    // Only for the meshes that keep their own material: the others get the atlas's below.
    auto bake_trims = [&](const AtlasPage& p, const ModelTextureCPU& atlas) {
        std::set<uint32_t> own;
        for (size_t mi : p.own_meshes) own.insert(out.meshes[mi].materialIndex);
        const ModelTextureCPU from = atlas;  // `atlas` can be one of out.textures, which grows
        // A bare part of its own name takes the colour the body has without armor; not skin in view that keeps
        // the armor's paint (painted_skin).
        ModelTextureCPU body;
        std::set<uint32_t> bare;
        if (body_diffuse && sel.named_body_parts)
            for (size_t mi : p.own_meshes)
                if (const auto& note = out.meshes[mi].partNote; note && !(sel.painted_skin && note->coveredBy.empty()))
                    bare.insert(out.meshes[mi].materialIndex);
        if (!bare.empty()) {
            body.width = body.height = kAtlas;
            body.rgba = body_diffuse->px;
        }
        for (uint32_t i : own)
            if (i < out.materials.size() && out.materials[i].atlasDiffuseUv >= 0)
                detail::bake_dyedot(out, out.materials[i], bare.count(i) ? body : from);
    };
    // A veil, a ghostly cloak, a hologram: the material keeps the game's own blend, and what its shaders draw with
    // this page's atlas is baked to a picture (extract/see_through.h). Its meshes leave the page's lists, so that
    // the solid atlas material below is not put on them.
    auto keep_see_through = [&](AtlasPage& p, int normal) {
        std::set<uint32_t> own;
        for (const std::vector<size_t>* list : {&p.atlas_meshes, &p.glow_meshes, &p.own_meshes})
            for (size_t mi : *list)
                if (const uint32_t m = out.meshes[mi].materialIndex; m < out.materials.size() && out.materials[m].seeThrough) own.insert(m);
        if (own.empty()) return;
        ModelTextureCPU d, n;
        d.width = d.height = n.width = n.height = kAtlas;
        d.rgba = p.game_diffuse ? p.game_diffuse->px : p.diffuse.px;
        n.rgba = p.normal.px;
        for (uint32_t m : own)
            if (out.materials[m].surfaceTex < 0)
                castlemist::extract::bake_surface(out, m, &d, n.rgba.size() == d.rgba.size() ? &n : nullptr, ctx.stop,
                                                  ctx.keep ? &ctx.surfaces : nullptr);
        for (std::vector<size_t>* list : {&p.atlas_meshes, &p.glow_meshes})
            std::erase_if(*list, [&](size_t mi) {
                if (out.meshes[mi].materialIndex >= out.materials.size()) return false;
                ModelMaterialCPU& m = out.materials[out.meshes[mi].materialIndex];
                if (!m.seeThrough || m.surfaceTex < 0) return false;
                if (m.atlasNormalUv >= 0) m.normalTex = normal, m.normalUv = static_cast<uint8_t>(m.atlasNormalUv);
                return true;
            });
    };
    // Which materials the extra pages' meshes have: the game's shaders of those read their page, not the first.
    std::map<uint32_t, size_t> page_of;
    for (size_t pi = 1; pi < pages.size(); ++pi)
        for (const std::vector<size_t>* list : {&pages[pi].atlas_meshes, &pages[pi].glow_meshes, &pages[pi].own_meshes})
            for (size_t mi : *list) page_of[out.meshes[mi].materialIndex] = pi;
    size_t extra_pages = 0, lit_copies = 0;
    for (size_t pi = 0; pi < pages.size(); ++pi) {
        AtlasPage& p = pages[pi];
        if (p.atlas_meshes.empty()) {  // no mesh samples it; a trim can still take its colour there
            if (pi && !p.own_meshes.empty()) {
                ModelTextureCPU atlas;
                atlas.width = atlas.height = kAtlas;
                atlas.rgba = p.diffuse.px;
                bake_trims(p, atlas);
                keep_see_through(p, -1);
                if (p.game_diffuse && opt.game_materials) {
                    const int shown = detail::add_texture(out, *p.game_diffuse, 0, false);
                    point_at_atlas(out, 0, shown, detail::add_texture(out, p.normal, 0, true), page_of, pi);
                }
            }
            continue;
        }
        if (pi) ++extra_pages;
        const std::string suffix = pi ? std::to_string(pi + 1) : std::string();
        // 2026-11-02: seams sealed: texels no mesh samples take their sampled neighbours' colour and alpha, so
        // filtering and mipmaps at a mesh's edge read its own (the Mad Prince's ears had orange fringes from the
        // coat beside them and see-through gaps from cut-away texels).
        if (p.game_diffuse)  // the colours as painted (the eyes' too), before the seams are sealed
            for (size_t i = 0; i < p.diffuse.px.size(); i += 4) std::copy_n(&p.diffuse.px[i], 3, &p.game_diffuse->px[i]);
        if (!sel.preview) {
            ModelPreview sampled;
            for (size_t mi : p.atlas_meshes)  // what is covered has its own atlas, when there is one
                if (!body_atlas || !bare_covered.count(mi)) sampled.meshes.push_back(out.meshes[mi]);
            for (size_t mi : p.glow_meshes) sampled.meshes.push_back(out.meshes[mi]);
            const std::vector<uint8_t> used = detail::uv_coverage(sampled, kAtlas, kAtlas, true);
            seal_seams(p.diffuse, used, 8);
            seal_seams(p.normal, used, 8);
        }
        int d = detail::add_texture(out, p.diffuse, 0, false);
        int n = sel.preview ? -1 : detail::add_texture(out, p.normal, 0, true);
        if (manifest.infusion && p.game_diffuse) infusion_alpha[d] = alpha_of(*p.game_diffuse);
        ModelMaterialCPU mat;
        mat.index = static_cast<uint32_t>(out.materials.size());
        mat.materialName = "CharacterAtlas" + suffix;
        mat.diffuseTex = d;
        mat.normalTex = n;
        if (p.any_glow) mat.emissiveTex = detail::add_texture(out, p.emissive, 0, false);
        if (p.any_armor && !sel.preview) mat.metalRoughTex = detail::add_texture(out, p.metal_rough, 0, false);
        if (p.detail_map && !sel.preview)
            mat.extraTextures.push_back({detail::add_texture(out, *p.detail_map, 0, false), 0, 0, "decal"});
        out.materials.push_back(mat);
        // Onto that material; or, for Shader mode, its textures onto the mesh's own (the game's shaders go by it).
        auto dress = [&](size_t mi, const ModelMaterialCPU& with) {
            const uint32_t own = out.meshes[mi].materialIndex;
            if (!opt.game_materials || own >= out.materials.size()) {
                out.meshes[mi].materialIndex = with.index;
                return;
            }
            ModelMaterialCPU m = with;
            const ModelMaterialCPU& was = out.materials[own];
            m.index = was.index;
            m.materialName = was.materialName;
            m.materialId = was.materialId;
            m.texTransforms = was.texTransforms;
            out.materials[own] = std::move(m);
        };
        bake_trims(p, out.textures[static_cast<size_t>(d)]);
        keep_see_through(p, n);
        // A mesh whose material lights parts of it (the jackal boots' blue and purple) keeps those layers over the
        // atlas's colour: a copy of the atlas material for each such material.
        std::map<uint32_t, uint32_t> lit;
        for (size_t mi : p.atlas_meshes) {
            uint32_t& use = out.meshes[mi].materialIndex;
            const uint32_t own = use;
            if (opt.game_materials || own >= mat.index) {
                dress(mi, mat);
                continue;
            }
            use = mat.index;
            if (const auto it = lit.find(own); it != lit.end()) {
                use = it->second;
                continue;
            }
            ModelMaterialCPU copy = mat;
            for (const auto& ex : out.materials[own].extraTextures)
                if (ex.role.rfind("glow", 0) == 0) copy.extraTextures.push_back(ex);
            if (copy.extraTextures.size() > mat.extraTextures.size()) {
                copy.index = static_cast<uint32_t>(out.materials.size());
                copy.materialName = "CharacterAtlasGlow" + std::to_string(pages.size() + ++lit_copies);
                use = copy.index;
                out.materials.push_back(std::move(copy));
            }
            lit[own] = use;
        }
        if (pi == 0)  // the bare parts are painted before any armor: all on the first page
            for (size_t mi : covered_meshes) dress(mi, mat);
        if (p.game_diffuse && opt.game_materials) point_at_atlas(out, 0, detail::add_texture(out, *p.game_diffuse, 0, false), n, page_of, pi);
        if (!p.glow_meshes.empty()) {   // the glowing armour regions: lit by the atlas itself
            ModelMaterialCPU glow = mat;
            glow.index = static_cast<uint32_t>(out.materials.size());
            glow.materialName = "CharacterAtlasGlow" + suffix;
            glow.emissiveTex = d;
            out.materials.push_back(glow);
            for (size_t mi : p.glow_meshes) dress(mi, glow);
        }
        if (body_atlas && pi == 0) {  // Body and Hair on the pre-armor atlas (they are all on the first page)
            if (!body_diffuse) {
                body_diffuse = p.diffuse;
                body_normal = p.normal;
            }
            std::set<size_t> keep_paint;  // painted_skin: stays on this page's material
            if (sel.named_body_parts) {
                // Skin in view that armor paints in game (a helm's face paint): the same UVs on this page's material.
                for (size_t mi : p.atlas_meshes) {
                    std::optional<MeshPartNote>& note = out.meshes[mi].partNote;
                    if (!note || !note->coveredBy.empty() || out.meshes[mi].meshName == "Hair") continue;
                    ModelPreview one;
                    one.meshes.push_back(out.meshes[mi]);
                    const std::vector<uint8_t> on = detail::uv_coverage(one, kAtlas, kAtlas, true);
                    size_t all = 0, painted = 0;
                    for (size_t i = 0; i < on.size(); ++i)
                        if (on[i]) {
                            ++all;
                            painted += !std::equal(&p.diffuse.px[i * 4], &p.diffuse.px[i * 4] + 3, &body_diffuse->px[i * 4]);
                        }
                    if (painted * 100 <= all) continue;
                    if (sel.painted_skin) keep_paint.insert(mi);
                    else note->paintedMaterial = out.materials[out.meshes[mi].materialIndex].materialName;
                }
                ModelPreview sampled;
                for (size_t mi : bare_on_atlas) sampled.meshes.push_back(out.meshes[mi]);
                const std::vector<uint8_t> used = detail::uv_coverage(sampled, kAtlas, kAtlas, true);
                seal_seams(*body_diffuse, used, 8);
                seal_seams(*body_normal, used, 8);
            }
            ModelMaterialCPU body = mat;
            body.metalRoughTex = -1;  // bare skin and hair
            body.extraTextures.clear();
            body.index = static_cast<uint32_t>(out.materials.size());
            body.materialName = "BodyAtlas";
            body.diffuseTex = detail::add_texture(out, *body_diffuse, 0, false);
            if (const auto page_alpha = infusion_alpha.find(d); page_alpha != infusion_alpha.end())
                infusion_alpha[body.diffuseTex] = body_alpha.empty() ? page_alpha->second : body_alpha;
            body.normalTex = sel.preview ? -1 : detail::add_texture(out, *body_normal, 0, true);
            if (body_emissive && body_glow) body.emissiveTex = detail::add_texture(out, *body_emissive, 0, false);
            else if (!body_glow && body_emissive) body.emissiveTex = -1;
            out.materials.push_back(body);
            std::map<uint32_t, uint32_t> lit_body;  // a lit copy of the page's material -> the body's own
            for (size_t mi : p.atlas_meshes) {
                if (keep_paint.count(mi) ||
                    !(out.meshes[mi].partNote || out.meshes[mi].meshName == "Body" || out.meshes[mi].meshName == "Hair" ||
                      out.meshes[mi].meshName == "Beard" || out.meshes[mi].meshName == "Undergarments"))
                    continue;
                uint32_t& use = out.meshes[mi].materialIndex;
                const auto [it, fresh] = lit_body.try_emplace(use, body.index);
                if (fresh && sel.named_body_parts) {
                    ModelMaterialCPU copy = body;  // the layers that light parts of it stay
                    for (const auto& ex : out.materials[use].extraTextures)
                        if (ex.role.rfind("glow", 0) == 0) copy.extraTextures.push_back(ex);
                    if (!copy.extraTextures.empty()) {
                        copy.index = static_cast<uint32_t>(out.materials.size());
                        copy.materialName = "BodyAtlasGlow" + std::to_string(copy.index);
                        it->second = copy.index;
                        out.materials.push_back(std::move(copy));
                    }
                }
                use = it->second;
            }
        }
    }
    if (extra_pages) {  // Q35: warn once per cause
        const std::string w = "Armor pieces laid out on different atlas layouts sample the same atlas texels; " +
                              std::to_string(extra_pages) + " extra atlas page" + (extra_pages > 1 ? "s" : "") +
                              " (CharacterAtlas2" + (extra_pages > 1 ? ", ..." : "") +
                              ") keep each piece's own texture.";
        if (std::find(rep.warnings.begin(), rep.warnings.end(), w) == rep.warnings.end()) rep.warnings.push_back(w);
    }

    // ---- back item: merges onto the skeleton by joint name ------------------------
    if (sel.back) {
        if (const ManifestPiece* back = find_slot(manifest, "Backpack"); back && !back->file_ids.empty()) {
            // Its model for this race and sex, by the skin's tags (measured 2026-12-22,
            // docs/research/gw2-armor-skins-and-dyes.md "Back items").
            uint32_t back_file = 0;
            std::optional<ModelPreview> m = detail::load_piece_model(*back, ctx.race_key, back_file,
                                                                     [&](uint32_t id) { return ctx.fetch(id); });
            if (m) apply_manifest_dyes(*m, back->dyes);
            if (m && !m->joints.empty()) {
                note_guessed_cloth(rep, "Backpack", *m);
                // A backpack, a pet or wings go onto the back holster; what is made on the
                // body's rig (capes) merges by name.
                const size_t back_first = out.meshes.size();
                const BackPlace place = place_of_back(*m, out);
                // Worn as the game view shows it, not as its file has it: wings folded, a pet clinging.
                bool posed = false;
                if (place == BackPlace::Stow)
                    if (const int worn = back_worn_clip(m->animClips.size(), [&](size_t i) { return std::string_view(m->animClips[i].name); });
                        worn >= 0)
                        posed = pose_at_rest(*m, m->animClips[static_cast<size_t>(worn)], kBackWornTime);
                if (place != BackPlace::Body &&
                    attach_skinned(out, *m, place == BackPlace::Stow ? kBackStow.weapon : "", kBackStow.body, posed)) {
                    report("Backpack", "used", std::string("on ") + kBackStow.body, back_file);
                } else {
                    // A cape made for another race (its skin names none for this one): onto this back.
                    if (is_cape(*m)) merge_aligned(out, *m, kBackStow.body);
                    else merge_into(out, *m);
                    report("Backpack", "used", "", back_file);
                }
                for (size_t mi = back_first; mi < out.meshes.size(); ++mi) out.meshes[mi].meshName = "Backpack";
            } else {
                report("Backpack", "dropped", "model failed to load", back_file);
            }
        }
    }

    // ---- weapons ----------------------------------------------------------------------
    for (const std::string& slot : sel.weapons) {
        auto it = ctx.weapons.find(slot);
        if (it == ctx.weapons.end()) continue;
        const Context::Weapon& w = it->second;
        const uint32_t file = w.piece->file_ids[0];
        if (opt.weapons == WeaponPlacement::None) {
            report(slot, "dropped", "weapons: none", file);
        } else if (!w.model) {
            report(slot, "dropped", "model failed to load", file);
        } else if (!w.at) {
            report(slot, "dropped", "no matching attach point", file);
        } else if (!w.shares.empty() && sel.drop_shared_holster) {
            report(slot, "dropped", std::string(w.at->body) + " is taken by " + w.shares, file);
        } else if (const size_t wfirst = out.meshes.size(); attach_rigid(out, *w.model, w.at->weapon, w.at->body)) {
            for (size_t mi = wfirst; mi < out.meshes.size(); ++mi) out.meshes[mi].meshName = slot;
            report(slot, "used", std::string("on ") + w.at->body + (w.shares.empty() ? "" : " (shared with " + w.shares + ")"),
                   file);
        } else {
            report(slot, "dropped", "no matching attach point", file);
        }
    }
    // The physique (body type), before the face keys are taken off the mesh.
    if (opt.physique >= 0 && static_cast<size_t>(opt.physique) < race->body_bone_scales.size() && !sel.preview)
        if (ClipRebaseReport clips; apply_physique(out, race->body_bone_scales[static_cast<size_t>(opt.physique)], &clips) &&
                                    !out.animClips.empty() && !clips.holds())
            note_clip_bind_change(ctx, "the physique");
    // The face sliders' shape keys on whatever they move (face, ears, horns,
    // hair, a helm); thumbnails skip them.
    if (ctx.face && opt.face_morphs && !sel.preview) {
        std::vector<std::string> unknown;
        add_face_morphs(out, *ctx.face, face::match_sliders(ctx.face->set, opt.face_sliders, &unknown), opt.face_as_made);
        if (!unknown.empty()) {
            std::string w = "Face sliders this race does not have were left out:";
            size_t other = 0;   // a name that is no slider's is not repeated
            for (const std::string& n : unknown)
                if (face::known_slider_name(n)) w += (w.back() == ':' ? " " : ", ") + n;
                else ++other;
            if (other) w += (w.back() == ':' ? " " : ", and ") + std::to_string(other) + " unknown";
            w += '.';
            if (std::find(rep.warnings.begin(), rep.warnings.end(), w) == rep.warnings.end()) rep.warnings.push_back(w);
        }
    } else {
        keep_face_shapes(out, nullptr);
    }
    rep.face_rig = ctx.face;
    if (manifest.infusion && !sel.preview) put_on_infusion(ctx, manifest, opt, infusion_alpha, out, rep);
    return out;
}

// write_character_glb's body (defined below): to `path`, or into `out` when it is set;
// `written`, when given, receives the whole export result (what the .glb carries).
bool export_character(ModelPreview model, const std::string& path, const AssemblyOptions& opt, std::string* error,
                      CharacterGlb* out, exportgltf::GltfExportResult* written,
                      std::shared_ptr<exportgltf::ExportPngs> pngs = nullptr);

// `written`, when given, receives the export result (what the .glb carries); `pngs` holds the
// model's PNGs where they are made already.
bool write_glb(ModelPreview model, const std::string& path, const AssemblyOptions& opt, AssemblyReport& rep,
               exportgltf::GltfExportResult* written = nullptr,
               std::shared_ptr<exportgltf::ExportPngs> pngs = nullptr) {
    std::string error;
    const bool ok = export_character(std::move(model), path, opt, &error, nullptr, written, std::move(pngs));
    if (!ok) rep.error = error;
    return ok;
}

std::map<std::string, std::string> worn_slots(Context& ctx, const CharacterManifest& m) {
    std::map<std::string, std::string> worn;
    std::vector<std::pair<std::string, uint32_t>> hides;
    for (const ManifestPiece& p : m.pieces)
        if (is_armor(p) && !aquatic(p.slot) && p.status != character::PieceStatus::NoSkin && p.skin_token)
            if (const composite::CompositeFileData* fd = ctx.entry(p.skin_token)) {
                worn.emplace(p.slot, p.slot);
                hides.emplace_back(p.slot, fd->hide_flags);
            }
    // A bare part a piece's hideFlags name is under that piece, whatever its slot.
    static const char* const kParts[4] = {"Coat", "Boots", "Gloves", "Leggings"};   // the flags' order: chest, feet, hands, legs
    for (const auto& [slot, flags] : hides)
        for (int k = 0; k < 4; ++k)
            if (flags & (kHideFlagChest << k)) worn.emplace(kParts[k], slot);
    return worn;
}

bool worn_hides_hair(Context& ctx, const CharacterManifest& m) {
    for (const ManifestPiece& p : m.pieces)
        if (is_armor(p) && !aquatic(p.slot) && p.status != character::PieceStatus::NoSkin && p.skin_token)
            if (const composite::CompositeFileData* fd = ctx.entry(p.skin_token); fd && (fd->hide_flags & kHideFlagHair))
                return true;
    return false;
}

std::vector<const ManifestPiece*> armor_pieces(const CharacterManifest& m) {
    std::vector<const ManifestPiece*> out;
    for (const ManifestPiece& p : m.pieces)
        if (is_armor(p) && !aquatic(p.slot) && p.status != character::PieceStatus::NoSkin) out.push_back(&p);
    return out;
}

} // namespace

namespace {

bool export_character(ModelPreview model, const std::string& path, const AssemblyOptions& opt, std::string* error,
                      CharacterGlb* out, exportgltf::GltfExportResult* written,
                      std::shared_ptr<exportgltf::ExportPngs> pngs) {
    // mirror_x drops clips; with animations on they are mirrored alongside instead.
    std::vector<castlemist::granny::Anim> clips;
    std::vector<uint32_t> banks;
    if (opt.animations) {
        clips = std::move(model.animClips);
        banks = std::move(model.animClipBank);
    }
    detail::mirror_x(model);  // GW2 is left-handed: un-mirror for glTF
    if (opt.animations && !clips.empty()) {
        detail::mirror_x(clips);
        model.animClips = std::move(clips);
        model.animClipBank = std::move(banks);
        model.hasAnimation = true;
    }
    // GW2 characters stand along -Z; the avatar should stand along glTF +Y,
    // still facing +Z: -90 about X, then 180 about the forward axis. Units stay
    // GW2's (inches) unless asked for metres.
    exportgltf::GltfExportOptions gopts;
    gopts.rootRotation = {0.0, -0.70710678, 0.70710678, 0.0};
    gopts.rootScale = opt.metres ? 0.0254 : 1.0;
    // GW2 clips are authored at 30 fps (their durations are whole 30ths of a second): sampled at
    // that rate, every key lands on a GW2 frame (castlemist_vrchat.py runs Blender at 30 too).
    // Rebased clips are keyed at exactly these samples (clip_rebase.h).
    gopts.animFps = kCharacterClipFps;
    gopts.cancel = opt.cancel;
    if (out) gopts.glbBytes = &out->bytes;
    gopts.pngs = std::move(pngs);
    exportgltf::GltfExportResult g = exportgltf::export_model_gltf(model, path, gopts);
    if (!g.ok && error) *error = "glTF export failed: " + g.error;
    const bool ok = g.ok;
    if (ok && out) {  // copies: `written` below still gets the whole result
        out->jointNodes = g.jointNodes;
        out->animationClips = g.animationClips;
        out->textureImages = g.textureImages;
        out->materialSlotMaps = g.materialSlotMaps;
    }
    if (written) *written = std::move(g);
    return ok;
}

}  // namespace

bool write_character_glb(ModelPreview model, const std::string& path, const AssemblyOptions& opt, std::string* error) {
    return export_character(std::move(model), path, opt, error, nullptr, nullptr);
}

bool render_character_glb(ModelPreview model, const std::string& path, const AssemblyOptions& opt, CharacterGlb& out,
                          std::string* error) {
    out = CharacterGlb{};
    return export_character(std::move(model), path, opt, error, &out, nullptr);
}

std::string slot_over(const std::string& part) {
    static const std::map<std::string, std::string> kSlotOver = {
        {"body chest", "Coat"}, {"body feet", "Boots"}, {"body hands", "Gloves"}, {"body legs", "Leggings"},
        {"undergarment top", "Coat"}, {"undergarment bottom", "Leggings"}};
    const auto it = kSlotOver.find(part);
    return it == kSlotOver.end() ? std::string() : it->second;
}

std::string clip_bind_warning(const std::vector<std::string>& changes) {
    if (changes.empty()) return {};
    std::string what;
    for (size_t i = 0; i < changes.size(); ++i) what += (i == 0 ? "" : i + 1 == changes.size() ? " and " : ", ") + changes[i];
    return "animations exported best-effort: " + what + " changed the skeleton's bind pose and the clips could " +
           "not be fully rebased onto it, so some animated poses are off (T05-F01)";
}

CombinedPolicy combined_policy(const AssemblyOptions& opt) {
    CombinedPolicy p;
    // On show (keep_covered_body, game_materials) it is the in-game look; a file holds the whole body, to edit and toggle.
    const bool in_game_look = opt.hide_covered_body || opt.keep_covered_body || opt.game_materials;
    if (!opt.vrchat && !opt.research && !in_game_look) {
        p.hide_body_under_armor = false;
        p.hair_under_helm_scalp_only = false;
        p.pre_armor_body_atlas = true;
        p.named_body_parts = true;
        p.painted_skin = opt.painted_skin;
    }
    if (opt.vrchat || opt.research) {  // the whole body and hair: armor toggles in-game, so nothing is cut
        p.hide_body_under_armor = false;
        p.hair_under_helm_scalp_only = false;
        p.pre_armor_body_atlas = true;  // the body under armor takes the atlas before armor paints it
    }
    if (opt.research) {
        p.drop_shared_holster = false;  // every weapon of the kit, even two on one holster
        p.dat_clip_names = true;        // nothing renamed
    }
    p.vrchat_prepare = opt.vrchat && !opt.research;
    return p;
}

int physique_count(const CharacterManifest& manifest, const std::string& dat_path, std::string* error) {
    AssemblyReport rep;
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, AssemblyOptions{}, rep);
    if (!ctx) {
        if (error) *error = rep.error;
        return 0;
    }
    return static_cast<int>(ctx->race->body_bone_scales.size());
}

std::vector<ImageRgba> look_thumbnails(const CharacterManifest& manifest, const std::string& dat_path, LookPart part,
                                       const AssemblyOptions& options, int size, std::string* error,
                                       std::vector<ImageRgba>* without) {
    AssemblyReport rep;
    AssemblyOptions opt = options;
    opt.weapons = WeaponPlacement::None;
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, opt, rep);
    if (!ctx) {
        if (error) *error = rep.error;
        return {};
    }
    auto choices = &composite::CompositeRace::faces;
    auto index = &AssemblyOptions::face;
    const char* name = "face";  // the build's name for the part
    switch (part) {
    case LookPart::Face: break;
    case LookPart::Hair:
        choices = &composite::CompositeRace::hair_styles;
        index = &AssemblyOptions::hair;
        name = "hair";
        break;
    case LookPart::Ears:
        choices = &composite::CompositeRace::ears;
        index = &AssemblyOptions::ears;
        name = "ears";
        opt.hair = -1;  // the ears unhidden by hair
        break;
    case LookPart::Beard:
        choices = &composite::CompositeRace::beards;
        index = &AssemblyOptions::beard;
        name = "beard";
        break;
    }
    Selection sel;
    sel.body_parts = false;
    sel.preview = true;
    sel.hair_under_helm_scalp_only = false;
    std::vector<size_t> marked;
    if (without) {
        without->clear();
        sel.mark = name;
        sel.marked = &marked;
    }
    // Faces and beards head-on, ears from the side, hair three-quarter from above.
    const ThumbnailView view = part == LookPart::Face || part == LookPart::Beard ? front_view()
                               : part == LookPart::Ears                          ? side_view()
                                                                                 : three_quarter_top_view();
    std::vector<ImageRgba> out;
    for (size_t i = 0; i < (ctx->race->*choices).size(); ++i) {
        opt.*index = static_cast<int>(i);
        if (!ctx->entry((ctx->race->*choices)[i])) {  // a style with no model in this dat: a crossed-out tile
            out.push_back(missing_thumbnail(size));
            if (without) without->push_back(out.back());
            continue;
        }
        AssemblyReport r;
        marked.clear();
        ModelPreview head = build(*ctx, manifest, opt, sel, r);
        out.push_back(render_thumbnail(head, size, view));
        if (without) {  // the same head, atlas and framing (every vertex stays), the part's triangles not drawn
            for (size_t mi : marked) head.meshes[mi].indices.clear();
            without->push_back(render_thumbnail(head, size, view));
        }
    }
    return out;
}

std::vector<ImageRgba> pattern_thumbnails(const CharacterManifest& manifest, const std::string& dat_path,
                                          std::array<uint8_t, 3> skin_rgb, std::array<uint8_t, 3> pattern_rgb, int size,
                                          std::string* error) {
    AssemblyReport rep;
    AssemblyOptions opt;
    opt.weapons = WeaponPlacement::None;
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, opt, rep);
    if (!ctx) {
        if (error) *error = rep.error;
        return {};
    }
    std::vector<ImageRgba> out;
    for (const auto& files : ctx->race->skin_patterns) {
        ModelTextureCPU mask;
        ImageRgba img{size, size / 2, std::vector<uint8_t>(static_cast<size_t>(size) * (size / 2) * 4, 255)};
        if (files[0] && decode_texture_full(ctx->dat, files[0], mask) && mask.width > 0) {
            const ImageRgba m = resize_bilinear(ImageRgba{mask.width, mask.height, mask.rgba}, img.w, img.h);
            for (size_t t = 0; t + 3 < img.px.size(); t += 4) {
                const float w = m.px[t] / 255.0f;
                for (int c = 0; c < 3; ++c)
                    img.px[t + c] = static_cast<uint8_t>(skin_rgb[c] + (pattern_rgb[c] - skin_rgb[c]) * w + 0.5f);
            }
        }
        out.push_back(std::move(img));
    }
    return out;
}

const char* const kWeaponSlots[6] = {"WeaponA1", "WeaponA2", "WeaponB1", "WeaponB2", "WeaponAquaticA", "WeaponAquaticB"};

std::vector<std::string> choose_holsters(const std::vector<std::string>& slots,
                                         const std::vector<std::vector<std::string>>& stow_joints) {
    // The body holster a weapon stow joint goes to.
    auto holster = [](const std::string& joint) -> std::string {
        for (const AttachPair& p : kStow)
            if (joint == p.weapon) return p.body;
        return joint;
    };
    auto off_hand = [](const std::string& slot) { return slot.back() == '2' || slot.back() == 'B'; };
    const size_t n = slots.size();
    std::vector<size_t> pick(n, 0), best;
    long best_score = -1;
    // At most 6 weapons x 4 stow points: try every assignment.
    while (true) {
        long unshared = 0, priority = 0, side = 0;
        std::set<std::string> taken;
        for (size_t i = 0; i < n; ++i) {
            if (stow_joints[i].empty()) continue;
            const std::string& j = stow_joints[i][pick[i]];
            if (taken.insert(holster(j)).second) {
                ++unshared;
                priority += 1L << (n - i);
            }
            const bool right = j.rfind("actionpoint:R", 0) == 0;
            side += right != off_hand(slots[i]);
        }
        const long score = unshared * 1000000 + priority * 100 + side;
        if (score > best_score) {
            best_score = score;
            best = pick;
        }
        size_t i = 0;
        for (; i < n; ++i) {
            if (++pick[i] < std::max<size_t>(stow_joints[i].size(), 1)) break;
            pick[i] = 0;
        }
        if (i == n) break;
    }
    std::vector<std::string> out(n);
    for (size_t i = 0; i < n; ++i)
        if (!stow_joints[i].empty()) out[i] = stow_joints[i][best[i]];
    return out;
}

const char* to_string(WeaponPlacement w) {
    switch (w) {
    case WeaponPlacement::Stowed: return "stowed";
    case WeaponPlacement::Hands: return "hands";
    case WeaponPlacement::None: return "none";
    }
    return "stowed";
}

namespace {

// The combined character's selection, shared by assemble_character and assemble_character_model.
Selection combined_selection(Context& ctx, const CharacterManifest& manifest, const AssemblyOptions& opt) {
    Selection sel;
    sel.armor = armor_pieces(manifest);
    sel.worn = worn_slots(ctx, manifest);
    sel.hair_hidden = worn_hides_hair(ctx, manifest);
    sel.back = true;
    sel.weapons.assign(std::begin(kWeaponSlots), std::end(kWeaponSlots));
    const CombinedPolicy policy = combined_policy(opt);
    sel.drop_shared_holster = policy.drop_shared_holster;
    sel.hide_body_under_armor = policy.hide_body_under_armor;
    sel.hair_under_helm_scalp_only = policy.hair_under_helm_scalp_only;
    sel.pre_armor_body_atlas = policy.pre_armor_body_atlas;
    sel.named_body_parts = policy.named_body_parts;
    sel.painted_skin = policy.painted_skin;
    return sel;
}

void list_clips(const ModelPreview& model, AssemblyReport& rep) {
    for (size_t i = 0; i < model.animClips.size(); ++i)
        rep.clips.push_back({model.animClips[i].name, model.animClips[i].duration,
                             i < model.animClipTokens.size() ? model.animClipTokens[i] : 0});
}

}  // namespace

void finish_combined_character(ModelPreview model, const std::string& glb_path, const AssemblyOptions& opt,
                               std::vector<std::string> clip_bind_changes, AssemblyReport& rep) {
    auto note = [&](const std::string& what) {
        if (std::find(clip_bind_changes.begin(), clip_bind_changes.end(), what) == clip_bind_changes.end())
            clip_bind_changes.push_back(what);
    };
    std::vector<std::pair<std::string, std::string>> maps;
    std::shared_ptr<exportgltf::ExportPngs> pngs;   // one PNG per picture for the maps and the .glb
    if (opt.vrchat) {
        ClipRebaseReport clips;
        rep.physbone_chains = make_vrchat_ready(model, &rep.vrchat_prep,
                                                opt.vrchat_keep_actionpoints ? kVrchatActionpoints
                                                                             : std::vector<std::string>{},
                                                &clips);
        if (!model.animClips.empty() && !clips.holds()) note("VRChat joint folding (Spine02, Pelvis, twist bones)");
        std::string map_error;
        pngs = std::make_shared<exportgltf::ExportPngs>();
        pngs->encode_textures(model.textures, opt.cancel);
        if (stopped(opt, &rep)) return;
        write_vrchat_maps(model, glb_path, &maps, &map_error, pngs.get());
        if (!map_error.empty()) {
            rep.error = "VRChat texture maps: " + map_error;
            return;
        }
    }
    if (std::string w = clip_bind_warning(clip_bind_changes); !w.empty()) rep.warnings.push_back(std::move(w));
    exportgltf::GltfExportResult written;
    const bool glbOk = write_glb(model, glb_path, opt, rep, &written, std::move(pngs));
    rep.missingTextures = std::move(written.missingTextures);
    if (!glbOk) return;
    if (opt.vrchat) {  // the avatar manifest describes what the .glb carries
        std::vector<AvatarClip> clips;
        for (const AssemblyClip& c : rep.clips) clips.push_back({c.name, c.duration, c.token});
        describe_avatar_export(model, written, maps, clips, rep.vrchat_prep);
    }
    rep.joints = model.joints.size();
    rep.ok = true;
}

AssemblyReport assemble_character(const CharacterManifest& manifest, const std::string& dat_path,
                                  const std::string& glb_path, const AssemblyOptions& opt) {
    AssemblyReport rep;
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, opt, rep);
    if (!ctx) return rep;
    const Selection sel = combined_selection(*ctx, manifest, opt);
    ModelPreview model = build(*ctx, manifest, opt, sel, rep);
    if (stopped(opt, &rep)) return rep;
    list_clips(model, rep);
    if (opt.research) {  // the rig as built: no VRChat preparation, the sidecar beside the .glb
        // Q35: a physique with animations exports best-effort, with the warning (T05-F01).
        if (std::string w = clip_bind_warning(ctx->clip_bind_changes); !w.empty()) rep.warnings.push_back(std::move(w));
        json parts = json::array();
        for (const AssemblyPart& p : rep.parts)
            parts.push_back({{"part", p.name}, {"status", p.status}, {"reason", p.reason}, {"mesh", p.mesh}});
        const json source{{"manifest", research_manifest(manifest, opt.research_identity)},
                          {"raceKey", ctx->race_key},
                          {"skeletonFile", ctx->race->skeleton_file},
                          {"parts", parts}};
        if (!write_research_export(model, glb_path, opt, source, &rep.error)) return rep;
        rep.joints = model.joints.size();
        rep.ok = true;
        return rep;
    }
    finish_combined_character(std::move(model), glb_path, opt, ctx->clip_bind_changes, rep);
    return rep;
}

namespace {

AssemblyReport compose_in(Context& ctx, const CharacterManifest& manifest, ModelPreview& out, const AssemblyOptions& opt,
                          AssemblyReport rep) {
    const Selection sel = combined_selection(ctx, manifest, opt);
    out = build(ctx, manifest, opt, sel, rep);
    if (stopped(opt, &rep)) return rep;
    list_clips(out, rep);
    if (std::string w = clip_bind_warning(ctx.clip_bind_changes); !w.empty()) rep.warnings.push_back(std::move(w));
    rep.joints = out.joints.size();
    rep.ok = true;
    return rep;
}

}  // namespace

AssemblyReport assemble_character_model(const CharacterManifest& manifest, const std::string& dat_path,
                                        ModelPreview& out, const AssemblyOptions& opt) {
    AssemblyReport rep;
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, opt, rep);
    if (!ctx) return rep;
    return compose_in(*ctx, manifest, out, opt, std::move(rep));
}

struct CharacterComposer::Impl {
    std::unique_ptr<Context> ctx;
    std::string key;
};
CharacterComposer::CharacterComposer() : impl_(std::make_unique<Impl>()) {}
CharacterComposer::~CharacterComposer() = default;
void CharacterComposer::clear() { impl_->ctx.reset(); }

AssemblyReport CharacterComposer::compose(const CharacterManifest& manifest, const std::string& dat_path, ModelPreview& out,
                                          const AssemblyOptions& opt) {
    // All open_context() reads, but the weapons.
    std::error_code ec;
    const fs::path file = from_utf8(dat_path);
    std::string key = dat_path + '|' + std::to_string(fs::file_size(file, ec)) + '|' +
                      std::to_string(fs::last_write_time(file, ec).time_since_epoch().count()) + '|' + manifest.race +
                      manifest.gender + '|' + std::to_string(opt.skin_style) + (opt.game_materials ? "g" : "") +
                      (opt.animations ? "a" : "") + (combined_policy(opt).dat_clip_names ? "d" : "") + (opt.face_morphs ? "f" : "");
    for (const auto& [token, name] : opt.clip_select) key += '|' + std::to_string(token) + '=' + name;
    for (const std::string& p : opt.clip_prefixes) key += "|p" + p;
    AssemblyReport rep;
    Context* ctx = impl_->ctx.get();
    if (!ctx || key != impl_->key) {
        impl_->ctx.reset();
        CharacterManifest unarmed = manifest;   // the weapons are placed below, from what is kept
        std::erase_if(unarmed.pieces, [](const ManifestPiece& p) { return p.slot.starts_with("Weapon"); });
        impl_->ctx = open_context(unarmed, dat_path, opt, rep);
        if (!impl_->ctx) return rep;
        impl_->key = std::move(key);
        ctx = impl_->ctx.get();
        ctx->keep = true;
    }
    ++ctx->build_no;
    if (opt.face_morphs) ctx->face = load_face_rig(ctx->dat, *ctx->race, opt.face);   // the regions are the face's
    ctx->surfaces.next_build();
    ctx->stop_with(opt);
    ctx->weapons.clear();
    ctx->clip_bind_changes.clear();
    plan_weapons(*ctx, manifest, opt);
    rep = compose_in(*ctx, manifest, out, opt, std::move(rep));
    ctx->weapons.clear();   // they point into `manifest`
    if (rep.ok) ctx->drop_unused();   // a stopped build did not get to all it needs
    return rep;
}

AssemblyReport assemble_character_separate(const CharacterManifest& manifest, const std::string& dat_path,
                                           const std::string& out_dir, const AssemblyOptions& opt) {
    AssemblyReport rep;
    if (opt.research) {
        rep.error = "the research export is one combined file (assemble_character)";
        return rep;
    }
    std::unique_ptr<Context> ctx = open_context(manifest, dat_path, opt, rep);
    if (!ctx) return rep;
    std::error_code ec;
    fs::create_directories(from_utf8(out_dir), ec);
    if (ec) {
        rep.error = "cannot create " + out_dir + ": " + ec.message();
        return rep;
    }
    auto write = [&](const ModelPreview& m, const std::string& file) {
        return !stopped(opt, &rep) && write_glb(m, to_utf8(from_utf8(out_dir) / from_utf8(file)), opt, rep);
    };

    // The body: everything bare, the head with its full hair.
    Selection body;
    body.hide_body_under_armor = false;
    body.hair_under_helm_scalp_only = false;
    body.file = "body.glb";
    ModelPreview body_model = build(*ctx, manifest, opt, body, rep);
    if (!write(body_model, body.file)) return rep;
    rep.joints = body_model.joints.size();

    // Each piece on its own, on the same skeleton.
    int n = 0;
    auto piece_file = [&](const std::string& slot, const std::string& skin) {
        char prefix[8];
        std::snprintf(prefix, sizeof prefix, "%02d_", ++n);
        return prefix + sanitize(slot) + "_" + sanitize(skin) + ".glb";
    };
    for (const ManifestPiece* p : armor_pieces(manifest)) {
        Selection s;
        s.body_meshes = false;  // bare-body textures still go in: the piece's skin patches sample them
        s.head = false;
        s.armor = {p};
        s.file = piece_file(p->slot, p->skin_name);
        ModelPreview m = build(*ctx, manifest, opt, s, rep);
        if (stopped(opt, &rep)) return rep;
        if (m.meshes.empty()) continue;  // dropped (reported)
        if (!write(m, s.file)) return rep;
    }
    if (opt.aquatic)
        if (const ManifestPiece* aq = find_slot(manifest, "HelmAquatic");
            aq && is_armor(*aq) && aq->status != character::PieceStatus::NoSkin) {
            Selection s;
            s.body_meshes = false;
            s.head = false;
            s.armor = {aq};
            s.file = piece_file(aq->slot, aq->skin_name);
            ModelPreview m = build(*ctx, manifest, opt, s, rep);
            if (stopped(opt, &rep)) return rep;
            if (!m.meshes.empty() && !write(m, s.file)) return rep;
        }
    if (const ManifestPiece* back = find_slot(manifest, "Backpack"); back && !back->file_ids.empty()) {
        Selection s;
        s.body_meshes = false;
        s.head = false;
        s.back = true;
        s.file = piece_file("Backpack", back->skin_name);
        ModelPreview m = build(*ctx, manifest, opt, s, rep);
        if (stopped(opt, &rep)) return rep;
        if (!m.meshes.empty() && !write(m, s.file)) return rep;
    }
    for (const char* slot : kWeaponSlots) {
        const ManifestPiece* w = find_slot(manifest, slot);
        if (!w || w->file_ids.empty()) continue;
        Selection s;
        s.body_meshes = false;
        s.head = false;
        s.weapons = {slot};
        s.file = piece_file(slot, w->skin_name);
        ModelPreview m = build(*ctx, manifest, opt, s, rep);
        if (stopped(opt, &rep)) return rep;
        if (!m.meshes.empty() && !write(m, s.file)) return rep;
    }
    rep.ok = true;   // a Cancel after the last file changes nothing
    return rep;
}

} // namespace castlemist::ripper
