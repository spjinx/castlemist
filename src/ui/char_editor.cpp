/// @file
/// @brief The Character Creation editor's controller (castlemist/ui/char_editor.h).

#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_random.h"
#include "castlemist/ui/char_wardrobe.h"

#include "detail/app_state.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <functional>
#include <tuple>
#include <utility>

#include "castlemist/armor/dress.h"
#include "castlemist/character/resolver.h"
#include "castlemist/exportgltf/png_cache.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/render/character_rig.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/character_export.h"
#include "castlemist/ripper/dye.h"
#include "castlemist/character/guild_emblem.h"
#include "castlemist/ripper/guild_emblem.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/shader_dye.h"
#include "castlemist/ripper/worn_live.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::char_editor {

namespace bv = castlemist::gw2bgfxview;
namespace ch = castlemist::render::character;

namespace {

constexpr int kBase = bv::kBaseSlot;  // + 0..3 chest, feet, hands, legs skin; + 4 ears

/// + a slot: the overlap mesh of the piece in it (gauntlets up the forearm, greaves up the
/// shin), a model of its own that comes and goes with the piece.
constexpr int kOverlap = kBase + 100;

/// + a slot: the outfit's own piece for it, over the armor the slot holds; and that piece's overlap mesh.
constexpr int kOutfit = kBase + 200, kOutfitOverlap = kBase + 300;
constexpr int kOutfitCoat = kOutfit + (int)Slot::Chest, kOutfitHelm = kOutfit + (int)Slot::Head;

int overlap_of(int slot) { return slot >= kOutfit ? kOutfitOverlap + slot - kOutfit : kOverlap + slot; }

constexpr Slot kHands[] = {Slot::MainHand, Slot::OffHand, Slot::Shield};   // what a weapon set has

/// The skin @p asked is for; 0 for a model file.
uint32_t skin_named(const SlotRequest& asked) {
    return asked.kind == SourceKind::Skin ? (uint32_t)std::strtoul(asked.text.c_str(), nullptr, 10) : 0;
}

/// The piece an overlap mesh belongs to; any other slot as it is.
int piece_slot(int slot) {
    return slot >= kOutfitOverlap ? kOutfit + slot - kOutfitOverlap : slot >= kOverlap && slot < kOutfit ? slot - kOverlap : slot;
}

/// Weapons and back items stay as they are.
bool takes_infusion(int slot) { return slot >= ch::kSlotCount || !ch::is_socket_slot((Slot)slot); }

/// The editor's slot a surface slot stands for: an outfit's pieces are all the Outfit slot's.
int editor_slot(int slot) { return slot >= kOutfit ? (int)Slot::Outfit : piece_slot(slot); }

bool is_weapon(int slot) { return slot == (int)Slot::MainHand || slot == (int)Slot::OffHand || slot == (int)Slot::Shield; }

std::vector<std::string> joint_names(const ModelPreview& m) {
    std::vector<std::string> out;
    for (const ModelJoint& j : m.joints) out.push_back(j.name);
    return out;
}

/// Armor, or an outfit's piece, and not its overlap mesh.
bool is_garment(int slot) {
    if (slot >= kOutfitOverlap) return false;
    const Slot s = (Slot)(slot >= kOutfit ? slot - kOutfit : slot);
    return s == Slot::Head || s == Slot::Shoulders || s == Slot::Chest || s == Slot::Gloves || s == Slot::Legs || s == Slot::Boots;
}

constexpr int kEars = kBase + 4;
constexpr int kBeard = kBase + 5;   // a ripped character's (load_manifest)

bool is_skin_part(int slot) {
    return (slot >= kBase && slot < kOverlap && slot != kBeard) || slot == (int)Slot::Face;
}

constexpr int kAtlasSide = 1024;

/// The order parts are painted into the shared atlas: the bare body and ears, the
/// face and hair, then the worn pieces (as the Ripper paints the body under them).
int paint_rank(int slot) {
    if (slot >= kOutfit) {
        // The leggings, then the coat, paint the cuffs their hideFlags take of the gloves and boots.
        const int s = piece_slot(slot) - kOutfit;
        return 100 + (s == (int)Slot::Legs ? 50 : s == (int)Slot::Chest ? 51 : s);
    }
    if (slot >= kOverlap) return 60 + slot - kOverlap;
    if (slot >= kBase) return slot - kBase;
    if (slot == (int)Slot::Face) return 50;
    if (slot == (int)Slot::Hair) return 51;
    return 60 + slot;
}

/// An empty atlas: mid-grey diffuse, or the flat tangent-space normal.
ModelTextureCPU blank_atlas(const ModelTextureCPU& like, bool normal) {
    ModelTextureCPU t = like;
    t.width = t.height = kAtlasSide;
    t.rgba.assign((size_t)kAtlasSide * kAtlasSide * 4, normal ? 255 : 128);
    if (normal)
        for (size_t i = 0; i < t.rgba.size(); i += 4) t.rgba[i] = t.rgba[i + 1] = 128;
    else
        for (size_t i = 3; i < t.rgba.size(); i += 4) t.rgba[i] = 255;
    return t;
}

const ModelTextureCPU& empty_atlas(bool normal) {
    static const ModelTextureCPU diffuse = blank_atlas({}, false), flat = [] {
        ModelTextureCPU like;
        like.isNormal = true;
        return blank_atlas(like, true);
    }();
    return normal ? flat : diffuse;
}

/// Paints @p rects of @p from into @p into (both atlas-sized): replacing them (body and
/// armour, whose alpha is a cut-out), over them by the texture's alpha, alpha the larger of
/// the two (hair and undergarments), or its own kept (paint on skin), or only where it is solid, as the Ripper's
/// atlas does.
void paint_rects(const ModelTextureCPU& from, const std::vector<std::array<uint32_t, 4>>& rects, ModelTextureCPU& into,
                 castlemist::ripper::BlitMode mode = castlemist::ripper::BlitMode::Replace) {
    using castlemist::ripper::BlitMode;
    if (from.width != kAtlasSide || from.height != kAtlasSide) return;
    for (const auto& r : rects) {
        const uint32_t x1 = std::min<uint32_t>(r[2], kAtlasSide), y1 = std::min<uint32_t>(r[3], kAtlasSide);
        for (uint32_t y = r[1]; y < y1; ++y)
            for (uint32_t x = r[0]; x < x1; ++x) {
                const size_t at = ((size_t)y * kAtlasSide + x) * 4;
                const uint8_t* src = &from.rgba[at];
                uint8_t* dst = &into.rgba[at];
                if (mode == BlitMode::Cutout && src[3] < castlemist::ripper::kSolidAlpha) continue;
                if (mode != BlitMode::Over && mode != BlitMode::Colour) {
                    std::copy(src, src + 4, dst);
                    continue;
                }
                const unsigned a = src[3];
                for (int c = 0; c < 3; ++c) dst[c] = (uint8_t)((src[c] * a + dst[c] * (255 - a) + 127) / 255);
                if (mode == BlitMode::Over) dst[3] = std::max(dst[3], src[3]);
            }
    }
}

/// "HumanFemale" -> "Human", "Female", as a manifest names them.
std::pair<std::string, std::string> race_and_gender(const std::string& name) {
    const size_t split = std::min(name.find_first_of("FM", 1), name.size());
    return {name.substr(0, split), name.substr(split)};
}

} // namespace

void tint_rgba(std::vector<uint8_t>& rgba, Rgb tint) {
    if (tint == Rgb{}) return;
    for (size_t i = 0; i + 3 < rgba.size(); i += 4) {
        rgba[i] = (uint8_t)((rgba[i] * tint.r + 127) / 255);
        rgba[i + 1] = (uint8_t)((rgba[i + 1] * tint.g + 127) / 255);
        rgba[i + 2] = (uint8_t)((rgba[i + 2] * tint.b + 127) / 255);
    }
}

std::string race_label(const std::string& name) {
    std::string out;
    for (char c : name) {
        if (c >= 'A' && c <= 'Z' && !out.empty()) out += ' ';
        out += c;
    }
    return out;
}

bool is_playable_race(const std::string& name) {
    static const char* const kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    for (const char* r : kRaces)
        for (const char* g : {"Male", "Female"})
            if (name == std::string(r) + g) return true;
    return false;
}

std::string token_name(uint64_t token) {
    std::string out;
    while (token) {
        const unsigned c = (unsigned)(token & 31);
        out += c >= 1 && c <= 26 ? (char)('a' + c - 1) : c > 26 ? (char)('0' + c - 26) : '_';
        token >>= 5;
    }
    return out;
}

/// What the editor keeps of an equipped model: its pristine texture, for re-tints,
/// and the atlas rects that are its own (none: self-textured).
struct Editor::Piece {
    uint32_t model = 0;
    uint64_t token = 0;   // which of the race's pieces it is; 0 when only the model is known
    std::optional<ModelTextureCPU> diffuse, normal;
    std::vector<std::array<uint32_t, 4>> rects;
    std::optional<ModelTextureCPU> skin_layer;   // painted on the skin (ArmorPreviewTextures)
    std::vector<std::array<uint32_t, 4>> skin_rects, solid_rects;
    bool by_slots = false;   // `rects` are its slots, not a guess by its UVs, which can reach another piece's
    bool over = false;   // painted over what is under it by its alpha (hair, undergarments)
    std::vector<std::array<uint32_t, 4>> normal_rects;   // `rects` it has normals for: hair none for the face
    std::set<int> skin_materials;   // the file's materials of its bare skin (the scalp under the hair)
};

struct Editor::Garment {
    Slot slot = Slot::Chest;
    uint32_t model = 0;
    uint64_t token = 0;   // 0: a coat known by its model alone
    std::optional<std::vector<castlemist::character::ManifestDye>> dyes;   // none: Dye Remover
};

/// A model to read as slot `slot` wears it.
struct Editor::Want {
    int slot = 0;
    uint32_t model = 0;
    castlemist::ripper::PieceOf piece;   // pieces can share a model, each with its own texture
    std::vector<castlemist::character::ManifestDye> dyes;
    std::optional<castlemist::ripper::ColorMatrix> skin;
    // Hair and armor: a body part of the race, whose material tells the scalp and the skin; hair: the face's
    // place in the atlas.
    uint32_t body = 0;
    std::vector<castlemist::composite::BlitRect> face;
    /// Armor: where its Composite entry says what of it lives, and a body part with the race's bones.
    std::shared_ptr<const castlemist::composite::Composite> comp;
    size_t race = 0;   // of `comp`
    uint32_t bones = 0;
    uint64_t entry = 0;   // its Composite entry: piece.token, or found by its model
    uint32_t skin_id = 0;
    bool in_hand = false;   // a weapon's

    /// Whether it reads the same (`body` and `face` follow from the model).
    bool same(const Want& o) const {
        const auto shift = [](const castlemist::character::ManifestDye& d) {
            const castlemist::character::DyeShift s = d.shift.value_or(castlemist::character::DyeShift{});
            return std::make_tuple(d.slot, d.shift.has_value(), s.brightness, s.contrast, s.hue, s.saturation, s.lightness);
        };
        return slot == o.slot && model == o.model && piece.token == o.piece.token && piece.race == o.piece.race && skin == o.skin && piece.skin == o.piece.skin && entry == o.entry && skin_id == o.skin_id && in_hand == o.in_hand &&
               std::equal(dyes.begin(), dyes.end(), o.dyes.begin(), o.dyes.end(),
                          [&](const auto& a, const auto& b) { return shift(a) == shift(b); });
    }
};

/// A model read: what equip_model() puts on.
struct Editor::Part {
    bool stand_in = false;   // a painted beard's: nothing to draw
    std::vector<ModelMeshCPU> cloth;
    std::vector<std::string> bones;   // the cloth's vertices count by them
    std::optional<ModelTextureCPU> diffuse, normal;
    std::vector<std::array<uint32_t, 4>> rects;
    std::optional<ModelTextureCPU> skin_layer;
    std::vector<std::array<uint32_t, 4>> skin_rects, solid_rects;
    std::set<int> skin_materials;
    bool by_slots = false;
    bool loaded = false;   // the model is there and has something to draw
    std::shared_ptr<const castlemist::extract::WornLive> live;
};

struct Editor::Head {
    std::string dat_path;
    castlemist::character::CharacterManifest manifest;   // the race
    castlemist::ripper::AssemblyOptions look;
    int slot = 0;                       // the one that changes
    std::map<int, uint32_t> models;     // the face and the hair it shows
};

struct Editor::Wanted {
    std::vector<Want> parts;
    std::shared_ptr<const Head> head;
};

struct Editor::Stock {
    std::vector<std::pair<Want, std::shared_ptr<Part>>> parts;
    std::shared_ptr<const Head> head;
    std::optional<Bare> bare;   // it, painted
    std::map<int, size_t> first;   // a Change's: by slot, the pick that was read
    size_t look = 0;               // the same for its look
};

struct Editor::Held {
    uint32_t model = 0;
    uint64_t token = 0;
    std::optional<std::vector<castlemist::character::ManifestDye>> dyes;
    uint32_t dyed_back = 0;   // the back item's skin the dyes are for
    bool hidden = false;
    std::optional<SlotRequest> request;
    std::string note;
    std::vector<uint32_t> candidates;
};

struct Editor::Bag {
    int set = 0;   // in the hands: its weapons are in the slots, and its place here is empty
    std::array<std::map<int, Held>, kWeaponSets> away;
};

struct Editor::Rest {
    std::shared_ptr<const Plan> plan;
    std::vector<std::pair<int, uint32_t>> race;   // the race's own parts: slot, model
    size_t next = 0;                              // in race, then in the plan's pieces
};

struct Editor::Plan {
    int race = -1;
    bool by_hand = true;
    uint32_t rig_file = 0;
    std::string dat_path;
    castlemist::character::CharacterManifest manifest;
    castlemist::character::WornOutfit outfit;   // over what the manifest wears
    castlemist::ripper::AssemblyOptions look;
    std::shared_ptr<const Extras> extras;   // null: none
    std::shared_ptr<const castlemist::composite::Composite> comp;
    int comp_race = 0;   // its place in comp
    Wanted parts;        // the race's own, then the worn ones
    std::shared_ptr<const castlemist::ripper::AssemblyOptions> shared_look;   // plan_bare(): the state's own
    int weapon_set = 0;

    /// The slot @p key goes in; nullopt for a weapon of another set too.
    std::optional<Slot> slot_of(const std::string& key) const {
        if (const auto at = weapon_place(key)) return at->first == weapon_set ? std::optional(at->second) : std::nullopt;
        return slot_for_manifest(key);
    }
};

struct Editor::Groundwork {
    std::shared_ptr<bv::CharacterRig> rig;
    std::optional<Bare> bare;
    std::shared_ptr<Stock> parts;
    std::shared_ptr<ModelPreview> joints;   // the race's rig, its joints alone
    std::optional<castlemist::face::SliderSet> sliders;
    std::shared_ptr<const castlemist::infusion::Effects> infusion;
    EmblemPicture emblem;
    std::string error;
};

std::optional<Rgb> Editor::tint_for(int slot) const {
    if (is_skin_part(slot)) return skin_;
    auto c = colors_.find(editor_slot(slot));
    return c == colors_.end() ? std::nullopt : std::optional<Rgb>(c->second);
}

// Whether the bare atlas already shows this part.
bool Editor::in_bare(int slot, const Piece& piece) const {
    if (!bare_ || slot >= kOverlap) return false;
    if (rebuilding_) return true;
    const auto it = bare_->models.find(slot);
    return it != bare_->models.end() && it->second == piece.model;
}

// The character atlas as the game composes it: every part that sits in it painted
// into its own rects, in paint order, each with its preview tint. One part's
// meshes can sample another's rects (a garment's bare skin, the body the face's).
void Editor::compose(const Parts& parts, std::optional<ModelTextureCPU>& diffuse,
                     std::optional<ModelTextureCPU>& normal) const {
    using castlemist::ripper::BlitMode;
    std::vector<std::pair<int, int>> order;  // rank, slot
    const std::vector<int> on = worn(parts);
    // A piece whose hideFlags take a place of another's (a coat's cuffs, the gloves') paints it after them: the
    // Ripper leaves that place to it. The coat goes last, as it can take the others' too.
    const auto taker = [&](int slot) {
        if (slot >= kOutfit || std::find(on.begin(), on.end(), slot) == on.end()) return 0;
        const uint32_t takes = hides(*parts.at(slot));
        for (const int by : on) {
            if (by == slot) continue;
            for (const size_t place : own_places(*parts.at(by)))
                if (takes >> place & 1u) return slot == (int)Slot::Chest ? 30 : 20;
        }
        return 0;
    };
    for (const auto& [slot, piece] : parts)
        if (piece && piece->diffuse && !piece->rects.empty() && shows(parts, slot))
            order.emplace_back(paint_rank(slot) + (piece->by_slots ? taker(piece_slot(slot)) : 0), slot);
    std::sort(order.begin(), order.end());
    diffuse.reset();
    normal.reset();
    if (bare_) {
        diffuse = bare_->diffuse;
        normal = bare_->normal;
        for (const auto& [rank, slot] : order)
            if (const std::optional<Rgb> t = tint_for(slot); t && in_bare(slot, *parts.at(slot))) {
                ModelTextureCPU d = bare_->diffuse;
                tint_rgba(d.rgba, *t);
                paint_rects(d, parts.at(slot)->rects, *diffuse);
            }
    }
    for (const auto& [rank, slot] : order) {
        const Piece& p = *parts.at(slot);
        if (in_bare(slot, p)) continue;
        if (!diffuse) diffuse = blank_atlas(*p.diffuse, false);
        ModelTextureCPU d = *p.diffuse;
        if (const std::optional<Rgb> t = tint_for(slot)) tint_rgba(d.rgba, *t);
        paint_rects(d, p.rects, *diffuse, p.over ? BlitMode::Over : BlitMode::Replace);
        if (p.normal && !p.normal_rects.empty()) {
            if (!normal) normal = blank_atlas(*p.normal, true);
            paint_rects(*p.normal, p.normal_rects, *normal);
        }
        if (p.skin_layer) {
            ModelTextureCPU layer = *p.skin_layer;
            if (const std::optional<Rgb> t = tint_for(slot)) tint_rgba(layer.rgba, *t);
            paint_rects(layer, p.solid_rects, *diffuse, BlitMode::Cutout);
            paint_rects(layer, p.skin_rects, *diffuse, BlitMode::Colour);
        }
    }
}

// Hands the composed atlas to every part on the surface that samples it.
void Editor::share_atlas(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal) {
    std::vector<int> slots;
    for (const auto& [slot, piece] : pieces_)
        if (piece->diffuse && !piece->rects.empty()) slots.push_back(slot);
    if (diffuse && !slots.empty()) bv::set_part_atlases(slots, diffuse, normal ? normal : &empty_atlas(true));
    share_glow();
}

// The pattern's glow for the skin shaders. A garment painted over the skin puts it out there, as in the Ripper's atlas.
void Editor::share_glow() const {
    if (!bare_ || !bare_->glow) return bv::set_character_glow(nullptr);
    ModelTextureCPU glow = *bare_->glow;
    constexpr uint32_t at = castlemist::ripper::kGlowMaskAt, side = castlemist::ripper::kGlowMaskSide;
    static_assert(side == bv::kGlowMaskSide);
    for (const auto& [slot, piece] : pieces_) {
        if (hidden_.count(editor_slot(slot)) || (slot >= kBase && !is_garment(slot)) || !piece->diffuse || piece->over || in_bare(slot, *piece)) continue;
        for (const std::array<uint32_t, 4>& r : piece->rects)
            for (uint32_t y = std::max(r[1], at); y < std::min(r[3], at + side); ++y)
                for (uint32_t x = std::max(r[0], at); x < std::min(r[2], at + side); ++x)
                    std::fill_n(&glow.rgba[((size_t)(y - at) * side + x - at) * 4], 3, uint8_t{0});
    }
    bv::set_character_glow(&glow);
}

// The atlas composed again and shared; each self-textured part gets its own texture, tinted.
void Editor::refresh_atlases() {
    std::optional<ModelTextureCPU> d, n;
    compose(parts(), d, n);
    share_atlas(d ? &*d : nullptr, n ? &*n : nullptr);
    if (atlas_later_) return;   // none of them changed
    for (const auto& [slot, piece] : pieces_) {
        if (!piece->diffuse || !piece->rects.empty()) continue;
        ModelTextureCPU t = *piece->diffuse;
        if (const std::optional<Rgb> tint = tint_for(slot)) tint_rgba(t.rgba, *tint);
        bv::set_part_atlas(slot, &t, nullptr);
    }
}

Editor::Editor(Gw2Dat& dat, bv::View* view) : dat_(dat), view_(view), bag_(std::make_unique<Bag>()) {}
Editor::~Editor() = default;

bool Editor::load_composite(std::string& error) {
    if (comp_) return true;
    std::string why;
    std::optional<castlemist::composite::Composite> c = castlemist::ripper::load_composite(dat_, &why);
    if (!c) {
        error = "the Composite file does not load: " + why;
        return false;
    }
    comp_ = std::make_shared<const castlemist::composite::Composite>(std::move(*c));
    races_.clear();
    race_index_.clear();
    for (size_t i = 0; i < comp_->races.size(); ++i)
        if (is_playable_race(comp_->races[i].name)) {
            races_.push_back(comp_->races[i].name);
            race_index_.push_back((int)i);
        }
    // Every playable piece's token name, for the candidate list.
    for (int ri : race_index_)
        for (const castlemist::composite::CompositeFileData& fd : comp_->races[(size_t)ri].file_data_entries)
            for (uint32_t m : {fd.mesh_base, fd.mesh_overlap})
                if (m) names_.try_emplace(m, token_name(fd.token));
    for (int ri : race_index_)
        for (const castlemist::composite::CompositeFileData& fd : comp_->races[(size_t)ri].file_data_entries)
            if (fd.mesh_base) {
                if (fd.mesh_overlap) overlaps_.try_emplace(fd.mesh_base, fd.mesh_overlap);
                if (fd.hide_flags) hides_.try_emplace(fd.mesh_base, fd.hide_flags);
                types_.try_emplace(fd.mesh_base, fd.type);
            }
    return true;
}

const std::vector<std::string>& Editor::races() {
    std::string why;
    if (!load_composite(why)) last_error_ = why;
    return races_;
}

// Every public call that reaches the surface makes its view the current one.
#define CM_EDITOR_VIEW const bv::ViewScope view_scope(view_)

bool Editor::live() const {
    CM_EDITOR_VIEW;
    return race_ >= 0 && bv::character_mode();
}

// The race's own pieces, then those of the race it shares from (variantRefRace), as the
// Ripper looks them up.
std::vector<const castlemist::composite::CompositeRace*> Editor::piece_sources(int at) const {
    if (!comp_ || at < 0) return {};
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)at]];
    std::vector<const castlemist::composite::CompositeRace*> from = {&r};
    if (const castlemist::composite::CompositeRace* shared = comp_->shared_race(r)) from.push_back(shared);
    return from;
}

std::vector<uint32_t> Editor::race_models(int at, uint64_t token, int slot) const {
    std::vector<uint32_t> out;
    for (const castlemist::composite::CompositeRace* race : piece_sources(at)) {
        for (const castlemist::composite::CompositeFileData& fd : race->file_data_entries) {
            if (fd.token != token) continue;
            // An outfit fills whatever type its piece is; every other slot only its own types.
            if (slot != (int)Slot::Outfit && slot < kBase && ch::slot_for_composite_type(fd.type) != (Slot)slot) continue;
            for (uint32_t m : {fd.mesh_base, fd.mesh_overlap})
                if (m && std::find(out.begin(), out.end(), m) == out.end()) out.push_back(m);
        }
        if (!out.empty()) break;
    }
    return out;
}

// The race's piece for @p token when @p model is its mesh; null when it is not, or without a token.
const castlemist::composite::CompositeFileData* Editor::file_data(int race, uint64_t token, uint32_t model) const {
    if (!token || race < 0 || !comp_) return nullptr;
    const castlemist::composite::CompositeFileData* fd = comp_->piece(comp_->races[(size_t)race_index_[(size_t)race]], token);
    return fd && fd->mesh_base == model ? fd : nullptr;
}

// The places of the shared atlas a piece has as its own.
std::vector<size_t> Editor::own_places(const Piece& piece) const {
    const auto* fd = file_data(race_, piece.token, piece.model);
    const auto type = types_.find(piece.model);
    return castlemist::ripper::armor_slots(fd ? fd->type : type == types_.end() ? uint8_t{0} : type->second,
                                           !fd || fd->mesh_overlap != 0);   // as the export
}

// What a worn piece hides (its hideFlags).
uint32_t Editor::hides(const Piece& piece) const {
    if (const auto* fd = file_data(race_, piece.token, piece.model)) return fd->hide_flags;
    const auto it = hides_.find(piece.model);
    return it == hides_.end() ? 0u : it->second;
}

uint32_t Editor::overlap_model(int race, uint64_t token, uint32_t model) const {
    if (const auto* fd = file_data(race, token, model)) return fd->mesh_overlap;
    const auto it = overlaps_.find(model);
    return it == overlaps_.end() ? 0u : it->second;
}

// The token of the race's piece whose mesh @p model is, 0 when it is none of them.
uint64_t Editor::token_of(uint32_t model, int slot) const {
    for (const castlemist::composite::CompositeRace* race : piece_sources(race_))
        for (const castlemist::composite::CompositeFileData& fd : race->file_data_entries)
            if (fd.mesh_base == model && (slot == (int)Slot::Outfit || ch::slot_for_composite_type(fd.type) == (Slot)slot))
                return fd.token;
    return 0;
}

std::vector<uint32_t> Editor::wardrobe(Slot slot) {
    std::vector<uint32_t> out;
    std::string why;
    if (!load_composite(why) || race_ < 0) return out;
    if (slot == Slot::Outfit) {
        std::vector<uint32_t> ids;
        for (const auto& [id, skins] : castlemist::cmap::outfits()) ids.push_back(id);
        std::sort(ids.begin(), ids.end());
        for (uint32_t id : ids)
            if (!garments(race_, id, 0).empty()) out.push_back(id);
        return out;
    }
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    for (const castlemist::composite::CompositeFileData& fd : r.file_data_entries)
        if (ch::slot_for_composite_type(fd.type) == slot && fd.mesh_base &&
            std::find(out.begin(), out.end(), fd.mesh_base) == out.end())
            out.push_back(fd.mesh_base);
    return out;
}

WardrobePieces wardrobe_pieces(const castlemist::composite::Composite& comp, const castlemist::composite::CompositeRace& race) {
    WardrobePieces out;
    out.race = race.name;
    for (const castlemist::composite::CompositeRace* from : {&race, comp.shared_race(race)}) {
        if (!from) continue;
        for (const castlemist::composite::CompositeFileData& fd : from->file_data_entries)
            if (fd.mesh_base || fd.mesh_overlap) out.pieces.emplace(fd.token, (int)ch::slot_for_composite_type(fd.type));
    }
    for (const castlemist::composite::CompositeRace& any : comp.races)
        if (is_playable_race(any.name))
            for (const castlemist::composite::CompositeFileData& fd : any.file_data_entries)
                if (fd.mesh_base || fd.mesh_overlap) out.any_tokens.insert(fd.token);
    return out;
}

WardrobePieces Editor::pieces() const {
    const auto from = piece_sources(race_);
    return from.empty() ? WardrobePieces{} : wardrobe_pieces(*comp_, *from.front());
}

bool is_model_file(Gw2Dat& dat, uint32_t file) {
    const uint32_t base = file ? get_by_base_id(dat, file) : 0;
    if (!base || base - 1 >= dat.mft_data_list.size()) return false;
    try {
        const MftData& e = dat.mft_data_list[base - 1];
        const std::vector<uint8_t> head = read_entry(dat.file_info.file_path, e, 16);
        return head.size() >= 12 && std::equal(head.begin() + 8, head.begin() + 12, "MODL");
    } catch (const std::exception&) {
        return false;
    }
}

Lookups Editor::lookups(int race) const {
    Lookups lk;
    lk.assets = [key = race >= 0 && race < (int)races_.size() ? races_[(size_t)race] : std::string()](uint32_t type, uint32_t id) {
        std::vector<uint32_t> files = castlemist::cmap::resolve_all(type, id);
        // A back item has a model for each race and sex: this one's first, as in the Ripper (piece_model_file).
        if (type == castlemist::cmap::CONTENT_TYPE_SKIN)
            if (const uint32_t own = castlemist::cmap::back_model(id, key))
                std::stable_partition(files.begin(), files.end(), [&](uint32_t f) { return f == own; });
        return files;
    };
    lk.item_appearances = [](uint32_t item) {
        std::vector<std::pair<uint32_t, uint32_t>> out;
        for (const castlemist::cmap::ContentLink& l : castlemist::cmap::item_links(item)) out.emplace_back(l.type, l.id);
        return out;
    };
    lk.skin_token = [](uint32_t skin) { return castlemist::cmap::skin_token(skin); };
    lk.race_models = [this, race](uint64_t token, Slot slot) { return race_models(race, token, (int)slot); };
    lk.outfit_models = [this, race](uint32_t outfit) {
        std::vector<uint32_t> out;
        for (const Garment& g : garments(race, outfit, 0)) out.push_back(g.model);
        return out;
    };
    lk.is_model = [this](uint32_t file) { return is_model_file(dat_, file); };
    return lk;
}

std::shared_ptr<const Editor::Plan> Editor::plan(int index, std::string& error) {
    if (!load_composite(error)) return nullptr;
    if (index < 0 || index >= (int)races_.size()) {
        error = "no such race";
        return nullptr;
    }
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)index]];
    auto p = std::make_shared<Plan>();
    p->race = index;
    p->rig_file = r.skeleton_file;
    p->dat_path = dat_.file_info.file_path;
    p->comp = comp_;
    p->comp_race = race_index_[(size_t)index];
    std::tie(p->manifest.race, p->manifest.gender) = race_and_gender(races_[(size_t)index]);
    p->look = first_look(index);
    want_plan(*p);
    return p;
}

castlemist::ripper::AssemblyOptions Editor::first_look(int index) const {
    castlemist::ripper::AssemblyOptions look;
    if (index < 0 || index >= (int)races_.size()) return look;
    const auto [race, gender] = race_and_gender(races_[(size_t)index]);
    castlemist::ripper::apply_first_colours(look, race, gender, !content_map_building());
    // The first hair style is the bald one ("baldieha"): show the first with hair.
    const std::vector<uint64_t>& hair = comp_->races[(size_t)race_index_[(size_t)index]].hair_styles;
    for (size_t i = 0; i < hair.size(); ++i)
        if (token_name(hair[i]).rfind("bald", 0) != 0) {
            look.hair = (int)i;
            break;
        }
    return look;
}

Editor::Look Editor::look_of(const castlemist::ripper::AssemblyOptions& look) {
    return {look.face, look.hair, look.ears, look.beard, look.skin_tint, look.hair_tint, look.hair_tint2, look.skin_style};
}

// What build() will put on, as well as can be told before: what it needs besides, it reads itself.
void Editor::want_plan(Plan& p) const {
    Dress as;
    as.race = p.race;
    as.look = look_of(p.look);
    as.underwear = underwear_of(p.race);
    const auto& files = comp_->races[(size_t)p.comp_race].file_data;
    for (const auto& [slot, token] : race_parts(p.race, as.look, true))
        if (const auto it = files.find(token); it != files.end() && it->second.mesh_base)
            p.parts.parts.push_back(want(as, slot, it->second.mesh_base));
    for (const castlemist::character::ManifestPiece& piece : p.manifest.pieces) {
        const std::optional<Slot> slot = p.slot_of(piece.slot);
        if (!slot) continue;
        castlemist::character::ManifestPiece dressed = piece;
        castlemist::character::add_back_dyes(dressed, castlemist::character::CmapAssetLookup{});
        as.dyes[(int)*slot] = dressed.dyes;
        as.skins[(int)*slot] = piece.skin_id;
        Resolution r;
        if (piece.skin_id) r = resolve_source(*slot, SourceKind::Skin, std::to_string(piece.skin_id), lookups(p.race));
        if (!r.ok() && !piece.file_ids.empty()) r = {{piece.file_ids.front()}, 0, false, {}};
        if (r.ok()) want_piece(p.parts, as, (int)*slot, r.models.front(), piece_token(p.race, *slot, r, piece.skin_token));
    }
    if (p.outfit.id) want_garments(p.parts, as, garments(p.race, p.outfit.id, 0, &p.outfit));
}

std::shared_ptr<const Editor::Plan> Editor::plan(const castlemist::character::CharacterManifest& manifest,
                                                 const castlemist::ripper::AssemblyOptions& look, std::string& error,
                                                 castlemist::character::WornOutfit outfit, std::shared_ptr<const Extras> extras) {
    if (!load_composite(error)) return nullptr;
    const std::string key = manifest.race + manifest.gender;
    const auto it = std::find(races_.begin(), races_.end(), key);
    if (it == races_.end()) {
        error = "no playable race named " + key;
        return nullptr;
    }
    auto p = std::make_shared<Plan>();
    p->race = (int)(it - races_.begin());
    p->by_hand = false;
    p->rig_file = comp_->races[(size_t)race_index_[(size_t)p->race]].skeleton_file;
    p->dat_path = dat_.file_info.file_path;
    p->comp = comp_;
    p->comp_race = race_index_[(size_t)p->race];
    p->manifest = manifest;
    p->outfit = outfit;
    p->weapon_set = extras ? std::clamp(extras->weapon_set, 0, kWeaponSets - 1) : worn_weapon_set(manifest);
    p->extras = std::move(extras);
    p->look = look;
    want_plan(*p);
    return p;
}

std::shared_ptr<Editor::Groundwork> Editor::prepare(Gw2Dat& dat, const Plan& plan) {
    auto ground = std::make_shared<Groundwork>();
    try {
        ground->rig = bv::read_character_rig(dat, plan.rig_file, ground->error);
        if (ground->rig) {
            const castlemist::composite::CompositeRace& r = plan.comp->races[(size_t)plan.comp_race];
            castlemist::ripper::AssemblyOptions look = plan.look;
            look.skin_style = castlemist::ripper::skin_style_of(dat, r, look.physique, look.skin_style);
            ground->bare = paint_bare(plan.dat_path, plan.manifest, look);
            ground->parts = read(dat, plan.parts);
            if (const std::shared_ptr<ModelPreview> rig = ::load_model_by_fileid(dat, r.skeleton_file, false)) {
                ground->joints = std::make_shared<ModelPreview>();
                ground->joints->joints = std::move(rig->joints);
            }
            for (const castlemist::face::SliderSet& s : *castlemist::ripper::face_slider_sets(dat))
                if (s.race == r.name) ground->sliders = s;
            if (plan.manifest.infusion) ground->infusion = read_infusion(dat, plan.manifest.infusion, r.name);
            ground->emblem = castlemist::ripper::emblem_picture(dat, plan.manifest.emblem);
        }
    } catch (const std::exception& e) {
        ground->rig.reset();
        ground->error = e.what();
    }
    return ground;
}

bool Editor::set_race(int index, std::string& error) {
    const std::shared_ptr<const Plan> p = plan(index, error);
    std::vector<std::string> notes;
    return p && build(*p, *prepare(dat_, *p), notes, error);
}

bool Editor::load_manifest(const castlemist::character::CharacterManifest& manifest,
                           const castlemist::ripper::AssemblyOptions& look, std::vector<std::string>& notes,
                           std::string& error, castlemist::character::WornOutfit outfit) {
    const std::shared_ptr<const Plan> p = plan(manifest, look, error, outfit);
    return p && build(*p, *prepare(dat_, *p), notes, error);
}

std::set<uint32_t> Editor::underwear_of(int race) const {
    std::set<uint32_t> out;
    const auto& files = comp_->races[(size_t)race_index_[(size_t)race]].file_data;
    for (uint64_t u : {castlemist::composite::kUndergarmentTopToken, castlemist::composite::kUndergarmentBottomToken})
        if (const auto it = files.find(u); it != files.end())
            for (uint32_t m : {it->second.mesh_base, it->second.mesh_overlap})
                if (m) out.insert(m);
    return out;
}

// The bare body (chest, feet, hands, legs: every skin style has these models) and ears as the base; the look's
// face and hair (the first ones without a look) in their slots; the underwear.
std::vector<std::pair<int, uint64_t>> Editor::race_parts(int race, const std::optional<Look>& look, bool beard) const {
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race]];
    std::vector<std::pair<int, uint64_t>> out;
    // A look's own choice, the first when it is out of range.
    const auto chosen = [](const auto& list, int i) { return list[i >= 0 && (size_t)i < list.size() ? (size_t)i : 0]; };
    if (!r.skin_styles.empty())
        for (int k = 0; k < 4; ++k) out.emplace_back(kBase + k, chosen(r.skin_styles, look ? look->skin_style : 0)[(size_t)k]);
    if (!r.ears.empty()) out.emplace_back(kEars, chosen(r.ears, look ? look->ears : 0));
    if (!r.faces.empty()) out.emplace_back((int)Slot::Face, chosen(r.faces, look ? look->face : 0));
    if (!r.hair_styles.empty()) out.emplace_back((int)Slot::Hair, chosen(r.hair_styles, look ? look->hair : 0));
    if (beard && look && look->beard >= 0 && (size_t)look->beard < r.beards.size())
        out.emplace_back(kBeard, r.beards[(size_t)look->beard]);
    out.emplace_back((int)Slot::Chest, castlemist::composite::kUndergarmentTopToken);
    out.emplace_back((int)Slot::Legs, castlemist::composite::kUndergarmentBottomToken);
    return out;
}

int Editor::clip_count() const {
    CM_EDITOR_VIEW;
    return live() ? bv::animation_count() : 0;
}

std::string Editor::clip_name(int clip) const {
    CM_EDITOR_VIEW;
    return bv::animation_name(clip);
}
float Editor::clip_duration(int clip) const {
    CM_EDITOR_VIEW;
    return bv::animation_duration(clip);
}
uint32_t Editor::rig_file() const {
    return comp_ && race_ >= 0 ? comp_->races[(size_t)race_index_[(size_t)race_]].skeleton_file : 0;
}
std::optional<int> Editor::weapon_drawn() const {
    for (const Slot s : {Slot::MainHand, Slot::OffHand, Slot::Shield}) {
        if (!equipped(s)) continue;
        const SlotRequest* asked = request(s);
        if (asked && asked->wield != static_cast<int>(ch::Wield::Held)) continue;
        if (const auto facts = castlemist::cmap::weapon_facts(asked ? skin_named(*asked) : 0, equipped(s))) return facts->part;
    }
    return std::nullopt;
}
uint64_t Editor::clip_token(int clip) const {
    CM_EDITOR_VIEW;
    return bv::animation_token(clip);
}
float Editor::clip_move_speed(int clip) const {
    CM_EDITOR_VIEW;
    return bv::animation_move_speed(clip);
}
bool Editor::playing() const {
    CM_EDITOR_VIEW;
    return live() && bv::is_playing();
}
float Editor::time() const {
    CM_EDITOR_VIEW;
    return bv::anim_time();
}

int Editor::draw_count() const {
    CM_EDITOR_VIEW;
    return live() ? bv::draw_count() : 0;
}
std::string Editor::draw_label(int draw) const {
    CM_EDITOR_VIEW;
    std::string label = bv::draw_label(draw);
    if (bv::draw_slot(draw) >= kOutfit && label.rfind("Base", 0) == 0) label.replace(0, 4, ch::slot_label(Slot::Outfit));
    return label;
}
bool Editor::draw_hidden(int draw) const {
    CM_EDITOR_VIEW;
    return bv::draw_user_hidden(draw);
}
void Editor::hide_draw(int draw, bool hidden) {
    CM_EDITOR_VIEW;
    if (!live() || draw < 0 || draw >= bv::draw_count()) return;
    const DrawKey key = draw_key(draw);
    hidden_by_hand_.erase(key);
    shown_by_hand_.erase(key);
    if (hidden) hidden_by_hand_.insert(key);
    else if (covered(draw)) shown_by_hand_.insert(key);
    refresh_hidden();
}
void Editor::show_all_draws() {
    for (int i = 0; i < draw_count(); ++i) hide_draw(i, false);
}

Editor::DrawKey Editor::draw_key(int draw) const {
    const int slot = bv::draw_slot(draw);
    const auto it = pieces_.find(slot);
    return {slot, it == pieces_.end() ? 0 : (int64_t)it->second->model, bv::draw_mesh(draw)};
}

Editor::Parts Editor::parts() const {
    Parts out;
    for (const auto& [slot, piece] : pieces_) out[slot] = piece.get();
    return out;
}

// The garments the character is seen in: the outfit's, else the armor. Not the underwear.
std::vector<int> Editor::worn(const Parts& parts) const {
    const bool outfit = parts.count(kOutfitCoat) != 0 && piece_shown(Slot::Outfit);
    std::vector<int> out;
    for (const auto& [slot, piece] : parts)
        if (piece && is_garment(slot) && (slot >= kOutfit) == outfit && !hidden_.count(editor_slot(slot)) && !undergarments_.count(piece->model) &&
            (slot != kOutfitHelm || outfit_helm_))
            out.push_back(slot);
    return out;
}

// Whether the piece in slot @p by takes the underwear's place on @p body (chest, feet, hands, legs): it is the
// part's own piece, or its hideFlags name the part (a coat for the whole body).
bool Editor::covers(int by, const Piece& piece, int body) const {
    constexpr uint32_t kHideFlagChest = 0x800;   // ripper/assemble.cpp
    static const Slot kOver[] = {Slot::Chest, Slot::Boots, Slot::Gloves, Slot::Legs};
    if ((by >= kOutfit ? by - kOutfit : by) == (int)kOver[body]) return true;
    return (hides(piece) & (kHideFlagChest << body)) != 0;
}

// Whether what @p slot holds is seen, as the Ripper's assembly decides it (ripper/assemble.cpp): not armor
// under an outfit, nor a piece whose every place another one takes (gloves under a coat with hands).
bool Editor::shows(const Parts& parts, int slot) const {
    slot = piece_slot(slot);
    const auto at = parts.find(slot);
    if (!is_garment(slot) || at == parts.end()) return true;
    const std::vector<int> on = worn(parts);
    if (undergarments_.count(at->second->model))
        return std::none_of(on.begin(), on.end(), [&](int by) { return covers(by, *parts.at(by), slot == (int)Slot::Legs ? 3 : 0); });
    if (std::find(on.begin(), on.end(), slot) == on.end()) return false;
    const std::vector<size_t> own = own_places(*at->second);
    return own.empty() || !std::all_of(own.begin(), own.end(), [&](size_t place) {
        return std::any_of(on.begin(), on.end(), [&](int by) {
            return by != slot && (hides(*parts.at(by)) >> place & 1u);
        });
    });
}

// Whether something worn covers this mesh: a garment that is not seen, the bare body part under a piece
// (the piece has the skin that shows), or hair strands, ears and a beard a helm hides, and a boot's shaft or a
// glove's cuff another piece takes the place of (its hideFlags). The
// scalp stays, as in the Ripper: a helm can leave part of the head open.
bool Editor::covered(int draw) const {
    constexpr uint32_t kHideFlagChest = 0x800;   // ripper/assemble.cpp
    using castlemist::ripper::kHideFlagBeard, castlemist::ripper::kHideFlagEars;
    const int slot = bv::draw_slot(draw);
    if (hidden_.count(editor_slot(slot))) return true;
    const Parts all = parts();
    const std::vector<int> on = worn(all);
    if (is_garment(piece_slot(slot))) {
        if (!shows(all, slot)) return true;
        const int of = piece_slot(slot);
        const Slot garment = (Slot)(of >= kOutfit ? of - kOutfit : of);
        const uint32_t second = slot == of ? 0u
            : garment == Slot::Boots       ? castlemist::ripper::kHideFlagBootShaft
            : garment == Slot::Gloves      ? castlemist::ripper::kHideFlagGloveCuff
                                           : 0u;
        return second && std::any_of(on.begin(), on.end(), [&](int by) {
            return (hides(*all.at(by)) & second) && shows(all, by);
        });
    }
    if (slot >= kBase && slot < kBase + 4) {
        const int body = slot - kBase;
        // 2026-12-29: by the hideFlags alone, the part's own piece too. One in twelve gloves (bracelets), and a few
        // boots and coats, name no part: the hand is seen with them. Their own mesh has none, so there was a hole.
        if (std::any_of(on.begin(), on.end(), [&](int by) { return (hides(*all.at(by)) & (kHideFlagChest << body)) != 0 && shows(all, by); })) return true;
        // Underwear has its own skin; its hideFlags name the part it stands in for.
        for (const Slot s : {Slot::Chest, Slot::Legs}) {
            const auto under = all.find((int)s);
            if (under == all.end() || !undergarments_.count(under->second->model) || !shows(all, (int)s)) continue;
            if (hides(*under->second) & (kHideFlagChest << body)) return true;
        }
        return false;
    }
    if (slot != (int)Slot::Hair && slot != kBeard && slot != kEars) return false;
    const uint32_t flag = slot == kBeard ? kHideFlagBeard : slot == kEars ? kHideFlagEars : castlemist::ripper::kHideFlagHair;
    const auto piece = pieces_.find(slot);
    if (piece != pieces_.end() && slot == (int)Slot::Hair && piece->second->skin_materials.count(bv::draw_material(draw))) return false;
    return std::any_of(on.begin(), on.end(), [&](int by) {
        return (hides(*all.at(by)) & flag) && (slot == (int)Slot::Hair || shows(all, by));
    });
}

// Every mesh hidden or shown: by hand, else by what covers it.
void Editor::refresh_hidden() {
    for (int i = 0; i < bv::draw_count(); ++i) {
        const DrawKey key = draw_key(i);
        const bool cover = covered(i);
        if (!cover) shown_by_hand_.erase(key);
        bv::set_draw_user_hidden(i, hidden_by_hand_.count(key) || (cover && !shown_by_hand_.count(key)));
    }
}
void Editor::flip() {
    CM_EDITOR_VIEW;
    float r[3];
    bv::rotation_trim(r);
    bv::set_rotation_trim(std::fmod(r[0] + 180.0f, 360.0f), r[1], r[2]);
}

namespace {
std::vector<std::string> action_points(std::vector<std::string> bones) {
    std::erase_if(bones, [](const std::string& b) { return b.rfind("actionpoint:", 0) != 0; });
    return bones;
}
} // namespace

std::vector<std::string> Editor::socket_bones() const {
    CM_EDITOR_VIEW;
    return action_points(bv::character_bone_names());
}
std::vector<std::string> Editor::grip_bones(Slot slot) const {
    CM_EDITOR_VIEW;
    return action_points(bv::part_bone_names((int)slot));
}
std::vector<castlemist::extract::ItemVersion> Editor::versions(Slot slot) const {
    CM_EDITOR_VIEW;
    if (live())
        for (bv::PartInfo& p : bv::equipped_parts())
            if (p.slot == (int)slot) return std::move(p.versions);
    return {};
}
SlotRequest Editor::with_version(Slot slot, char letter) const {
    const SlotRequest* now = request(slot);
    SlotRequest to = now ? *now : SlotRequest{};
    const std::vector<uint32_t>& models = candidates(slot);
    if (!now || models.empty() || models.front() != equipped(slot)) {   // < and > went to another model of the skin
        to.kind = SourceKind::ModelFile;
        to.text = std::to_string(equipped(slot));
    }
    const auto all = versions(slot);
    to.version = !all.empty() && all.front().letter == letter ? 0 : letter;
    return to;
}

void Editor::composed(castlemist::character::CharacterManifest& manifest, castlemist::ripper::AssemblyOptions& look,
                      castlemist::character::WornOutfit* apart) const {
    namespace c = castlemist::character;
    manifest = {};
    look = look_options_ ? *look_options_ : castlemist::ripper::AssemblyOptions{};
    look.weapons = castlemist::ripper::WeaponPlacement::Stowed;
    if (race_ < 0) return;
    manifest.name = race_label(races_[(size_t)race_]);
    std::tie(manifest.race, manifest.gender) = race_and_gender(races_[(size_t)race_]);
    manifest.infusion = infusion_;
    manifest.emblem = emblem_;
    // The face and the hair the slots hold, by their place in the race's lists.
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    const auto index_of = [&](const std::vector<uint64_t>& list, Slot slot, int& into) {
        const uint64_t token = token_of(equipped(slot), (int)slot);
        const auto it = token ? std::find(list.begin(), list.end(), token) : list.end();
        if (it != list.end()) into = (int)(it - list.begin());
    };
    const int face = look.face;
    index_of(r.faces, Slot::Face, look.face);
    if (look.face != face) look.face_variant = 0;   // it was the other face's
    look.face_sliders = slider_values_;
    if (!slider_values_.empty()) look.face_as_made = false;
    index_of(r.hair_styles, Slot::Hair, look.hair);
    static const std::pair<Slot, const char*> kSlots[] = {
        {Slot::MainHand, "WeaponA1"}, {Slot::OffHand, "WeaponA2"}, {Slot::Shield, "WeaponA2"}, {Slot::Back, "Backpack"},
        {Slot::Head, "Helm"},         {Slot::Shoulders, "Shoulders"}, {Slot::Outfit, "Coat"}, {Slot::Chest, "Coat"},
        {Slot::Gloves, "Gloves"},     {Slot::Legs, "Leggings"},    {Slot::Boots, "Boots"}};
    const uint32_t outfit = apart || piece_shown(Slot::Outfit) ? equipped(Slot::Outfit) : 0;
    if (apart) *apart = {outfit ? outfit_id_ : 0, outfit_helm_};
    for (const auto& [slot, first_name] : kSlots) {
        const bool weapon = ch::is_socket_slot(slot) && slot != Slot::Back;
        const std::string name = apart && weapon ? weapon_key(bag_->set, slot) : first_name;
        if (name.empty()) continue;
        const uint32_t model = equipped(slot);
        if (model && !piece_shown(slot)) {
            if (!apart) continue;
            apart->hidden.insert(slot == Slot::Outfit ? "Outfit" : name);
        }
        if (outfit && ((is_garment((int)slot) && !(apart && outfit_id_)) || (slot == Slot::Outfit && outfit_id_))) continue;
        if (!model || undergarments_.count(model)) continue;   // the assembly puts the underwear on by itself
        if (std::any_of(manifest.pieces.begin(), manifest.pieces.end(), [&](const c::ManifestPiece& p) { return p.slot == name; }))
            continue;
        c::ManifestPiece p;
        p.slot = name;
        p.file_ids = {model};
        p.status = c::PieceStatus::Ok;
        if (ch::is_socket_slot(slot)) {
            p.skin_type = slot == Slot::Back ? "Back" : "Weapon";
            const auto rq = requests_.find((int)slot);
            if (rq != requests_.end()) p.version = rq->second.version;
            if (slot != Slot::Back && (rq == requests_.end() || rq->second.wield == (int)ch::Wield::Held))
                look.weapons = castlemist::ripper::WeaponPlacement::Hands;
        } else {
            p.skin_type = "Armor";
            const uint64_t token = pieces_.at(slot == Slot::Outfit ? kOutfitCoat : (int)slot)->token;
            p.skin_token = file_data(race_, token, model) ? token : token_of(model, (int)slot);
            if (!p.skin_token) continue;
            // The skin too, where this is the model that skin puts on.
            const auto rq = requests_.find((int)slot);
            const auto first = candidates_.find((int)slot);
            if (rq != requests_.end() && rq->second.skin && castlemist::cmap::skin_token(rq->second.skin) == p.skin_token && first != candidates_.end() &&
                !first->second.empty() && first->second.front() == model)
                p.skin_id = rq->second.skin;
        }
        if (const auto dyes = piece_dyes_.find((int)slot); dyes != piece_dyes_.end()) p.dyes = dyes->second;
        else if (p.skin_token) p.dyes = dyes_for(dress(), (int)slot, model);   // no dye chosen: the colours Game 1:1 shows
        manifest.pieces.push_back(std::move(p));
    }
    if (apart)
        for (int set = 0; set < kWeaponSets; ++set)
            for (const auto& [slot, h] : bag_->away[(size_t)set]) {
                c::ManifestPiece p;
                p.slot = weapon_key(set, (Slot)slot);
                if (p.slot.empty()) continue;
                p.file_ids = {h.model};
                p.status = c::PieceStatus::Ok;
                p.skin_type = "Weapon";
                if (h.request) p.version = h.request->version;
                if (h.hidden) apart->hidden.insert(p.slot);
                manifest.pieces.push_back(std::move(p));
            }
    if (!outfit || !outfit_id_) return;
    // Its pieces in the dyes they have here, which can be others than their own.
    std::vector<c::ManifestPiece> pieces = c::outfit_pieces(outfit_id_, *comp_, races_[(size_t)race_], c::CmapAssetLookup{});
    for (c::ManifestPiece& p : pieces) {
        const std::optional<Slot> slot = slot_for_manifest(p.slot);
        const auto dyes = slot ? piece_dyes_.find(kOutfit + (int)*slot) : piece_dyes_.end();
        if (dyes == piece_dyes_.end()) continue;
        p.dyes = dyes->second;
        if (apart) apart->dyes[p.slot] = dyes->second;
    }
    if (!apart) c::wear_outfit(manifest, pieces, outfit_helm_);
}

Extras Editor::extras() const {
    Extras x;
    if (race_ < 0) return x;
    for (const Slot s : {Slot::MainHand, Slot::OffHand, Slot::Shield, Slot::Back})
        if (equipped(s)) {
            const auto rq = requests_.find((int)s);
            x.worn[s] = rq == requests_.end() ? SlotRequest{} : rq->second;
        }
    for (const auto& [slot, c] : colors_) x.colors[(Slot)slot] = c;
    x.skin = skin_;
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    for (const auto& [slot, list] : {std::pair{Slot::Hair, &r.hair_styles}, std::pair{Slot::Face, &r.faces}}) {
        const uint32_t model = equipped(slot);
        const uint64_t token = token_of(model, (int)slot);
        if (!model) x.gone.insert(slot);
        else if (!token || std::find(list->begin(), list->end(), token) == list->end()) x.head[slot] = model;
    }
    for (const Slot s : {Slot::Chest, Slot::Legs})
        if (!equipped(s) && underwear_under(s)) x.gone.insert(s);
    x.hidden = hidden_by_hand_;
    x.shown = shown_by_hand_;
    x.weapon_set = bag_->set;
    for (int set = 0; set < kWeaponSets; ++set)
        for (const auto& [slot, h] : bag_->away[(size_t)set]) x.put_by[{set, (Slot)slot}] = h.request.value_or(SlotRequest{});
    return x;
}

std::shared_ptr<const castlemist::infusion::Effects> Editor::read_infusion(Gw2Dat& dat, uint32_t id, const std::string& race) {
    namespace in = castlemist::infusion;
    const std::shared_ptr<const in::Table> table = id ? in::table_of(dat) : nullptr;
    const in::Infusion* i = table ? table->find(id) : nullptr;
    const auto [who, gender] = race_and_gender(race);
    return i ? std::make_shared<const in::Effects>(i->effects(in::race_index(who), gender == "Male")) : nullptr;
}

void Editor::set_infusion(uint32_t id, std::shared_ptr<const castlemist::infusion::Effects> effects) {
    infusion_ = effects ? id : 0;
    effects_ = std::move(effects);
    to_infuse_.clear();
    for (const auto& [slot, piece] : pieces_)
        if (takes_infusion(slot)) to_infuse_.push_back(slot);
}

bool Editor::takes_emblem() const {
    if (!live()) return false;
    CM_EDITOR_VIEW;
    bool by_file = false;   // a piece given by its model file: only its materials can tell
    for (int i = 0; i < ch::kSlotCount; ++i) {
        const Slot slot = static_cast<Slot>(i);
        if (!equipped(slot)) continue;
        const SlotRequest* asked = request(slot);
        const uint32_t skin = asked ? skin_named(*asked) : 0;
        if (castlemist::character::takes_guild_emblem(skin)) return true;
        by_file = by_file || (!skin && slot != Slot::Outfit);
    }
    if (!by_file) return false;
    const std::vector<bv::PartInfo> parts = bv::equipped_parts();
    return std::any_of(parts.begin(), parts.end(), [](const bv::PartInfo& p) { return p.emblem; });
}

void Editor::set_emblem(const castlemist::character::GuildEmblem& e, EmblemPicture picture) {
    CM_EDITOR_VIEW;
    emblem_ = picture ? e : castlemist::character::GuildEmblem{};
    emblem_picture_ = std::move(picture);
    bv::set_character_emblem(emblem_picture_);
}

bool Editor::infuse_next(std::string& error) {
    CM_EDITOR_VIEW;
    if (!live()) to_infuse_.clear();
    while (!to_infuse_.empty()) {
        const int slot = to_infuse_.back();
        to_infuse_.pop_back();
        std::string why;
        const bool drawn = bv::infuse(dat_, slot, effects_, why);
        if (!why.empty()) error = why;
        if (!drawn) continue;   // the same as before: the next one, now
        refresh_hidden();
        return true;
    }
    return false;
}

int Editor::face_index() const {
    const std::vector<uint64_t>& faces = comp_->races[(size_t)race_index_[(size_t)race_]].faces;
    const uint64_t token = token_of(equipped(Slot::Face), (int)Slot::Face);
    const auto it = token ? std::find(faces.begin(), faces.end(), token) : faces.end();
    return it != faces.end() ? (int)(it - faces.begin()) : look_ ? look_->face : 0;
}

// The body type and the face sliders on the view: bones for the bone regions, the face's, the
// ears' and the horns' own shapes for the rest.
void Editor::shape_body() {
    if (!live() || race_ < 0) return;
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    const castlemist::composite::BoneScalePreset* build = look_options_ ? castlemist::ripper::body_build(*comp_, r, *look_options_) : nullptr;
    std::optional<castlemist::ripper::FaceRig> face;
    // An NPC's face is as its model is until a slider is moved.
    if (sliders_ && !(look_options_ && look_options_->face_as_made && slider_values_.empty()))
        face = castlemist::ripper::make_face_rig(*sliders_, r, face_index());
    std::vector<bv::BoneShape> shape;
    if (joints_)
        for (castlemist::ripper::JointShape& j : castlemist::ripper::body_shape(
                 *joints_, build, face ? &*face : nullptr, slider_values_))
            shape.push_back({std::move(j.joint), j.local, j.skin, j.place});
    bv::set_character_shape(shape);
    bv::set_character_morphs(face ? castlemist::ripper::face_shape_weights(*face, slider_values_)
                                  : std::vector<std::pair<uint64_t, float>>{});
}

float Editor::face_slider(const std::string& name) const {
    const auto it = slider_values_.find(name);
    return it == slider_values_.end() ? 0.5f : it->second;
}

void Editor::set_face_slider(const std::string& name, float position) {
    CM_EDITOR_VIEW;
    if (!sliders_ || !sliders_->find(name)) return;
    if (position == 0.5f) slider_values_.erase(name);
    else slider_values_[name] = std::clamp(position, 0.0f, 1.0f);
    shape_body();
}

bool Editor::face_slider_works(const castlemist::face::Slider& slider) const {
    CM_EDITOR_VIEW;
    if (!live() || race_ < 0 || rebuilding_) return true;   // not known yet
    if (!slider.region) return bv::character_has_morph(slider.negative) || bv::character_has_morph(slider.positive);
    const auto& faces = comp_->races[(size_t)race_index_[(size_t)race_]].face_bone_scales;
    const int face = face_index();
    if (face < 0 || (size_t)face >= faces.size()) return false;
    const auto& groups = faces[(size_t)face].groups;
    return std::any_of(groups.begin(), groups.end(), [&](const auto& g) { return g.token == slider.region && !g.subs.empty(); });
}

void Editor::reset_face() {
    CM_EDITOR_VIEW;
    slider_values_.clear();
    shape_body();
}

std::string Editor::clip_label(int clip) const {
    CM_EDITOR_VIEW;
    char buf[160];
    std::string name = bv::animation_name(clip);   // the archive pads some
    name.erase(name.find_last_not_of(' ') + 1);
    std::snprintf(buf, sizeof buf, "%d  %s (%.2f s)", clip, name.c_str(), bv::animation_duration(clip));
    return buf;
}

void Editor::set_clip(int clip) {
    CM_EDITOR_VIEW;
    if (!live()) return;
    const bool playing = bv::is_playing();
    bv::set_animation(clip);
    bv::set_playing(playing);
}
void Editor::set_playing(bool on) {
    CM_EDITOR_VIEW;
    if (live()) bv::set_playing(on);
}
void Editor::set_speed(float speed) {
    CM_EDITOR_VIEW;
    bv::set_speed(speed);
}
void Editor::seek(float seconds) {
    CM_EDITOR_VIEW;
    if (live()) bv::set_anim_time(seconds);
}

// What dyes slot @p slot's texture: a ripped piece's own, its hair colours (as ripper/assemble.cpp
// puts them on the hair's channels), else Dye Remover.
std::vector<castlemist::character::ManifestDye> Editor::dyes_for(const Dress& as, int slot, uint32_t model) const {
    if (slot == (int)Slot::Hair && as.look) {
        const Look& look = *as.look;
        const bool sylvari = races_[(size_t)as.race].rfind("Sylvari", 0) == 0;
        std::vector<castlemist::character::ManifestDye> dyes;
        const std::optional<castlemist::character::DyeShift> shifts[2] = {sylvari ? look.skin : look.hair1,
                                                                          sylvari ? look.hair1 : look.hair2};
        for (int ch = 0; ch < 2; ++ch) {
            if (!shifts[ch]) continue;
            castlemist::character::ManifestDye d;
            d.slot = ch;
            d.shift = shifts[ch];
            dyes.push_back(d);
        }
        return dyes;
    }
    const auto it = as.dyes.find(piece_slot(slot));
    if (as.race >= 0 && as.underwear.count(model))
        return castlemist::ripper::underwear_dyes(races_[(size_t)as.race], as.look ? as.look->skin : std::nullopt);
    if (it != as.dyes.end()) return it->second;
    return castlemist::ripper::default_preview_dyes();
}

Editor::Dress Editor::dress() const {
    Dress d{race_, look_, piece_dyes_, undergarments_, {}};
    for (const auto& [slot, request] : requests_)
        if (request.skin) d.skins[slot] = request.skin;
    return d;
}

Editor::Want Editor::want(const Dress& as, int slot, uint32_t model, uint64_t token) const {
    Want w;
    w.slot = slot;
    w.model = model;
    if (token && as.race >= 0) w.piece = {races_[(size_t)as.race], token};
    w.dyes = dyes_for(as, slot, model);
    if (as.look && as.look->skin && is_skin_part(slot)) w.skin = castlemist::ripper::dye_matrix(*as.look->skin);
    if (as.look && is_garment(piece_slot(slot))) w.piece.skin = as.look->skin;   // a channel of it can take the skin colour
    // Not the overlap mesh: its piece paints the skin once.
    if (as.race >= 0 && (slot == (int)Slot::Hair || is_garment(slot) ||
                         (slot < kBase && slot != (int)Slot::Face && !ch::is_socket_slot((Slot)slot)))) {
        const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)as.race]];
        const size_t style = as.look && as.look->skin_style > 0 && (size_t)as.look->skin_style < r.skin_styles.size() ? (size_t)as.look->skin_style : 0;
        if (!r.skin_styles.empty())
            if (const auto chest = r.file_data.find(r.skin_styles[style][0]); chest != r.file_data.end()) w.body = chest->second.mesh_base;
        if (slot == (int)Slot::Hair) w.face = face_rects(as.race, model);
    }
    const int garment = piece_slot(slot) >= kOutfit ? piece_slot(slot) - kOutfit : piece_slot(slot);
    if (as.race >= 0 && comp_ && is_garment(piece_slot(slot)) && !as.underwear.count(model)) w.entry = token ? token : as.race == race_ ? token_of(model, garment) : 0;
    if (w.entry) {
        if (const auto it = as.skins.find(piece_slot(slot)); it != as.skins.end() && castlemist::cmap::skin_token(it->second) == w.entry) w.skin_id = it->second;
        w.race = (size_t)race_index_[(size_t)as.race];
        const castlemist::composite::CompositeRace& r = comp_->races[w.race];
        if (const auto* chest = r.skin_styles.empty() ? nullptr : comp_->piece(r, r.skin_styles[0][0])) w.bones = chest->mesh_base;
        w.comp = comp_;
    }
    if (as.race >= 0 && comp_ && is_weapon(slot)) {   // what its skin shows around the character
        const auto asked = requests_.find(slot);
        if (const auto it = as.skins.find(slot); it != as.skins.end()) w.skin_id = it->second;
        else if (asked != requests_.end() && asked->second.kind == SourceKind::Skin) w.skin_id = (uint32_t)std::strtoul(asked->second.text.c_str(), nullptr, 10);
        if (w.skin_id && (!castlemist::cmap::weapon_effects(w.skin_id).empty() || !castlemist::cmap::weapon_steps(w.skin_id).empty())) {
            w.race = (size_t)race_index_[(size_t)as.race];
            const castlemist::composite::CompositeRace& r = comp_->races[w.race];
            if (const auto* chest = r.skin_styles.empty() ? nullptr : comp_->piece(r, r.skin_styles[0][0])) w.bones = chest->mesh_base;
            w.comp = comp_;
            w.in_hand = asked == requests_.end() || (ch::Wield)asked->second.wield != ch::Wield::Stowed;
        }
    }
    return w;
}

void Editor::want_piece(Wanted& into, const Dress& as, int slot, uint32_t model, uint64_t token) const {
    into.parts.push_back(want(as, slot, model, token));
    if (ch::is_socket_slot((Slot)slot)) return;
    if (const uint32_t over = overlap_model(as.race, token, model)) into.parts.push_back(want(as, overlap_of(slot), over, token));
}

// The race's piece a skin is worn as; 0 for what is no armor skin.
uint64_t Editor::skin_piece(Slot slot, const Resolution& r) {
    return r.outfit || !r.appearance || ch::is_socket_slot(slot) ? 0 : castlemist::cmap::skin_token(r.appearance);
}

// The same for a model file, which can say it itself (SlotRequest::token).
uint64_t Editor::piece_token(int race, Slot slot, const Resolution& r, uint64_t said) const {
    const uint64_t token = skin_piece(slot, r);
    return token || r.appearance || r.models.empty() || !file_data(race, said, r.models.front()) ? token : said;
}

// What an outfit puts on the race, the coat first; or, without an outfit, one coat by its model file.
std::vector<Editor::Garment> Editor::garments(int race, uint32_t outfit, uint32_t coat,
                                              const castlemist::character::WornOutfit* dyed) const {
    std::vector<Garment> out;
    if (race < 0 || !comp_) return out;
    if (outfit) {
        const castlemist::character::CmapAssetLookup assets;
        for (castlemist::character::ManifestPiece& p :
             castlemist::character::outfit_pieces(outfit, *comp_, races_[(size_t)race], assets))
            if (const std::optional<Slot> slot = slot_for_manifest(p.slot)) {
                if (dyed && dyed->id == outfit)
                    if (const auto it = dyed->dyes.find(p.slot); it != dyed->dyes.end()) p.dyes = it->second;
                out.push_back({*slot, p.file_ids.front(), p.skin_token, std::move(p.dyes)});
            }
    } else if (const auto type = types_.find(coat); type != types_.end() && type->second == 9) {
        out.push_back({Slot::Chest, coat, 0, std::nullopt});
    }
    return out;
}

void Editor::want_garments(Wanted& into, Dress as, const std::vector<Garment>& set) const {
    for (const Garment& g : set) {
        const int slot = kOutfit + (int)g.slot;
        as.dyes.erase(slot);
        if (g.dyes) as.dyes[slot] = *g.dyes;
        want_piece(into, as, slot, g.model, g.token);
    }
}

std::shared_ptr<const Editor::Wanted> Editor::want_apply(Slot slot, const SlotRequest& request, std::string& error) const {
    const Resolution r = resolve_source(slot, request.kind, request.text, lookups(race_));
    if (!r.ok()) {
        error = r.note;
        return nullptr;
    }
    Dress as = dress();
    as.skins[(int)slot] = r.outfit ? 0 : r.appearance;
    auto out = std::make_shared<Wanted>();
    if (slot == Slot::Outfit) {
        want_garments(*out, as, garments(race_, r.outfit ? r.appearance : 0, r.models.front()));
        return out;
    }
    if (slot == Slot::Back && (r.appearance != dyed_back_ || !piece_dyes_.count((int)slot)))
        as.dyes[(int)slot] = castlemist::character::CmapAssetLookup{}.back_dyes(r.appearance);
    want_piece(*out, as, (int)slot, r.models.front(), piece_token(race_, slot, r, request.token));
    // The next one too: the first can be a model that does not belong in this slot.
    if (r.models.size() > 1) out->parts.push_back(want(as, (int)slot, r.models[1], skin_piece(slot, r)));
    out->head = head_with((int)slot, r.models.front());
    return out;
}

std::shared_ptr<const Editor::Wanted> Editor::want_model(Slot slot, uint32_t model) const {
    auto out = std::make_shared<Wanted>();
    if (slot == Slot::Outfit) want_garments(*out, dress(), garments(race_, model, 0));
    else if (model) want_piece(*out, dress(), (int)slot, model);
    out->head = head_with((int)slot, model);
    return out;
}

// The bare atlas has the face and the hair in it, and only the Ripper paints the eye colour, the skin
// pattern, the beard and the scalp: another face or hair is another atlas. Null for any other slot.
std::shared_ptr<const Editor::Head> Editor::head_with(int slot, uint32_t model) const {
    if (!bare_ || !look_options_ || race_ < 0 || (slot != (int)Slot::Hair && slot != (int)Slot::Face)) return nullptr;
    auto head = std::make_shared<Head>();
    head->slot = slot;
    head->dat_path = dat_.file_info.file_path;
    std::tie(head->manifest.race, head->manifest.gender) = race_and_gender(races_[(size_t)race_]);
    head->look = *look_options_;
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    // A model that is none of the race's own is left out of the atlas, and painted onto it as a piece is.
    const auto choose = [&](Slot s, const std::vector<uint64_t>& list, int& into) {
        const uint32_t m = (int)s == slot ? model : equipped(s);
        const uint64_t token = m ? token_of(m, (int)s) : 0;
        const auto it = token ? std::find(list.begin(), list.end(), token) : list.end();
        into = it == list.end() ? -1 : (int)(it - list.begin());
        if (it != list.end()) head->models[(int)s] = m;
    };
    head->look.skin_style = castlemist::ripper::skin_style_of(sliders_ ? &*sliders_ : nullptr, r, head->look.physique, head->look.skin_style);
    choose(Slot::Face, r.faces, head->look.face);
    if (head->look.face != look_options_->face) head->look.face_variant = 0;   // it was the other face's
    choose(Slot::Hair, r.hair_styles, head->look.hair);
    return head;
}

std::optional<Editor::Bare> Editor::paint_head(const Head& head) {
    try {
        std::optional<Bare> bare = paint_bare(head.dat_path, head.manifest, head.look);
        if (bare) bare->models = head.models;
        return bare;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// The bare atlas for @p head, as bare_ is kept; none when it cannot be painted: the old one stays then.
std::optional<Editor::Bare> Editor::take_head(const Head& head) {
    std::optional<Bare> bare;
    if (stock_ && stock_->bare && stock_->head->models == head.models) {
        bare = std::move(stock_->bare);
        stock_->bare.reset();
    } else {
        ++read_late_;
        bare = paint_head(head);
    }
    if (!bare) return bare;
    for (const auto& [slot, model] : bare_->models)
        if (slot != (int)Slot::Face && slot != (int)Slot::Hair) bare->models[slot] = model;
    return bare;
}

bool Editor::fits(const Stock& parts) const {
    if (!parts.head) return true;
    const auto it = parts.head->models.find(parts.head->slot);
    const std::shared_ptr<const Head> now = head_with(parts.head->slot, it == parts.head->models.end() ? 0 : it->second);
    return !now || now->models == parts.head->models;
}

std::shared_ptr<const Editor::Wanted> Editor::want_remove(Slot slot) const {
    const uint32_t under = underwear_under(slot);
    return want_model(slot, under == equipped(slot) ? 0 : under);
}

// The race's underwear for this slot, 0 when it has none.
uint32_t Editor::underwear_under(Slot slot) const {
    const uint64_t under = slot == Slot::Chest  ? castlemist::composite::kUndergarmentTopToken
                           : slot == Slot::Legs ? castlemist::composite::kUndergarmentBottomToken
                                                : 0;
    if (!under || race_ < 0) return 0;
    const auto& files = comp_->races[(size_t)race_index_[(size_t)race_]].file_data;
    const auto it = files.find(under);
    return it == files.end() ? 0 : it->second.mesh_base;
}

std::shared_ptr<Editor::Stock> Editor::read(Gw2Dat& dat, const Wanted& wanted) {
    auto out = std::make_shared<Stock>();
    for (const Want& w : wanted.parts) out->parts.emplace_back(w, read_part(dat, w));
    out->head = wanted.head;
    if (wanted.head) out->bare = paint_head(*wanted.head);
    return out;
}

void Editor::stock(std::shared_ptr<Stock> parts) { stock_ = std::move(parts); }

std::shared_ptr<Editor::Part> Editor::take(const Want& w) {
    if (stock_)
        for (auto& [have, part] : stock_->parts)
            if (part && have.same(w)) return std::move(part);
    ++read_late_;
    return read_part(dat_, w);
}

// Where the character's atlas has the face, as the blit set of the race's piece @p model lays it out.
std::vector<castlemist::composite::BlitRect> Editor::face_rects(int at, uint32_t model) const {
    for (const castlemist::composite::CompositeRace* race : piece_sources(at))
        for (const castlemist::composite::CompositeFileData& fd : race->file_data_entries)
            if (fd.mesh_base == model && fd.blit_set < comp_->blit_sets.size())
                return castlemist::ripper::slot_rects(comp_->blit_sets[fd.blit_set], castlemist::ripper::kFaceSlot);
    return {};
}

std::shared_ptr<Editor::Part> Editor::read_part(Gw2Dat& dat, const Want& w) {
    auto part = std::make_shared<Part>();
    // The piece's share of the character atlas, from the Ripper's own builder. A piece
    // that samples no atlas (a weapon) has none and keeps its own textures.
    try {
        const uint32_t base = get_by_base_id(dat, w.model);
        if (!base || base - 1 >= dat.mft_data_list.size()) return part;
        const std::shared_ptr<ModelPreview> mp = ::load_model_by_fileid(dat, w.model, false);
        if (!mp) return part;
        if (w.body && w.slot == (int)Slot::Hair)
            if (const std::shared_ptr<ModelPreview> body = ::load_model_by_fileid(dat, w.body, false)) {
                const std::set<uint32_t> skin = castlemist::ripper::skin_material_files(*body);
                for (const ModelMeshCPU& mesh : mp->meshes)
                    if (castlemist::ripper::is_scalp_mesh(*mp, mesh, skin, w.face))
                        part->skin_materials.insert((int)mp->materials[mesh.materialIndex].index);
            }
        // Its cloth hangs in its rest shape, on the bones it sits by.
        part->cloth = castlemist::ripper::cloth_meshes(*mp);
        part->loaded = !part->cloth.empty() || std::any_of(mp->meshes.begin(), mp->meshes.end(), [](const ModelMeshCPU& m) { return !m.vertices.empty(); });
        if (!part->cloth.empty())
            for (const ModelJoint& j : mp->joints) part->bones.push_back(j.name);
        // A painted beard's model is a stand-in triangle or two inside the head.
        part->stand_in = w.slot == kBeard && part->cloth.empty() &&
                         std::all_of(mp->meshes.begin(), mp->meshes.end(), [](const ModelMeshCPU& m) { return m.vertices.size() <= 4; });
        if (part->stand_in) return part;
        std::optional<castlemist::ripper::ArmorPreviewTextures> atlas =
            castlemist::ripper::build_part_preview(dat, base - 1, *mp, w.dyes, w.skin, w.body, w.piece);
        if (atlas) {
            if (w.slot < kBase || is_garment(w.slot)) {
                part->skin_layer = std::move(atlas->skin_layer);
                part->skin_rects = std::move(atlas->skin_rects);
                part->solid_rects = std::move(atlas->solid_rects);
            }
            part->rects = std::move(atlas->rects);
            part->by_slots = atlas->by_slots;
            part->diffuse = std::move(atlas->diffuse);
            if (atlas->normal) part->normal = std::move(*atlas->normal);
        }
    } catch (const std::exception&) {
        // No atlas: the surface draws white where the piece samples it, and counts nothing missing.
    }
    part->live = read_live(dat, w);
    return part;
}

// Its own bones' clips, its effects and its glow; null when it has none, as nearly all.
std::shared_ptr<const castlemist::extract::WornLive> Editor::read_live(Gw2Dat& dat, const Want& w) {
    namespace rp = castlemist::ripper;
    if (!w.comp) return nullptr;
    const castlemist::composite::CompositeRace& race = w.comp->races[w.race];
    if (is_weapon(w.slot)) try {
        const std::shared_ptr<ModelPreview> body = ::load_model_by_fileid(dat, w.bones, false);
        if (!body) return nullptr;
        castlemist::extract::WornLive live;
        rp::WornReader(dat, false).weapon(std::to_string(w.slot), w.skin_id, w.slot != (int)Slot::MainHand, w.in_hand, race.name, joint_names(*body), live);
        return live.empty() ? nullptr : std::make_shared<const castlemist::extract::WornLive>(std::move(live));
    } catch (const std::exception&) {
        return nullptr;
    }
    const castlemist::composite::CompositeFileData* entry = w.comp->piece(race, w.entry);
    if (!entry || (!entry->anim_role_override && rp::piece_effects(w.skin_id, entry->token).empty())) return nullptr;
    try {
        const std::shared_ptr<ModelPreview> body = ::load_model_by_fileid(dat, w.bones, false);
        if (!body) return nullptr;
        const std::vector<std::string> bones = joint_names(*body);
        rp::WornReader reader(dat, false);
        const std::string slot = std::to_string(w.slot);
        const castlemist::composite::CompositeRace* shared = w.comp->shared_race(race);
        if (entry->mesh_base == w.model) return reader.piece(slot, race, shared, *entry, w.skin_id, bones, rp::manifest_dye_uniforms(w.dyes));
        // The mesh over it moves with it; the effects are the piece's.
        castlemist::composite::CompositeFileData over = *entry;
        over.mesh_base = w.model;
        const auto all = reader.piece(slot, race, shared, over, w.skin_id, bones, {});
        if (!all) return nullptr;
        auto live = std::make_shared<castlemist::extract::WornLive>(*all);
        live->effects.clear();
        return live->empty() ? nullptr : live;
    } catch (const std::exception&) {
        return nullptr;   // it stands still
    }
}

bool Editor::equip_model(int slot, uint32_t model, std::string& error, uint64_t token) {
    if (!live()) {
        error = "the character is gone from the Game 1:1 view: build it again";
        return false;
    }
    const Want w = want(dress(), slot, model, token);
    const std::shared_ptr<Part> part = take(w);
    if (part->stand_in) return true;
    auto piece = std::make_unique<Piece>();
    piece->model = model;
    piece->token = token;
    // Hair, and the race's undergarments, lie over the skin by their alpha.
    piece->over = slot == (int)Slot::Hair || undergarments_.count(model) != 0;
    piece->skin_materials = std::move(part->skin_materials);
    piece->rects = std::move(part->rects);
    piece->normal_rects = piece->rects;
    std::erase_if(piece->normal_rects, [&](const std::array<uint32_t, 4>& r) {   // as the Ripper's atlas does
        return std::any_of(w.face.begin(), w.face.end(), [&](const castlemist::composite::BlitRect& f) {
            return slot == (int)Slot::Hair && r == std::array<uint32_t, 4>{f.x0, f.y0, f.x1, f.y1};
        });
    });
    piece->by_slots = part->by_slots;
    piece->diffuse = std::move(part->diffuse);
    piece->normal = std::move(part->normal);
    piece->skin_layer = std::move(part->skin_layer);
    piece->skin_rects = std::move(part->skin_rects);
    piece->solid_rects = std::move(part->solid_rects);
    // Another hair or face brings the skin painted for it; the old one comes back when it does not go on.
    std::optional<Bare> skin_before;
    bool new_skin = false;
    if (!rebuilding_)
        if (const std::shared_ptr<const Head> head = head_with(slot, model))
            if (std::optional<Bare> bare = take_head(*head)) {
                skin_before = std::exchange(bare_, std::move(bare));
                new_skin = true;
            }
    bv::EquipItem item;
    item.extraMeshes = std::move(part->cloth);
    item.extraBones = std::move(part->bones);
    item.live = std::move(part->live);
    // Nothing of its own to paint: the bare atlas has the beard, and ears without a texture (most
    // races') are drawn by the face. Both read the character's atlas all the same.
    if ((slot == kBeard && bare_) || (slot == kEars && !piece->diffuse)) {
        piece->diffuse = empty_atlas(false);
        piece->normal = empty_atlas(true);
        piece->rects = {{0, 0, 0, 0}};
    }
    // The candidate sees the atlas it would share: everything worn, with it in its slot.
    std::optional<ModelTextureCPU> tinted, tinted_normal;
    const bool shares = piece->diffuse && !piece->rects.empty();
    if (shares && !atlas_later_) {
        Parts with = parts();
        with[slot] = piece.get();
        compose(with, tinted, tinted_normal);
    } else if (piece->diffuse && !shares) {
        tinted = piece->diffuse;
        if (const std::optional<Rgb> t = tint_for(slot)) tint_rgba(tinted->rgba, *t);
        tinted_normal = piece->normal;
    }
    item.slot = slot;
    item.fileId = model;
    if (takes_infusion(slot)) item.infusion = effects_;
    if (auto rq = requests_.find(slot); rq != requests_.end()) {
        item.wield = rq->second.wield;
        item.socket = rq->second.socket;
        item.grip = rq->second.grip;
        item.itemPose = rq->second.item_pose;
        item.version = rq->second.version;
    }
    item.atlasDiffuse = tinted ? &*tinted : shares ? &empty_atlas(false) : nullptr;
    item.atlasNormal = tinted_normal ? &*tinted_normal : shares ? &empty_atlas(true) : nullptr;
    item.atlasLater = shares;
    if (ch::is_socket_slot((Slot)slot)) {
        // By its skin where one was picked: a model can serve several, a longbow's and a short bow's.
        const auto asked = requests_.find(slot);
        const uint32_t skin = asked != requests_.end() ? skin_named(asked->second) : 0;
        if (slot == (int)Slot::Back) {
            item.backOnBody = castlemist::cmap::back_on_body(skin, model);
        } else {
            auto weapon = castlemist::cmap::weapon_facts(skin, model);
            if (!weapon && skin) weapon = castlemist::cmap::weapon_facts(0, model);
            if (weapon) item.weaponType = weapon->part, item.weaponPlace = weapon->place;
        }
    }
    if (slot == (int)Slot::Back)   // dyed in its shader, where armor's dyes are in the atlas
        if (!w.dyes.empty()) item.uniforms = castlemist::ripper::manifest_dye_uniforms(w.dyes);
    if (races_[(size_t)race_].rfind("Sylvari", 0) == 0 && look_options_)
        item.uniforms["sylglow"] = castlemist::ripper::shader_glow(*look_options_);
    if (slot == (int)Slot::Back && look_options_) item.backParts = look_options_->back_parts;
    if (!bv::equip(dat_, item, error)) {
        if (new_skin) bare_ = std::move(skin_before);
        return false;
    }
    const bool shared_before = pieces_.count(slot) && !pieces_[slot]->rects.empty();
    pieces_[slot] = std::move(piece);
    if (slot == (int)Slot::Face && !rebuilding_) shape_body();   // the bone regions are the face's own
    if (atlas_later_) return true;
    // Every part's atlas gained (or lost) this part's rects.
    if (shares) share_atlas(&*tinted, tinted_normal ? &*tinted_normal : nullptr);
    else if (shared_before || new_skin) refresh_atlases();
    return true;
}

const char* weapon_set_label(int set) {
    static constexpr const char* kNames[kWeaponSets] = {"Set 1", "Set 2", "Water 1", "Water 2"};
    return set >= 0 && set < kWeaponSets ? kNames[set] : "";
}

namespace {
struct WeaponKey {
    const char* name;
    int set;
    Slot slot;
};
constexpr WeaponKey kWeaponKeys[] = {
    {"WeaponA1", 0, Slot::MainHand}, {"WeaponA2", 0, Slot::OffHand},        {"Shield", 0, Slot::Shield},
    {"WeaponB1", 1, Slot::MainHand}, {"WeaponB2", 1, Slot::OffHand},        {"ShieldB", 1, Slot::Shield},
    {"WeaponAquaticA", 2, Slot::MainHand}, {"WeaponAquaticB", 3, Slot::MainHand}};
} // namespace

std::string weapon_key(int set, Slot slot) {
    for (const WeaponKey& k : kWeaponKeys)
        if (k.set == set && k.slot == slot) return k.name;
    return {};
}

std::optional<std::pair<int, Slot>> weapon_place(const std::string& key) {
    for (const WeaponKey& k : kWeaponKeys)
        if (key == k.name) return std::pair{k.set, k.slot};
    return std::nullopt;
}

int worn_weapon_set(const castlemist::character::CharacterManifest& manifest) {
    const auto has = [&](int set) {
        return std::any_of(manifest.pieces.begin(), manifest.pieces.end(), [&](const castlemist::character::ManifestPiece& p) {
            const auto at = weapon_place(p.slot);
            return at && at->first == set && (p.skin_id || !p.file_ids.empty());
        });
    };
    return !has(0) && has(1) ? 1 : 0;
}

std::optional<Slot> slot_for_manifest(const std::string& m) {
    static const std::pair<const char*, Slot> kMap[] = {
        {"Helm", Slot::Head},       {"Shoulders", Slot::Shoulders}, {"Coat", Slot::Chest},
        {"Gloves", Slot::Gloves},   {"Leggings", Slot::Legs},       {"Boots", Slot::Boots},
        {"Backpack", Slot::Back},   {"WeaponA1", Slot::MainHand},   {"WeaponA2", Slot::OffHand},
        {"Shield", Slot::Shield}};
    for (const auto& [name, slot] : kMap)
        if (m == name) return slot;
    return std::nullopt;
}

bool Editor::build(const Plan& plan, Groundwork& ground, std::vector<std::string>& notes, std::string& error) {
    if (!begin(std::shared_ptr<const Plan>(std::shared_ptr<const Plan>{}, &plan), ground, notes, error)) return false;
    while (put_next(notes)) {}
    return true;
}

bool Editor::begin(std::shared_ptr<const Plan> plan, Groundwork& ground, std::vector<std::string>& notes, std::string& error) {
    CM_EDITOR_VIEW;
    if (!ground.rig) {
        error = ground.error.empty() ? "it was not read" : ground.error;
        return false;
    }
    if (!bv::load_character_rig(dat_, *ground.rig, error)) return false;
    going_.reset();
    const castlemist::ripper::AssemblyOptions& look = plan->look;
    race_ = plan->race;
    requests_.clear();
    candidates_.clear();
    notes_.clear();
    pieces_.clear();
    outfit_id_ = 0;
    hidden_.clear();
    hidden_by_hand_.clear();
    shown_by_hand_.clear();
    piece_dyes_.clear();
    dyed_back_ = 0;
    *bag_ = {};
    bag_->set = plan->weapon_set;
    if (plan->extras) {
        colors_.clear();
        for (const auto& [slot, c] : plan->extras->colors) colors_[(int)slot] = c;
        skin_ = plan->extras->skin;
    }
    undergarments_ = underwear_of(race_);
    // What its steps and its emotes leave. The archive is the application's: it outlives the view.
    worn_more_ = castlemist::ripper::worn_more(std::shared_ptr<Gw2Dat>(std::shared_ptr<void>{}, &dat_), races_[(size_t)race_],
                                               bv::character_bone_names(), false);
    bv::set_worn_more(dat_, worn_more_);
    bare_ = std::move(ground.bare);
    to_infuse_.clear();
    effects_ = std::move(ground.infusion);
    infusion_ = effects_ ? plan->manifest.infusion : 0;
    if (plan->manifest.infusion && !infusion_) notes.push_back("the infusion");
    set_emblem(plan->manifest.emblem, std::move(ground.emblem));
    if (plan->manifest.emblem.any() && !emblem_.any()) notes.push_back("the guild emblem");
    look_options_ = plan->shared_look ? plan->shared_look : std::make_shared<const castlemist::ripper::AssemblyOptions>(look);
    look_ = look_of(*look_options_);
    bounds_ = {};
    stock_ = std::move(ground.parts);
    joints_ = std::move(ground.joints);
    sliders_ = std::move(ground.sliders);
    slider_values_.clear();
    if (sliders_) {
        std::vector<std::string> unknown;
        slider_values_ = castlemist::face::match_sliders(*sliders_, look.face_sliders, &unknown);
        for (const std::string& name : unknown) notes.push_back("the face setting " + name);
    }
    if (!plan->by_hand && !bare_ && (look.beard >= 0 || look.pattern >= 0 || look.eye_tint))
        notes.push_back("the beard, the skin pattern and the eye color");
    rest_ = std::make_unique<Rest>();
    const auto& files = comp_->races[(size_t)race_index_[(size_t)race_]].file_data;
    for (const auto& [slot, token] : race_parts(race_, look_, bare_.has_value()))
        if (const auto it = files.find(token); it != files.end() && it->second.mesh_base) {
            rest_->race.emplace_back(slot, it->second.mesh_base);
            notes_[slot] = "default: " + token_name(token);
        }
    rest_->plan = std::move(plan);
    atlas_later_ = rebuilding_ = true;
    return true;
}

// One of the race's parts or of the worn pieces; after the last one the atlas, once, with every part in.
bool Editor::put_next(std::vector<std::string>& notes) {
    if (!rest_) return false;
    CM_EDITOR_VIEW;
    const auto& pieces = rest_->plan->manifest.pieces;
    if (live() && rest_->next < rest_->race.size()) {
        const auto [slot, model] = rest_->race[rest_->next++];
        std::string why;
        if (!equip_model(slot, model, why)) notes_.erase(slot);
        if (rest_->next < rest_->race.size()) return true;
        rebuilding_ = false;
        if (bare_) {
            bare_->models.clear();
            for (const auto& [at, piece] : pieces_) bare_->models[at] = piece->model;
            bv::set_character_bounds(bare_->centre.data(), bare_->radius);
            bounds_ = {bare_->centre[0], bare_->centre[1], bare_->centre[2], bare_->radius};
        }
        refresh_hidden();
        shape_body();
        return true;
    }
    if (const size_t at = rest_->next - rest_->race.size(); live() && at < pieces.size()) {
        ++rest_->next;
        put_piece(pieces[at], notes);
        return true;
    }
    if (const castlemist::character::WornOutfit& outfit = rest_->plan->outfit;
        live() && outfit.id && rest_->next == rest_->race.size() + pieces.size()) {
        ++rest_->next;
        outfit_helm_ = outfit.helm;
        SlotRequest req;
        req.kind = SourceKind::Outfit;
        req.text = std::to_string(outfit.id);
        std::string why;
        if (!apply(Slot::Outfit, req, why)) notes.push_back("the outfit: " + why);
        return true;
    }
    for (const std::string& name : rest_->plan->outfit.hidden) {
        const std::optional<Slot> slot = name == "Outfit" ? std::optional(Slot::Outfit) : rest_->plan->slot_of(name);
        if (slot && can_hide(*slot) && equipped(*slot)) hidden_.insert((int)*slot);
    }
    const std::shared_ptr<const Extras> extras = rest_->plan->extras;
    if (extras && live())
        for (const Slot s : {Slot::Chest, Slot::Legs})   // the underwear
            if (extras->gone.count(s)) take_off((int)s);
    rest_.reset();
    stock_.reset();
    rebuilding_ = false;
    if (live()) refresh_atlases();
    if (live() && !hidden_.empty()) refresh_hidden();
    atlas_later_ = false;
    if (!extras || !live()) return false;
    for (const Slot s : {Slot::Hair, Slot::Face})
        if (extras->gone.count(s)) remove(s);
    for (const auto& [slot, model] : extras->head) {
        std::string why;
        if (!apply(slot, {SourceKind::ModelFile, std::to_string(model)}, why)) notes.push_back(ch::slot_label(slot) + (": " + why));
    }
    hidden_by_hand_ = extras->hidden;
    shown_by_hand_ = extras->shown;
    refresh_hidden();
    return false;
}

// A ripped character's piece in its slot, or a note why not.
void Editor::put_piece(const castlemist::character::ManifestPiece& p, std::vector<std::string>& notes) {
    if (p.skin_id == 0 && p.file_ids.empty()) return;
    const int set = bag_->set;
    if (const auto at = weapon_place(p.slot); at && at->first != set) return bag_piece(at->first, at->second, p, notes);
    const std::optional<Slot> slot = rest_ ? rest_->plan->slot_of(p.slot) : slot_for_manifest(p.slot);
    if (!slot) return;
    std::string why;
    SlotRequest req;
    castlemist::character::ManifestPiece dressed = p;   // a back item with no dyes wears its own
    castlemist::character::add_back_dyes(dressed, castlemist::character::CmapAssetLookup{});
    piece_dyes_[(int)*slot] = dressed.dyes;
    if (*slot == Slot::Back) dyed_back_ = p.skin_id;
    const Extras* extras = rest_ ? rest_->plan->extras.get() : nullptr;
    if (extras)
        if (const auto it = extras->worn.find(*slot); it != extras->worn.end()) req = it->second;
    if (p.version) req.version = p.version;
    if (p.skin_id) {
        req.kind = SourceKind::Skin;
        req.text = std::to_string(p.skin_id);
        if (apply(*slot, req, why)) {
            // A skin can have more models than one, and < and > go through them.
            if (extras && !p.file_ids.empty() && equipped(*slot) != p.file_ids.front()) {
                const std::vector<uint32_t>& models = candidates(*slot);
                if (std::find(models.begin(), models.end(), p.file_ids.front()) != models.end()) step_to(*slot, p.file_ids.front(), why);
            }
            return;
        }
    }
    if (!p.file_ids.empty()) {
        std::string why2;
        req.kind = SourceKind::ModelFile;
        req.text = std::to_string(p.file_ids.front());
        req.token = p.skin_token;
        if (*slot == Slot::Back) dyed_back_ = 0;   // a model file names no skin
        if (apply(*slot, req, why2)) return;
        if (why.empty()) why = why2;
    }
    piece_dyes_.erase((int)*slot);
    notes.push_back(p.slot + ": " + (why.empty() ? std::string("no model") : why));
}

// The Ripper builds the same character with nothing on; its atlas is this view's skin and hair.
std::optional<Editor::Bare> Editor::paint_bare(const std::string& dat_path, const castlemist::character::CharacterManifest& manifest,
                                               const castlemist::ripper::AssemblyOptions& look) {
    castlemist::character::CharacterManifest nothing_on = manifest;
    nothing_on.pieces.clear();
    nothing_on.infusion = 0;   // the game's shaders lay it on
    castlemist::ripper::AssemblyOptions opt = look;
    opt.weapons = castlemist::ripper::WeaponPlacement::None;
    opt.physique = -1;   // the caller has its skin style
    opt.face_morphs = opt.animations = opt.vrchat = opt.research = false;
    opt.game_materials = true;
    ModelPreview m;
    if (!castlemist::ripper::assemble_character_model(nothing_on, dat_path, m, opt).ok) return std::nullopt;
    fit_model_bounds(m);
    // The atlases the game's shaders of the body read (AssemblyOptions::game_materials).
    const ModelTextureCPU *d = nullptr, *n = nullptr;
    for (const ModelTextureCPU& t : m.textures) {
        if (t.fileId != 0 || t.width != kAtlasSide || t.height != kAtlasSide) continue;
        (t.isNormal ? n : d) = &t;   // the last one: the first is the exports'
    }
    if (!d || !n) return std::nullopt;
    Bare bare{*d, *n, {}, {}, {m.center[0], m.center[1], m.center[2]}, m.radius};
    for (const GameMaterial& g : m.gameMaterials)
        for (const GameSamplerCPU& s : g.samplers)
            if (s.glowMask && s.gameTex >= 0) bare.glow = m.textures[(size_t)s.gameTex];
    return bare;
}

bool Editor::apply(Slot slot, const SlotRequest& request, std::string& error) {
    CM_EDITOR_VIEW;
    const int s = (int)slot;
    const SlotRequest previous = requests_.count(s) ? requests_[s] : SlotRequest{};
    const Resolution r = resolve_source(slot, request.kind, request.text, lookups(race_));
    if (!r.ok()) {
        error = r.note;
        return false;
    }
    if (slot == Slot::Outfit) {
        const std::vector<Garment> set = garments(race_, r.outfit ? r.appearance : 0, r.models.front(), rest_ ? &rest_->plan->outfit : nullptr);
        if (set.empty()) error = "that is not a coat, which an outfit needs";
        const std::set<int> hidden = hidden_;
        hidden_.erase(s);
        if (set.empty() || !wear_garments(r.outfit ? r.appearance : 0, set, error)) {
            hidden_ = hidden;
            return false;
        }
        requests_[s] = request;
        candidates_.erase(s);   // stepping goes through the outfits
        notes_[s] = r.note;
        return true;
    }
    requests_[s] = request;
    requests_[s].skin = r.outfit ? 0 : r.appearance;
    const auto dyes_before = piece_dyes_;
    const uint32_t dyed_before = dyed_back_;
    const std::set<int> hidden_before = hidden_;
    hidden_.erase(s);   // what is put on is seen
    if (slot == Slot::Back && (r.appearance != dyed_back_ || !piece_dyes_.count(s))) {
        dyed_back_ = r.appearance;
        piece_dyes_[s] = castlemist::character::CmapAssetLookup{}.back_dyes(r.appearance);
    }
    // The first candidate the surface takes: a skin's assets can include models that
    // do not belong in this slot (the surface refuses them and says why).
    std::string first_error;
    for (uint32_t m : r.models) {
        std::string why;
        if (equip_model(s, m, why, piece_token(race_, slot, r, request.token))) {
            equip_overlap(s);
            refresh_hidden();
            candidates_[s] = r.models;
            notes_[s] = r.note + (m == r.models.front() ? "" : " (candidate " + model_label(m) + ")");
            return true;
        }
        if (first_error.empty()) first_error = why;
    }
    requests_[s] = previous;
    piece_dyes_ = dyes_before;
    dyed_back_ = dyed_before;
    hidden_ = hidden_before;
    error = first_error;
    return false;
}

// What step() goes through: the last apply()'s candidates, or the race's wardrobe for the slot.
std::vector<uint32_t> Editor::step_list(Slot slot) {
    const auto it = candidates_.find((int)slot);
    return it != candidates_.end() && it->second.size() > 1 ? it->second : wardrobe(slot);
}

uint32_t Editor::next(Slot slot, int direction, uint32_t from) {
    const std::vector<uint32_t> list = step_list(slot);
    return list.empty() ? 0 : step_candidate(list, from, direction);
}

bool Editor::step(Slot slot, int direction, std::string& error) {
    return step_to(slot, next(slot, direction, stands_at(slot)), error);
}

bool Editor::step_to(Slot slot, uint32_t model, std::string& error) {
    CM_EDITOR_VIEW;
    const int s = (int)slot;
    if (!model) {
        error = "nothing to step through for this slot: apply a source first";
        return false;
    }
    const std::set<int> hidden = hidden_;
    hidden_.erase(s);   // what is put on is seen
    if (slot == Slot::Outfit) {
        if (!wear_garments(model, garments(race_, model, 0), error)) {
            hidden_ = hidden;
            return false;
        }
        notes_[s] = "outfit " + std::to_string(model);
        return true;
    }
    std::vector<uint32_t> list = step_list(slot);
    const auto asked = requests_.find(s);
    const char version = asked != requests_.end() && model != equipped(slot) ? std::exchange(asked->second.version, 0) : 0;   // it was of the other model
    if (!equip_model(s, model, error)) {
        hidden_ = hidden;
        if (version) requests_[s].version = version;
        return false;
    }
    equip_overlap(s);
    refresh_hidden();
    notes_[s] = "candidate " + model_label(model);
    candidates_[s] = std::move(list);
    return true;
}

// The overlap mesh of the piece now in @p slot, in place of the last one's.
void Editor::equip_overlap(int slot) {
    const int at = overlap_of(slot);
    bool painted = false;   // the last one's texture is in the atlas
    if (const auto last = pieces_.find(at); last != pieces_.end()) {
        painted = !last->second->rects.empty();
        pieces_.erase(last);
        bv::unequip(at);
    }
    const auto piece = pieces_.find(slot);
    const bool has = piece != pieces_.end() && !ch::is_socket_slot((Slot)slot);
    const uint64_t token = has ? piece->second->token : 0;
    const uint32_t over = has ? overlap_model(race_, token, piece->second->model) : 0;
    std::string why;   // a piece whose overlap does not load is still worn
    const bool on = over && equip_model(at, over, why, token);
    if (painted && !atlas_later_ && (!on || pieces_.at(at)->rects.empty())) refresh_atlases();
}

// Puts @p set on over the armor, in place of the outfit before. The coat decides: without it that one stays.
bool Editor::wear_garments(uint32_t outfit, const std::vector<Garment>& set, std::string& error) {
    if (set.empty()) {
        error = "that outfit is not made for this race";
        return false;
    }
    const auto dyes_before = piece_dyes_;
    const bool later = std::exchange(atlas_later_, true);   // one atlas at the end
    std::set<int> on;
    for (const Garment& g : set) {
        const int slot = kOutfit + (int)g.slot;
        piece_dyes_.erase(slot);
        if (g.dyes) piece_dyes_[slot] = *g.dyes;
        std::string why;
        if (!equip_model(slot, g.model, why, g.token)) {
            if (on.empty()) {
                piece_dyes_ = dyes_before;
                atlas_later_ = later;
                error = why;
                return false;
            }
            continue;
        }
        on.insert(slot);
        equip_overlap(slot);
    }
    for (int s = 0; s < ch::kSlotCount; ++s)
        if (const int slot = kOutfit + s; !on.count(slot)) take_off(slot);
    outfit_id_ = outfit;
    atlas_later_ = later;
    if (!later) refresh_atlases();
    refresh_hidden();
    return true;
}

void Editor::take_off(int slot) {
    for (const int at : {overlap_of(slot), slot})
        if (pieces_.erase(at)) bv::unequip(at);
    piece_dyes_.erase(slot);
    if (slot < kBase) hidden_.erase(slot);
}

bool Editor::outfit_has_helm() const { return pieces_.count(kOutfitHelm) != 0; }

bool Editor::can_hide(Slot slot) {
    return slot == Slot::Head || slot == Slot::Shoulders || slot == Slot::Gloves || slot == Slot::Outfit || ch::is_socket_slot(slot);
}

void Editor::show_piece(Slot slot, bool on) {
    CM_EDITOR_VIEW;
    if (on == piece_shown(slot) || (!on && (!can_hide(slot) || !equipped(slot)))) return;
    if (on) hidden_.erase((int)slot);
    else hidden_.insert((int)slot);
    if (!live()) return;
    refresh_atlases();
    refresh_hidden();
}

void Editor::show_outfit_helm(bool on) {
    CM_EDITOR_VIEW;
    if (on == outfit_helm_) return;
    outfit_helm_ = on;
    if (!live() || !outfit_has_helm()) return;
    refresh_atlases();
    refresh_hidden();
}

void Editor::remove(Slot slot) {
    CM_EDITOR_VIEW;
    hidden_.erase((int)slot);
    if (slot == Slot::Outfit) {
        for (int s = 0; s < ch::kSlotCount; ++s) take_off(kOutfit + s);
        outfit_id_ = 0;
        notes_.erase((int)slot);
        requests_.erase((int)slot);
        if (live()) refresh_atlases();
        refresh_hidden();
        return;
    }
    const uint32_t worn = equipped(slot);
    if (pieces_.erase(kOverlap + (int)slot)) bv::unequip(kOverlap + (int)slot);
    bv::unequip((int)slot);
    auto it = pieces_.find((int)slot);
    const bool shared = it != pieces_.end() && !it->second->rects.empty();
    if (it != pieces_.end()) pieces_.erase(it);
    notes_.erase((int)slot);
    piece_dyes_.erase((int)slot);
    if (slot == Slot::Back) dyed_back_ = 0;
    bool new_skin = false;   // a head without this hair or face
    if (worn)
        if (const std::shared_ptr<const Head> head = head_with((int)slot, 0))
            if (std::optional<Bare> bare = take_head(*head)) bare_ = std::move(bare), new_skin = true;
    if (shared || new_skin) refresh_atlases();
    refresh_hidden();
    // Bare again: the underwear the race starts with goes back on (a second Remove takes it off).
    const uint32_t under = underwear_under(slot);
    if (!under || !worn || undergarments_.count(worn)) return;
    std::string why;   // a race without any stays as it is
    if (equip_model((int)slot, under, why)) notes_[(int)slot] = "default: " + names_[under];
    refresh_hidden();
}

uint32_t Editor::stands_at(Slot slot) const { return slot == Slot::Outfit ? outfit_id_ : equipped(slot); }

uint32_t Editor::equipped(Slot slot) const {
    auto it = pieces_.find(slot == Slot::Outfit ? kOutfitCoat : (int)slot);
    return it == pieces_.end() ? 0u : it->second->model;
}

uint32_t Editor::seen_model(Slot slot) const {
    const auto it = pieces_.find(outfit_seen() ? kOutfit + (int)slot : (int)slot);
    return it == pieces_.end() || !piece_shown(slot) ? 0u : it->second->model;
}

const std::vector<uint32_t>& Editor::candidates(Slot slot) const {
    static const std::vector<uint32_t> none;
    auto it = candidates_.find((int)slot);
    return it == candidates_.end() ? none : it->second;
}

std::string Editor::model_label(uint32_t model) const {
    auto it = names_.find(model);
    return std::to_string(model) + (it == names_.end() ? "" : "  " + it->second);
}

std::string Editor::note(Slot slot) const {
    auto it = notes_.find((int)slot);
    return it == notes_.end() ? std::string() : it->second;
}

bool Editor::set_piece_color(Slot slot, std::optional<Rgb> color, std::string& error) {
    CM_EDITOR_VIEW;
    const int s = (int)slot;
    auto it = pieces_.find(slot == Slot::Outfit ? kOutfitCoat : s);
    if (it == pieces_.end() || !it->second->diffuse) {
        error = it == pieces_.end() ? "the slot is empty" : "this piece has no texture to tint";
        return false;
    }
    if (color) colors_[s] = *color;
    else colors_.erase(s);
    refresh_atlases();
    return true;
}

std::optional<Rgb> Editor::piece_color(Slot slot) const {
    auto it = colors_.find((int)slot);
    return it == colors_.end() ? std::nullopt : std::optional<Rgb>(it->second);
}

void Editor::set_skin_tone(std::optional<Rgb> tone) {
    CM_EDITOR_VIEW;
    skin_ = tone;
    refresh_atlases();
}

std::string Editor::status(Slot slot) const {
    CM_EDITOR_VIEW;
    if (!live()) return race_ < 0 ? "Choose a race and build it." : "The Game 1:1 view shows something else now: build again.";
    for (const bv::PartInfo& p : bv::equipped_parts()) {
        if (p.slot != (slot == Slot::Outfit ? kOutfitCoat : (int)slot)) continue;
        std::string s = std::to_string(p.draws) + (p.draws == 1 ? " mesh" : " meshes");
        if (p.skipped) s += ", " + std::to_string(p.skipped) + " not drawn";
        if (p.missingTextures) s += ", " + std::to_string(p.missingTextures) + " missing textures";
        s += ". ";
        if (!p.socket.empty()) {
            s += (p.grip.empty() ? std::string("item origin") : p.grip) + " -> " + p.socket + " (" + p.how + ")";
            if (!p.pose.empty()) s += ", pose " + p.pose;
        } else {
            s += "It moves with the character.";
        }
        if (!piece_shown(slot)) s += " It is hidden.";
        else if (p.underShield) s += " The shield on the back hides it, as in the game.";
        else if (is_garment(p.slot) && p.slot < kOutfit && outfit_seen()) s += " The outfit hides it.";
        return s;
    }
    return std::string(ch::slot_label(slot)) + " is empty.";
}

// ---- several changes at once --------------------------------------------------------------

struct Editor::Try {
    Held held;
    std::vector<Want> wants;
};

struct Editor::OutfitTry {
    uint32_t id = 0;
    bool hidden = false;
    std::vector<Garment> set;
    std::optional<SlotRequest> request;
    std::string note;
    std::vector<Want> wants;
};

struct Editor::LookTry {
    castlemist::ripper::AssemblyOptions options;
    std::map<std::string, float> sliders;
    std::optional<Rgb> tone;
    std::map<int, Held> parts;   // the face, the hair, the ears, the beard; a model of 0: none
    std::shared_ptr<const castlemist::ripper::AssemblyOptions> shared;   // a state's: `options` are these
    std::vector<Want> wants;
    std::shared_ptr<const Head> head;
};

struct Editor::State {
    int race = -1;
    std::shared_ptr<const castlemist::ripper::AssemblyOptions> look;   // the very same for as long as it is the same look
    std::map<std::string, float> sliders;
    std::optional<Rgb> skin;
    std::map<int, Rgb> colors;
    std::map<int, Held> held;   // the slots with something on, the ears and the beard; not the bare body
    uint32_t outfit = 0;
    std::vector<Garment> garments;
    Held outfit_held;           // how it was asked for
    bool helm = true;
    std::set<int> hidden;
    std::set<DrawKey> hidden_by_hand, shown_by_hand;
    uint32_t infusion = 0;
    std::shared_ptr<const castlemist::infusion::Effects> effects;
    castlemist::character::GuildEmblem emblem;
    EmblemPicture emblem_picture;
    std::array<float, 4> bounds{};
    Bag bag;
};

struct Editor::Change {
    std::map<int, std::vector<Try>> slots;            // none to try: the slot is emptied
    std::optional<std::vector<OutfitTry>> outfits;    // the same for the outfit
    std::vector<LookTry> looks;                       // none: the look stays
    bool only_dyes = false;                           // the models are those that were on
    std::shared_ptr<const State> to;                  // plan_state()'s: what the rest is to be as well
    std::optional<int> set;                           // this weapon set comes into the hands, `slots` with it
};

struct Editor::Going {
    enum class What { Look, Part, Again, Slot, Outfit };   // Again: a piece that has the skin's colour in it
    std::shared_ptr<const Change> change;
    std::shared_ptr<Change> back;   // the slots and the outfit as they were, for one that does not go on
    std::vector<std::pair<What, int>> steps;
    size_t next = 0, pick = 0;   // the step, and which of its picks
    bool started = false;        // pick is this step's
    size_t look = 0;
};

const SlotRequest* Editor::request(Slot slot) const {
    const auto it = requests_.find((int)slot);
    return it == requests_.end() ? nullptr : &it->second;
}

Editor::Held Editor::held(int slot) const {
    Held h;
    if (const auto it = pieces_.find(slot); it != pieces_.end()) h.model = it->second->model, h.token = it->second->token;
    if (const auto it = piece_dyes_.find(slot); it != piece_dyes_.end()) h.dyes = it->second;
    if (slot == (int)Slot::Back) h.dyed_back = dyed_back_;
    h.hidden = hidden_.count(slot) != 0;
    if (const auto it = requests_.find(slot); it != requests_.end()) h.request = it->second;
    if (const auto it = notes_.find(slot); it != notes_.end()) h.note = it->second;
    if (const auto it = candidates_.find(slot); it != candidates_.end()) h.candidates = it->second;
    return h;
}

Editor::Try Editor::to_put_back(int slot) const {
    Try t{held(slot), {}};
    Wanted wants;
    want_piece(wants, dress(), slot, t.held.model, t.held.token);
    t.wants = std::move(wants.parts);
    return t;
}

std::vector<int> Editor::skin_coloured() const {
    std::vector<int> out;
    for (const auto& [slot, piece] : pieces_) {
        if (!is_garment(slot)) continue;
        const auto* fd = file_data(race_, piece->token ? piece->token : token_of(piece->model, slot >= kOutfit ? slot - kOutfit : slot), piece->model);
        if (undergarments_.count(piece->model) || (fd && fd->mask_dye[0] && !fd->offers_dye(0))) out.push_back(slot);
    }
    return out;
}

// The dyes a slot has now. One without any takes those of the rest of the armor, the coat's first.
std::vector<castlemist::character::ManifestDye> Editor::present_dyes(int slot) const {
    for (const int from : {slot, (int)Slot::Chest, (int)Slot::Legs, (int)Slot::Head, (int)Slot::Shoulders, (int)Slot::Gloves, (int)Slot::Boots})
        if (const auto it = piece_dyes_.find(from); it != piece_dyes_.end() && !it->second.empty()) return it->second;
    return {};
}

// @p dyes for another piece: the same colours, as its own materials show them. A channel the last piece did
// not have takes one of the colours it had.
std::vector<castlemist::character::ManifestDye> Editor::dyes_on(int slot, uint32_t model, uint64_t token,
                                                                const std::vector<castlemist::character::ManifestDye>& dyes) const {
    static const char* const kMaterials[] = {"cloth", "leather", "metal", "fur"};
    const auto* fd = file_data(race_, token, model);
    if (!fd) fd = file_data(race_, token_of(model, slot >= kOutfit ? slot - kOutfit : slot), model);
    if (!fd || dyes.empty()) return dyes;
    const castlemist::cmap::Palette* palette = castlemist::ripper::dye_palette();
    std::vector<castlemist::character::ManifestDye> out;
    for (int channel = 0; channel < 4; ++channel) {
        if (!fd->offers_dye((size_t)channel)) continue;
        const auto own = std::find_if(dyes.begin(), dyes.end(), [&](const auto& d) { return d.slot == channel; });
        castlemist::character::ManifestDye d = own != dyes.end() ? *own : dyes[(size_t)channel % dyes.size()];
        d.slot = channel;
        const size_t material = (fd->dye_flags >> (2 * channel)) & 3u;
        if (palette && d.color_id)
            for (const castlemist::cmap::PaletteColor& c : palette->colors) {
                if (c.id != d.color_id || c.materials.empty()) continue;
                d.material = kMaterials[material];
                d.shift = castlemist::ripper::to_dye_shift(c.materials[std::min(material, c.materials.size() - 1)]);
                d.rgb = castlemist::ripper::dye_swatch(*palette, c, (int)material);
                d.known = true;
                break;
            }
        out.push_back(std::move(d));
    }
    return out;
}

// What the slot holds, in other dyes.
Editor::Try Editor::in_dyes(int slot, const std::optional<std::vector<castlemist::character::ManifestDye>>& dyes) const {
    Try t{held(slot), {}};
    t.held.dyes = dyes;
    Dress as = dress();
    as.dyes.erase(slot);
    if (dyes) as.dyes[slot] = *dyes;
    Wanted wants;
    want_piece(wants, as, slot, t.held.model, t.held.token);
    t.wants = std::move(wants.parts);
    return t;
}

// A change of dyes alone, on what is worn now: a slot with another piece since it was planned is left out.
std::shared_ptr<const Editor::Change> Editor::dyes_now(const Change& planned) const {
    auto out = std::make_shared<Change>();
    out->only_dyes = true;
    for (const auto& [slot, tries] : planned.slots) {
        const Held now = held(slot);
        if (!tries.empty() && now.model == tries.front().held.model && now.token == tries.front().held.token)
            out->slots[slot] = {in_dyes(slot, tries.front().held.dyes)};
    }
    if (OutfitTry now = outfit_now(); planned.outfits && !planned.outfits->empty() && !now.set.empty()) {
        const OutfitTry& was = planned.outfits->front();
        const auto same = [](const Garment& a, const Garment& b) { return a.slot == b.slot && a.model == b.model && a.token == b.token; };
        if (now.id == was.id && std::equal(now.set.begin(), now.set.end(), was.set.begin(), was.set.end(), same)) {
            now.set = was.set;
            now.wants = was.wants;
            out->outfits = std::vector<OutfitTry>{std::move(now)};
        }
    }
    return out;
}

// Whether a body type leaves the race its size. The lists hold a few that only NPCs have: a norn man half as tall,
// two very tall norn women (2026-12-29: 0.51, 1.08 and 1.06 of the race's height; the other 78 are 0.985 to 1.009).
static bool of_usual_size(const ModelPreview& rig, const castlemist::composite::BoneScalePreset& type) {
    constexpr float kMost = 0.03f;
    const auto height = [](const ModelPreview& m) {
        float low = 0, high = 0;
        for (const ModelJoint& j : m.joints) low = std::min(low, j.pos[2]), high = std::max(high, j.pos[2]);
        return high - low;
    };
    ModelPreview shaped;
    shaped.joints = rig.joints;
    castlemist::ripper::apply_physique(shaped, type);
    const float usual = height(rig);
    return usual <= 0 || std::abs(height(shaped) / usual - 1.0f) <= kMost;
}

LookChoices Editor::look_choices() const {
    LookChoices out;
    if (race_ < 0 || !comp_) return out;
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    // By place in the race's list; some lists name styles no race has a model for.
    const auto there = [&](const std::vector<uint64_t>& list, std::vector<int>& into, const std::vector<uint64_t>* offered = nullptr) {
        for (size_t i = 0; i < list.size(); ++i) {
            const auto it = r.file_data.find(list[i]);
            if (it == r.file_data.end() || !it->second.mesh_base) continue;
            if (offered && !offered->empty() && std::find(offered->begin(), offered->end(), list[i]) == offered->end()) continue;
            into.push_back((int)i);
        }
    };
    there(r.faces, out.faces, sliders_ ? &sliders_->faces : nullptr);   // not the ones of named characters
    there(r.hair_styles, out.hairs);
    there(r.ears, out.ears);
    there(r.beards, out.beards);
    for (size_t i = 0; i < r.skin_patterns.size(); ++i) out.patterns.push_back((int)i);
    for (size_t i = 0; i < r.body_bone_scales.size(); ++i)
        if (!joints_ || of_usual_size(*joints_, r.body_bone_scales[i])) out.physiques.push_back((int)i);
    const auto [race, gender] = race_and_gender(races_[(size_t)race_]);
    const castlemist::ripper::RacePalettes own = castlemist::ripper::race_palettes(race, gender);
    const auto colours = [](uint32_t uid, std::vector<uint32_t>& into) {
        if (const castlemist::cmap::Palette* p = uid ? castlemist::cmap::palette(uid) : nullptr)
            for (const castlemist::cmap::PaletteColor& c : p->colors)
                if (c.id && !c.materials.empty()) into.push_back(c.id);
    };
    colours(own.skin, out.skin);
    colours(own.hair, out.hair);
    colours(own.accessory, out.hair2);
    colours(own.eye, out.eyes);
    colours(own.pattern, out.pattern_colors);
    colours(own.glow, out.glow);
    if (sliders_)
        for (const castlemist::face::Slider& s : sliders_->sliders) out.sliders.push_back(s.name);
    return out;
}

// The head @p models with the colours of @p options, and the skin painted for it.
Editor::LookTry Editor::look_try(castlemist::ripper::AssemblyOptions options, std::map<int, uint32_t> models) const {
    LookTry out;
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    Dress as = dress();
    as.look = look_of(options);
    auto head = std::make_shared<Head>();
    head->dat_path = dat_.file_info.file_path;
    std::tie(head->manifest.race, head->manifest.gender) = race_and_gender(races_[(size_t)race_]);
    head->look = options;
    for (const auto& [slot, model] : models) {
        Held& h = out.parts[slot];
        h.model = model;
        if (model) {
            out.wants.push_back(want(as, slot, model));
            h.note = "default: " + (names_.count(model) ? names_.at(model) : std::to_string(model));
        }
        if (slot != (int)Slot::Face && slot != (int)Slot::Hair) continue;
        const std::vector<uint64_t>& list = slot == (int)Slot::Face ? r.faces : r.hair_styles;
        const uint64_t token = model ? token_of(model, slot) : 0;
        const auto it = token ? std::find(list.begin(), list.end(), token) : list.end();
        (slot == (int)Slot::Face ? head->look.face : head->look.hair) = it == list.end() ? -1 : (int)(it - list.begin());
        if (it != list.end()) head->models[slot] = model;
    }
    Wanted garb;
    for (const int slot : skin_coloured()) want_piece(garb, as, slot, pieces_.at(slot)->model, pieces_.at(slot)->token);
    out.wants.insert(out.wants.end(), std::make_move_iterator(garb.parts.begin()), std::make_move_iterator(garb.parts.end()));
    if (head->look.face != options.face) head->look.face_variant = 0;   // it was the other face's
    out.options = std::move(options);
    out.head = std::move(head);
    return out;
}

std::shared_ptr<const Editor::Change> Editor::plan_change(const Picks& picks, std::string& error) const {
    namespace c = castlemist::character;
    if (!live()) {
        error = "build a character first";
        return nullptr;
    }
    auto out = std::make_shared<Change>();
    const c::CmapAssetLookup assets;
    const Lookups look_up = lookups(race_);
    for (const auto& [slot, skins] : picks.skins) {
        const bool socket = ch::is_socket_slot(slot);
        const std::vector<c::ManifestDye> dyes = socket ? std::vector<c::ManifestDye>{} : present_dyes((int)slot);
        std::vector<Try> tries;
        for (const uint32_t skin : skins) {
            Try t;
            SlotRequest rq;
            rq.kind = SourceKind::Skin;
            rq.text = std::to_string(skin);
            rq.skin = skin;
            if (socket && slot != Slot::Back)   // stowed weapons stay stowed
                for (const Slot weapon : {slot, Slot::MainHand, Slot::OffHand, Slot::Shield})
                    if (const SlotRequest* now = equipped(weapon) ? request(weapon) : nullptr) {
                        rq.wield = now->wield;
                        break;
                    }
            const Resolution r = resolve_source(slot, rq.kind, rq.text, look_up);
            if (!r.ok()) continue;
            t.held.model = r.models.front();
            t.held.token = skin_piece(slot, r);
            if (!socket && !file_data(race_, t.held.token, t.held.model)) continue;   // not the body of a piece
            t.held.note = r.note;
            t.held.candidates = r.models;
            t.held.request = std::move(rq);
            if (slot == Slot::Back) t.held.dyes = assets.back_dyes(skin), t.held.dyed_back = skin;
            else if (!dyes.empty()) t.held.dyes = dyes_on((int)slot, t.held.model, t.held.token, dyes);
            Dress as = dress();
            as.dyes.erase((int)slot);
            as.skins[(int)slot] = skin;
            if (t.held.dyes) as.dyes[(int)slot] = *t.held.dyes;
            Wanted wants;
            want_piece(wants, as, (int)slot, t.held.model, t.held.token);
            t.wants = std::move(wants.parts);
            tries.push_back(std::move(t));
        }
        if (skins.empty() || !tries.empty()) out->slots[(int)slot] = std::move(tries);
    }
    const auto add_outfit = [&](OutfitTry t) {
        Wanted wants;
        want_garments(wants, dress(), t.set);
        t.wants = std::move(wants.parts);
        if (!out->outfits) out->outfits.emplace();
        out->outfits->push_back(std::move(t));
    };
    for (const uint32_t id : picks.outfits) {
        OutfitTry t;
        t.id = id;
        t.set = garments(race_, id, 0);
        if (t.set.empty()) continue;
        t.note = "outfit " + std::to_string(id);
        t.request.emplace();
        t.request->kind = SourceKind::Outfit;
        t.request->text = std::to_string(id);
        add_outfit(std::move(t));
    }
    if (picks.dyes) {
        std::vector<c::ManifestDye> dyes;
        for (int i = 0; i < 4; ++i) {
            c::ManifestDye d;
            d.slot = i;
            d.color_id = (*picks.dyes)[(size_t)i];
            d.color_name = castlemist::ripper::color_name(d.color_id);
            dyes.push_back(std::move(d));
        }
        if (OutfitTry now = outfit_now(); !now.set.empty() && !now.hidden) {
            for (Garment& g : now.set) g.dyes = dyes_on(kOutfit + (int)g.slot, g.model, g.token, dyes);
            add_outfit(std::move(now));
        } else {
            for (const auto& [slot, piece] : pieces_) {
                if (slot >= ch::kSlotCount || !is_garment(slot) || undergarments_.count(piece->model) || out->slots.count(slot)) continue;
                Try t{held(slot), {}};
                t.held.dyes = dyes_on(slot, t.held.model, t.held.token, dyes);
                Dress as = dress();
                as.dyes[slot] = *t.held.dyes;
                Wanted wants;
                want_piece(wants, as, slot, t.held.model, t.held.token);
                t.wants = std::move(wants.parts);
                out->slots[slot].push_back(std::move(t));
            }
        }
        if (out->slots.empty() && !out->outfits) {
            error = "there is no armor on to dye";
            return nullptr;
        }
    }
    for (const auto& [slot, dyes] : picks.slot_dyes)
        if (pieces_.count((int)slot)) out->slots[(int)slot] = {in_dyes((int)slot, dyes)};
    if (OutfitTry now = outfit_now(); !picks.outfit_dyes.empty() && !now.set.empty()) {
        for (Garment& g : now.set)
            if (const auto it = picks.outfit_dyes.find(g.slot); it != picks.outfit_dyes.end()) g.dyes = it->second;
        add_outfit(std::move(now));
    }
    out->only_dyes = picks.skins.empty() && picks.outfits.empty() && picks.looks.empty();
    if (!picks.looks.empty() && bare_ && look_options_) {
        const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
        const auto [race, gender] = race_and_gender(races_[(size_t)race_]);
        const auto model_of = [&](const std::vector<uint64_t>& list, int i) {
            const auto it = i >= 0 && (size_t)i < list.size() ? r.file_data.find(list[(size_t)i]) : r.file_data.end();
            return it == r.file_data.end() ? 0u : it->second.mesh_base;
        };
        for (const c::CharacterLook& look : picks.looks) {
            castlemist::ripper::AssemblyOptions options = *look_options_;
            castlemist::ripper::apply_look(options, look, race, gender);
            options.face_as_made = false;
            LookTry t = look_try(options, {{(int)Slot::Face, model_of(r.faces, look.face)},
                                           {(int)Slot::Hair, model_of(r.hair_styles, look.hair)},
                                           {kEars, model_of(r.ears, look.ears)},
                                           {kBeard, model_of(r.beards, look.beard)}});
            if (sliders_) t.sliders = castlemist::face::match_sliders(*sliders_, look.sliders);
            out->looks.push_back(std::move(t));
        }
    }
    if (out->slots.empty() && !out->outfits && out->looks.empty()) {
        error = "there is nothing to pick from for this character";
        return nullptr;
    }
    return out;
}

// The outfit's pieces, the coat first.
std::vector<Editor::Garment> Editor::garments_now() const {
    std::vector<Garment> out;
    for (const auto& [slot, piece] : pieces_) {
        if (slot < kOutfit || slot >= kOutfitOverlap) continue;
        const auto dyes = piece_dyes_.find(slot);
        out.push_back({(Slot)(slot - kOutfit), piece->model, piece->token,
                       dyes == piece_dyes_.end() ? std::nullopt : std::optional(dyes->second)});
    }
    std::stable_partition(out.begin(), out.end(), [](const Garment& g) { return g.slot == Slot::Chest; });
    return out;
}

// The outfit worn, as it is.
Editor::OutfitTry Editor::outfit_now() const {
    OutfitTry t;
    t.id = outfit_id_;
    t.hidden = !piece_shown(Slot::Outfit);
    t.set = garments_now();
    const Held h = held((int)Slot::Outfit);
    t.request = h.request;
    t.note = h.note;
    Wanted wants;
    want_garments(wants, dress(), t.set);
    t.wants = std::move(wants.parts);
    return t;
}

std::shared_ptr<Editor::Stock> Editor::read(Gw2Dat& dat, const Change& change, const std::atomic<bool>* stop) {
    using castlemist::exportgltf::parallel_for;
    auto out = std::make_shared<Stock>();
    const auto stopped = [&] { return stop && *stop; };
    using Parts = std::vector<std::pair<Want, std::shared_ptr<Part>>>;
    // Reads the first pick whose models all load; the only one there is counts as it is.
    const auto first = [&](const auto& picks, Parts& taken) {
        for (size_t i = 0; i < picks.size() && !stopped(); ++i) {
            Parts parts;
            for (const Want& w : picks[i].wants) parts.emplace_back(w, nullptr);
            parallel_for(parts.size(), [&](size_t k) { parts[k].second = read_part(dat, parts[k].first); }, {}, stop);
            if (stopped()) return i;
            const bool good = std::all_of(parts.begin(), parts.end(), [](const auto& p) { return p.second->loaded; });
            if (!good && picks.size() > 1) continue;
            taken = std::move(parts);
            return i;
        }
        return picks.size();
    };
    const auto paint = [&](size_t at) {
        Head head = *change.looks[at].head;
        head.look.cancel = stop;
        return paint_head(head);
    };
    // The slots side by side, and the first look's skin beside its models: nearly always the look that is taken.
    std::vector<std::function<void()>> jobs;
    std::map<int, std::pair<size_t, Parts>> slots;
    for (const auto& [slot, tries] : change.slots) {
        auto& found = slots[slot];
        jobs.emplace_back([&first, &tries = tries, &found] { found.first = first(tries, found.second); });
    }
    if (change.outfits) {
        auto& found = slots[(int)Slot::Outfit];
        jobs.emplace_back([&] { found.first = first(*change.outfits, found.second); });
    }
    std::pair<size_t, Parts> look;
    std::optional<Bare> bare;
    if (!change.looks.empty()) {
        jobs.emplace_back([&] { look.first = first(change.looks, look.second); });
        jobs.emplace_back([&] { bare = paint(0); });
    }
    parallel_for(jobs.size(), [&](size_t i) { jobs[i](); }, {}, stop);
    const auto keep = [&](Parts& parts) {
        out->parts.insert(out->parts.end(), std::make_move_iterator(parts.begin()), std::make_move_iterator(parts.end()));
    };
    for (auto& [slot, found] : slots) {
        out->first[slot] = found.first;
        keep(found.second);
    }
    if (!change.looks.empty()) {
        out->look = look.first;
        keep(look.second);
        if (look.first > 0 && look.first < change.looks.size() && !stopped()) bare = paint(look.first);
        if (look.first < change.looks.size()) out->bare = std::move(bare);
    }
    return out;
}

std::vector<Slot> Editor::touched(const Change& change) {
    std::vector<Slot> out;
    for (const auto& [slot, tries] : change.slots) out.push_back((Slot)slot);
    if (change.outfits) out.push_back(Slot::Outfit);
    if (!change.looks.empty()) out.insert(out.end(), {Slot::Face, Slot::Hair});
    return out;
}

void Editor::begin_change(std::shared_ptr<const Change> change, std::shared_ptr<Stock> parts) {
    if (change->only_dyes) change = dyes_now(*change);
    going_ = std::make_unique<Going>();
    Going& g = *going_;
    g.back = std::make_shared<Change>();
    if (change->set) swap_sets(*change->set);
    if (change->to && change->to->infusion != infusion_) set_infusion(change->to->infusion, change->to->effects);   // what goes on takes it along
    if (change->to && change->to->emblem != emblem_) set_emblem(change->to->emblem, change->to->emblem_picture);
    if (!change->looks.empty()) {
        g.steps.emplace_back(Going::What::Look, 0);
        for (const auto& [slot, h] : change->looks.front().parts) g.steps.emplace_back(Going::What::Part, slot);
        for (const int slot : skin_coloured())
            if (slot >= kOutfit ? !change->outfits : !change->slots.count(slot)) g.steps.emplace_back(Going::What::Again, slot);
    }
    for (const auto& [slot, tries] : change->slots) {
        std::vector<Try>& back = g.back->slots[slot];
        if (pieces_.count(slot) && !change->set) back.push_back(to_put_back(slot));   // another set's is not wanted back
        g.steps.emplace_back(Going::What::Slot, slot);
    }
    if (change->outfits) {
        g.back->outfits.emplace();
        if (OutfitTry now = outfit_now(); !now.set.empty()) g.back->outfits->push_back(std::move(now));
        g.steps.emplace_back(Going::What::Outfit, (int)Slot::Outfit);
    }
    g.change = std::move(change);
    stock_ = std::move(parts);
    // As for a build: no atlas for each part, and no skin painted for each part of the head.
    atlas_later_ = rebuilding_ = true;
}

// Whether what @p slot holds draws, with every texture it names.
bool Editor::whole(int slot) const {
    int draws = 0, missing = 0;
    for (const bv::PartInfo& p : bv::equipped_parts()) {
        if (p.slot == slot) draws += p.draws;
        if (p.slot == slot || p.slot == overlap_of(slot)) missing += p.missingTextures;
    }
    return draws > 0 && !missing;
}

bool Editor::put_try(int slot, const Try& pick, std::string& error) {
    const Held& h = pick.held;
    if (h.request) requests_[slot] = *h.request;
    else requests_.erase(slot);
    if (h.dyes) piece_dyes_[slot] = *h.dyes;
    else piece_dyes_.erase(slot);
    if (slot == (int)Slot::Back) dyed_back_ = h.dyed_back;
    if (h.hidden) hidden_.insert(slot);
    else hidden_.erase(slot);
    if (!equip_model(slot, h.model, error, h.token)) return false;
    equip_overlap(slot);
    notes_[slot] = h.note;
    if (h.candidates.empty()) candidates_.erase(slot);
    else candidates_[slot] = h.candidates;
    return true;
}

bool Editor::put_outfit(const OutfitTry& pick, std::string& error) {
    if (!wear_garments(pick.id, pick.set, error)) return false;
    const int s = (int)Slot::Outfit;
    if (pick.hidden) hidden_.insert(s);
    else hidden_.erase(s);
    if (pick.request) requests_[s] = *pick.request;
    else requests_.erase(s);
    candidates_.erase(s);
    notes_[s] = pick.note;
    return true;
}

// Its colours and its skin, before the parts of the head go on.
void Editor::put_look(const LookTry& look, std::optional<Bare> bare) {
    look_options_ = look.shared ? look.shared : std::make_shared<const castlemist::ripper::AssemblyOptions>(look.options);
    look_ = look_of(look.options);
    slider_values_ = look.sliders;
    skin_ = look.tone;
    std::map<int, uint32_t> models = bare_ ? bare_->models : std::map<int, uint32_t>{};
    for (const auto& [slot, h] : look.parts) {
        models.erase(slot);
        const bool listed = (slot != (int)Slot::Face && slot != (int)Slot::Hair) || look.head->models.count(slot);
        if (h.model && listed) models[slot] = h.model;
    }
    bare_ = std::move(bare);
    bare_->models = std::move(models);
    if (races_[(size_t)race_].rfind("Sylvari", 0) == 0)
        bv::set_character_uniform("sylglow", castlemist::ripper::shader_glow(look.options));
}

bool Editor::change_next(std::string& error) {
    if (!going_) return false;
    CM_EDITOR_VIEW;
    using What = Going::What;
    Going& g = *going_;
    const auto say = [&](const std::string& what, const std::string& why) {
        if (error.empty()) error = what + ": " + (why.empty() ? std::string("nothing loaded") : why);
    };
    if (live() && g.next < g.steps.size()) {
        const auto [what, slot] = g.steps[g.next];
        // The first pick that goes on and is whole; the last one, or the only one, as it is.
        const auto put = [&](size_t count, const auto& on, const auto& good, const auto& back) {
            if (!g.started) {
                const auto it = stock_ ? stock_->first.find(slot) : std::map<int, size_t>::iterator{};
                g.pick = stock_ && it != stock_->first.end() ? it->second : 0;
                passed_over_ += (int)g.pick;
                g.started = true;
            }
            std::string why;
            if (g.pick < count && on(g.pick, why) && (g.pick + 1 == count || good(g.pick))) return true;
            if (g.pick < count) ++passed_over_;
            if (++g.pick < count) return false;   // the next one, on the next turn
            say(ch::slot_label((Slot)slot), why);
            back();
            return true;
        };
        bool done = true;
        if (what == What::Look) {
            const size_t at = stock_ ? stock_->look : 0;
            passed_over_ += (int)at;
            if (stock_ && at < g.change->looks.size() && stock_->bare) {
                g.look = at;
                put_look(g.change->looks[at], std::move(stock_->bare));
            } else {
                say("The look", "it could not be painted");
                std::erase_if(g.steps, [](const auto& s) { return s.first == What::Part || s.first == What::Again; });
            }
        } else if (what == What::Part) {
            const Held& h = g.change->looks[g.look].parts.at(slot);
            const auto take_away = [&] {
                if (pieces_.erase(slot)) bv::unequip(slot);
            };
            if (slot == kBeard || !h.model) take_away();   // a painted beard puts nothing on
            if (h.request) requests_[slot] = *h.request;
            else requests_.erase(slot);
            if (h.candidates.empty()) candidates_.erase(slot);
            else candidates_[slot] = h.candidates;
            if (h.note.empty()) notes_.erase(slot);
            else notes_[slot] = h.note;
            std::string why;
            if (h.model && !equip_model(slot, h.model, why, h.token)) say("The look", why);
        } else if (what == What::Again) {
            std::string why;
            if (const auto it = pieces_.find(slot); it != pieces_.end()) {
                if (equip_model(slot, it->second->model, why, it->second->token)) equip_overlap(slot);
                else say("The look", why);
            }
        } else if (what == What::Slot) {
            const std::vector<Try>& tries = g.change->slots.at(slot);
            const auto empty = [&] {
                take_off(slot);
                requests_.erase(slot), candidates_.erase(slot), notes_.erase(slot);
                if (slot == (int)Slot::Back) dyed_back_ = 0;
            };
            if (tries.empty()) empty();
            else
                done = put(
                    tries.size(), [&](size_t i, std::string& why) { return put_try(slot, tries[i], why); },
                    [&](size_t) { return whole(slot); },
                    [&] {
                        const std::vector<Try>& back = g.back->slots.at(slot);
                        std::string why;
                        if (back.empty()) empty();
                        else put_try(slot, back.front(), why);
                    });
        } else {
            const std::vector<OutfitTry>& tries = *g.change->outfits;
            const auto empty = [&] {
                for (int s = 0; s < ch::kSlotCount; ++s) take_off(kOutfit + s);
                outfit_id_ = 0;
                hidden_.erase(slot);
                notes_.erase(slot), requests_.erase(slot);
            };
            if (tries.empty()) empty();
            else
                done = put(
                    tries.size(), [&](size_t i, std::string& why) { return put_outfit(tries[i], why); },
                    [&](size_t i) {
                        return std::all_of(tries[i].set.begin(), tries[i].set.end(), [&](const Garment& p) {
                            return pieces_.count(kOutfit + (int)p.slot) && whole(kOutfit + (int)p.slot);
                        });
                    },
                    [&] {
                        std::string why;
                        if (g.back->outfits->empty()) empty();
                        else put_outfit(g.back->outfits->front(), why);
                    });
        }
        if (done) ++g.next, g.started = false;
        return true;
    }
    if (g.change->to && infuse_next(error)) return true;
    const std::unique_ptr<Going> done = std::move(going_);
    stock_.reset();
    rebuilding_ = false;
    if (live()) {
        if (done->change->to) put_rest(*done->change->to);
        if (done->change->to || !done->change->looks.empty()) {
            atlas_later_ = false;   // what has a texture of its own is tinted again too
            shape_body();
        }
        refresh_atlases();
    } else {
        say("The character", "it is gone from the view");
    }
    atlas_later_ = false;
    refresh_hidden();
    return false;
}

// ---- the character as a state -------------------------------------------------------------

namespace {
/// The parts of a head: what a look brings.
constexpr int kHead[] = {(int)Slot::Face, (int)Slot::Hair, kEars, kBeard};
bool is_head(int slot) { return std::find(std::begin(kHead), std::end(kHead), slot) != std::end(kHead); }

bool same_dyes(const std::vector<castlemist::character::ManifestDye>& a, const std::vector<castlemist::character::ManifestDye>& b) {
    const auto all = [](const castlemist::character::ManifestDye& d) {
        return std::tie(d.slot, d.color_id, d.color_name, d.material, d.rgb, d.known, d.shift);
    };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](const auto& x, const auto& y) { return all(x) == all(y); });
}
bool same_dyes(const std::optional<std::vector<castlemist::character::ManifestDye>>& a,
               const std::optional<std::vector<castlemist::character::ManifestDye>>& b) {
    return a.has_value() == b.has_value() && (!a || same_dyes(*a, *b));
}

/// "Chest armor", as the tip of Undo names it.
std::string thing_in(int slot) {
    switch ((Slot)slot) {
        case Slot::Head: return "Head armor";
        case Slot::Shoulders: return "Shoulder armor";
        case Slot::Chest: return "Chest armor";
        case Slot::Legs: return "Leg armor";
        case Slot::Back: return "Back item";
        default: return ch::slot_label((Slot)slot);
    }
}
std::string lower_first(std::string s) {
    if (!s.empty()) s[0] = (char)std::tolower((unsigned char)s[0]);
    return s;
}
} // namespace

std::shared_ptr<const Editor::State> Editor::state() const {
    auto s = std::make_shared<State>();
    s->race = race_;
    s->look = look_options_;
    s->sliders = slider_values_;
    s->skin = skin_;
    s->colors = colors_;
    for (const auto& [slot, piece] : pieces_)
        if (slot < ch::kSlotCount || is_head(slot)) s->held[slot] = held(slot);
    s->outfit = outfit_id_;
    s->garments = garments_now();
    if (!s->garments.empty()) s->outfit_held = held((int)Slot::Outfit);
    s->helm = outfit_helm_;
    s->hidden = hidden_;
    s->hidden_by_hand = hidden_by_hand_;
    s->shown_by_hand = shown_by_hand_;
    s->infusion = infusion_;
    s->effects = effects_;
    s->emblem = emblem_;
    s->emblem_picture = emblem_picture_;
    s->bounds = bounds_;
    s->bag = *bag_;
    return s;
}

// The same model in the same dyes, and a weapon or a back item worn the same way.
bool Editor::same_piece(int slot, const Held* a, const Held* b) {
    if (!a || !b) return !a == !b;
    if (a->model != b->model || a->token != b->token || !same_dyes(a->dyes, b->dyes)) return false;
    return slot >= ch::kSlotCount || !ch::is_socket_slot((Slot)slot) || a->request.value_or(SlotRequest{}) == b->request.value_or(SlotRequest{});
}

bool Editor::same_garments(const State& a, const State& b, bool dyes) {
    return a.outfit == b.outfit && std::equal(a.garments.begin(), a.garments.end(), b.garments.begin(), b.garments.end(), [&](const Garment& x, const Garment& y) {
               return x.slot == y.slot && x.model == y.model && x.token == y.token && (!dyes || same_dyes(x.dyes, y.dyes));
           });
}

const Editor::Held* Editor::held_in(const State& s, int slot) {
    const auto it = s.held.find(slot);
    return it == s.held.end() ? nullptr : &it->second;
}

// What @p set holds, in the hands or not.
std::map<int, Editor::Held> Editor::weapons_in(const State& s, int set) {
    if (set != s.bag.set) return s.bag.away[(size_t)set];
    std::map<int, Held> out;
    for (const Slot slot : kHands)
        if (const Held* h = held_in(s, (int)slot)) out[(int)slot] = *h;
    return out;
}

bool Editor::same_weapons(const State& a, const State& b, int set) {
    const std::map<int, Held> x = weapons_in(a, set), y = weapons_in(b, set);
    return std::equal(x.begin(), x.end(), y.begin(), y.end(), [](const auto& p, const auto& q) {
        return p.first == q.first && p.second.hidden == q.second.hidden && same_piece(p.first, &p.second, &q.second);
    });
}

Editor::State Editor::with_set(const State& state, int set) {
    State s = state;
    if (set == s.bag.set) return s;
    const std::map<int, Held> now = weapons_in(state, set);
    s.bag.away[(size_t)s.bag.set] = weapons_in(state, s.bag.set);
    s.bag.away[(size_t)set].clear();
    s.bag.set = set;
    for (const Slot slot : kHands) {
        s.held.erase((int)slot);
        s.hidden.erase((int)slot);
    }
    for (const auto& [slot, h] : now) {
        s.held[slot] = h;
        if (h.hidden) s.hidden.insert(slot);
    }
    return s;
}

int Editor::set_to_show(const State& from, const State& to) {
    if (!same_weapons(from, to, from.bag.set)) return from.bag.set;
    for (int set = 0; set < kWeaponSets; ++set)
        if (!same_weapons(from, to, set)) return set;
    return from.bag.set;
}

bool Editor::same(const State& a, const State& b, bool to_the_letter) {
    if (a.bag.set != b.bag.set) return same(a, with_set(b, a.bag.set), to_the_letter);   // which one is in the hands says nothing
    if (a.race != b.race || a.look != b.look || a.sliders != b.sliders || a.skin != b.skin || a.colors != b.colors || a.helm != b.helm ||
        a.hidden != b.hidden || a.hidden_by_hand != b.hidden_by_hand || a.shown_by_hand != b.shown_by_hand || a.infusion != b.infusion ||
        a.emblem != b.emblem || a.held.size() != b.held.size() || !same_garments(a, b, true))
        return false;
    const auto letter = [](const Held& x, const Held& y) {
        return x.request.value_or(SlotRequest{}) == y.request.value_or(SlotRequest{}) && x.note == y.note && x.candidates == y.candidates &&
               x.dyed_back == y.dyed_back;
    };
    for (const auto& [slot, h] : a.held) {
        const Held* other = held_in(b, slot);
        if (!same_piece(slot, &h, other) || (to_the_letter && !letter(h, *other))) return false;
    }
    for (int set = 0; set < kWeaponSets; ++set)
        if (!same_weapons(a, b, set)) return false;
    return !to_the_letter || (letter(a.outfit_held, b.outfit_held) && a.bounds == b.bounds);
}

std::string Editor::what_changed(const State& a, const State& b) const {
    if (a.race != b.race) return "Change to " + race_label(races_[(size_t)b.race]);
    if (const int set = set_to_show(b, a); a.bag.set != set || b.bag.set != set) return what_changed(with_set(a, set), with_set(b, set));
    std::vector<std::string> what;
    bool dyes = false;
    if (a.look != b.look) what.push_back("Look");
    for (int slot = 0; slot < ch::kSlotCount; ++slot) {
        const Held *x = held_in(a, slot), *y = held_in(b, slot);
        if (same_piece(slot, x, y) || (is_head(slot) && a.look != b.look)) continue;
        const bool other = !x || !y || x->model != y->model || x->token != y->token || same_dyes(x->dyes, y->dyes);
        if (other) what.push_back(thing_in(slot));
        else dyes = true;
    }
    if (!same_garments(a, b, false)) what.push_back("Outfit");
    else dyes = dyes || !same_garments(a, b, true);
    if (dyes) what.push_back("Dyes");
    if (a.infusion != b.infusion) what.push_back("Infusion");
    if (a.emblem != b.emblem) what.push_back("Guild emblem");
    if (a.sliders != b.sliders && a.look == b.look) {
        std::set<std::string> moved;
        for (const auto* one : {&a.sliders, &b.sliders})
            for (const auto& [name, value] : *one)
                if (const auto &p = a.sliders, &q = b.sliders; !p.count(name) || !q.count(name) || p.at(name) != q.at(name)) moved.insert(name);
        const castlemist::face::Slider* s = moved.size() == 1 && sliders_ ? sliders_->find(*moved.begin()) : nullptr;
        what.push_back(s ? s->group + ": " + s->label : "Face sliders");
    }
    if (a.skin != b.skin && a.look == b.look) what.push_back("Skin tone");
    for (int slot = 0; slot < ch::kSlotCount; ++slot) {
        const auto x = a.colors.find(slot), y = b.colors.find(slot);
        if ((x != a.colors.end()) != (y != b.colors.end()) || (x != a.colors.end() && x->second != y->second))
            what.push_back("Color of the " + lower_first(thing_in(slot)));
    }
    if (what.empty()) {   // these come along with the ones above
        for (int slot = 0; slot < ch::kSlotCount; ++slot)
            if (a.hidden.count(slot) != b.hidden.count(slot)) what.push_back((b.hidden.count(slot) ? "Hide the " : "Show the ") + lower_first(thing_in(slot)));
        if (a.helm != b.helm) what.push_back(b.helm ? "Show the outfit's headgear" : "Hide the outfit's headgear");
        if (a.hidden_by_hand != b.hidden_by_hand || a.shown_by_hand != b.shown_by_hand) what.push_back("Meshes");
    }
    return what.empty() ? "Change" : what.size() == 1 ? what[0] : what[0] + " and " + std::to_string(what.size() - 1) + " more";
}

std::shared_ptr<const Editor::Change> Editor::plan_state(std::shared_ptr<const State> to) const {
    if (!live() || !to || to->race != race_ || !to->look) return nullptr;
    const std::shared_ptr<const State> now = state();
    // The set in the hands stays there, unless the change is in another one.
    const int set = set_to_show(*now, *to);
    to = std::make_shared<const State>(with_set(*to, set));
    const auto same = [&](int slot) { return same_piece(slot, held_in(*now, slot), held_in(*to, slot)); };
    auto out = std::make_shared<Change>();
    if (now->look != to->look || !std::all_of(std::begin(kHead), std::end(kHead), same)) {
        std::map<int, uint32_t> models;
        for (const int slot : kHead) models[slot] = held_in(*to, slot) ? held_in(*to, slot)->model : 0u;
        LookTry t = look_try(*to->look, std::move(models));
        for (auto& [slot, h] : t.parts) h = held_in(*to, slot) ? *held_in(*to, slot) : Held{};
        t.sliders = to->sliders;
        t.tone = to->skin;
        t.shared = to->look;
        out->looks.push_back(std::move(t));
    }
    Dress as = dress();
    as.look = look_of(*to->look);
    as.dyes.clear();
    as.skins.clear();
    for (const auto& [slot, h] : to->held) {
        if (h.dyes) as.dyes[slot] = *h.dyes;
        if (h.request && h.request->skin) as.skins[slot] = h.request->skin;
    }
    for (int slot = 0; slot < ch::kSlotCount; ++slot) {
        if (is_head(slot) || same(slot)) continue;
        std::vector<Try>& tries = out->slots[slot];   // none: the slot is emptied
        if (const Held* h = held_in(*to, slot)) {
            Wanted wants;
            want_piece(wants, as, slot, h->model, h->token);
            tries.push_back({*h, std::move(wants.parts)});
        }
    }
    if (!same_garments(*now, *to, true)) {
        out->outfits.emplace();
        if (!to->garments.empty()) {
            OutfitTry t;
            t.id = to->outfit;
            t.hidden = to->hidden.count((int)Slot::Outfit) != 0;
            t.set = to->garments;
            t.request = to->outfit_held.request;
            t.note = to->outfit_held.note;
            Wanted wants;
            want_garments(wants, as, t.set);
            t.wants = std::move(wants.parts);
            out->outfits->push_back(std::move(t));
        }
    }
    out->to = std::move(to);
    if (set != now->bag.set) out->set = set;
    return out;
}

// ---- weapon sets ---------------------------------------------------------------------------

int Editor::weapon_set() const { return bag_->set; }

bool Editor::weapon_set_filled(int set) const {
    if (set < 0 || set >= kWeaponSets) return false;
    if (set != bag_->set) return !bag_->away[(size_t)set].empty();
    return std::any_of(std::begin(kHands), std::end(kHands), [&](Slot s) { return equipped(s) != 0; });
}

const SlotRequest* Editor::weapon_request(int set, Slot slot) const {
    if (set < 0 || set >= kWeaponSets) return nullptr;
    if (set == bag_->set) return equipped(slot) ? request(slot) : nullptr;
    const std::map<int, Held>& away = bag_->away[(size_t)set];
    const auto it = away.find((int)slot);
    return it == away.end() || !it->second.request ? nullptr : &*it->second.request;
}

std::shared_ptr<const Editor::Change> Editor::plan_weapon_set(int set) const {
    if (!live() || set < 0 || set >= kWeaponSets || set == bag_->set) return nullptr;
    auto out = std::make_shared<Change>();
    out->set = set;
    const std::map<int, Held>& away = bag_->away[(size_t)set];
    for (const Slot slot : kHands) {
        const auto it = away.find((int)slot);
        if (it == away.end() && !pieces_.count((int)slot)) continue;
        std::vector<Try>& tries = out->slots[(int)slot];   // none: the hand is empty
        if (it == away.end()) continue;
        Wanted wants;
        want_piece(wants, dress(), (int)slot, it->second.model, it->second.token);
        tries.push_back({it->second, std::move(wants.parts)});
    }
    return out;
}

// What the hands hold goes to its own place. What @p set has is in the change that brings it.
void Editor::swap_sets(int set) {
    std::map<int, Held>& now = bag_->away[(size_t)bag_->set];
    now.clear();
    for (const Slot slot : kHands)
        if (pieces_.count((int)slot)) now[(int)slot] = held((int)slot);
    bag_->away[(size_t)set].clear();
    bag_->set = set;
}

// A weapon of a set that is not in the hands: only its numbers, until it is.
void Editor::bag_piece(int set, Slot slot, const castlemist::character::ManifestPiece& p, std::vector<std::string>& notes) {
    Held h;
    SlotRequest rq;
    if (rest_ && rest_->plan->extras)
        if (const auto it = rest_->plan->extras->put_by.find({set, slot}); it != rest_->plan->extras->put_by.end()) rq = it->second;
    if (p.version) rq.version = p.version;
    const auto asks = [&](SourceKind kind, std::string text) {
        const Resolution r = resolve_source(slot, kind, text, lookups(race_));
        if (!r.ok()) return false;
        rq.kind = kind;
        rq.text = std::move(text);
        rq.skin = r.appearance;   // as apply() writes it
        h.model = r.models.front();
        h.note = r.note;
        h.candidates = r.models;
        return true;
    };
    const uint32_t file = p.file_ids.empty() ? 0 : p.file_ids.front();
    if (!(p.skin_id && asks(SourceKind::Skin, std::to_string(p.skin_id))) && !(file && asks(SourceKind::ModelFile, std::to_string(file)))) {
        notes.push_back(p.slot + ": no model");
        return;
    }
    // A skin can have more models than one.
    if (file && std::find(h.candidates.begin(), h.candidates.end(), file) != h.candidates.end()) h.model = file;
    h.request = std::move(rq);
    h.dyes.emplace();
    h.hidden = rest_ && rest_->plan->outfit.hidden.count(p.slot) != 0;
    bag_->away[(size_t)set][(int)slot] = std::move(h);
}

std::vector<Slot> Editor::make_room(Slot slot) {
    std::vector<Slot> off;
    if (std::find(std::begin(kHands), std::end(kHands), slot) == std::end(kHands) || !equipped(slot)) return off;
    const auto take = [&](Slot s) {
        if (!equipped(s)) return;
        remove(s);
        requests_.erase((int)s), candidates_.erase((int)s), notes_.erase((int)s);
        off.push_back(s);
    };
    const SlotRequest* asked = equipped(Slot::MainHand) ? request(Slot::MainHand) : nullptr;
    const auto facts = castlemist::cmap::weapon_facts(asked ? skin_named(*asked) : 0, equipped(Slot::MainHand));
    const bool both = facts && castlemist::armor::two_handed(*facts);
    if (slot != Slot::MainHand) {
        take(slot == Slot::Shield ? Slot::OffHand : Slot::Shield);
        if (both) take(Slot::MainHand);
    } else if (both) {
        take(Slot::OffHand);
        take(Slot::Shield);
    }
    return off;
}

bool Editor::reads(const Change& change) {
    return !change.looks.empty() || (change.outfits && !change.outfits->empty()) ||
           std::any_of(change.slots.begin(), change.slots.end(), [](const auto& s) { return !s.second.empty(); });
}

bool Editor::needs_build(const State& to) const { return to.race != race_; }

std::shared_ptr<const Editor::Plan> Editor::plan_bare(const State& to, std::string& error) {
    const std::shared_ptr<const Plan> race = plan(to.race, error);
    if (!race || !to.look) return nullptr;
    auto p = std::make_shared<Plan>(*race);
    p->shared_look = to.look;
    p->look = *to.look;
    p->weapon_set = to.bag.set;
    // The face and the hair worn, by their place in the race's lists: painted once, not again by plan_state().
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)p->comp_race];
    const auto choose = [&](Slot slot, const std::vector<uint64_t>& list, int& into) {
        const Held* h = held_in(to, (int)slot);
        const auto is = [&](size_t i) {
            const auto it = i < list.size() ? r.file_data.find(list[i]) : r.file_data.end();
            return h && it != r.file_data.end() && it->second.mesh_base == h->model;
        };
        if (is((size_t)into)) return;
        for (size_t i = 0; i < list.size(); ++i)
            if (is(i)) return void(into = (int)i);
    };
    choose(Slot::Face, r.faces, p->look.face);
    if (p->look.face != to.look->face) p->look.face_variant = 0;   // it was the other face's
    choose(Slot::Hair, r.hair_styles, p->look.hair);
    p->parts = {};
    want_plan(*p);
    return p;
}

// What of a state is no piece, and what the window says of the pieces.
void Editor::put_rest(const State& to) {
    slider_values_ = to.sliders;
    skin_ = to.skin;
    colors_ = to.colors;
    outfit_helm_ = to.helm;
    *bag_ = to.bag;
    hidden_ = to.hidden;
    hidden_by_hand_ = to.hidden_by_hand;
    shown_by_hand_ = to.shown_by_hand;
    const auto say = [&](int slot, const Held& h) {
        if (h.request) requests_[slot] = *h.request;
        else requests_.erase(slot);
        if (h.note.empty()) notes_.erase(slot);
        else notes_[slot] = h.note;
        if (h.candidates.empty()) candidates_.erase(slot);
        else candidates_[slot] = h.candidates;
    };
    for (int slot = 0; slot < ch::kSlotCount; ++slot) {
        const Held* h = held_in(to, slot);
        const auto on = pieces_.find(slot);
        if (slot == (int)Slot::Outfit) say(slot, to.outfit_held);
        else if (!h && on == pieces_.end()) say(slot, {});
        else if (h && on != pieces_.end() && on->second->model == h->model) {
            say(slot, *h);
            if (slot == (int)Slot::Back) dyed_back_ = h->dyed_back;
        }
    }
    if (to.bounds[3] > 0.0f && to.bounds != bounds_) {
        bounds_ = to.bounds;
        bv::set_character_bounds(bounds_.data(), bounds_[3]);
    }
}

} // namespace castlemist::ui::char_editor
