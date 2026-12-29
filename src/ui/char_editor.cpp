/// @file
/// @brief The Character Creation editor's controller (castlemist/ui/char_editor.h).

#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_wardrobe.h"

#include "detail/app_state.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <tuple>
#include <utility>

#include "castlemist/character/resolver.h"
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
#include "castlemist/ripper/look.h"
#include "castlemist/ripper/face_morphs.h"
#include "castlemist/ripper/physique.h"
#include "castlemist/ripper/shader_dye.h"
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

/// The piece an overlap mesh belongs to; any other slot as it is.
int piece_slot(int slot) {
    return slot >= kOutfitOverlap ? kOutfit + slot - kOutfitOverlap : slot >= kOverlap && slot < kOutfit ? slot - kOverlap : slot;
}

/// Weapons and back items stay as they are.
bool takes_infusion(int slot) { return slot >= ch::kSlotCount || !ch::is_socket_slot((Slot)slot); }

/// The editor's slot a surface slot stands for: an outfit's pieces are all the Outfit slot's.
int editor_slot(int slot) { return slot >= kOutfit ? (int)Slot::Outfit : piece_slot(slot); }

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
/// the two (hair and undergarments), or only where it is solid, as the Ripper's atlas does.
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
                if (mode != BlitMode::Over) {
                    std::copy(src, src + 4, dst);
                    continue;
                }
                const unsigned a = src[3];
                for (int c = 0; c < 3; ++c) dst[c] = (uint8_t)((src[c] * a + dst[c] * (255 - a) + 127) / 255);
                dst[3] = std::max(dst[3], src[3]);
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

    /// Whether it reads the same (`body` and `face` follow from the model).
    bool same(const Want& o) const {
        const auto shift = [](const castlemist::character::ManifestDye& d) {
            const castlemist::character::DyeShift s = d.shift.value_or(castlemist::character::DyeShift{});
            return std::make_tuple(d.slot, d.shift.has_value(), s.brightness, s.contrast, s.hue, s.saturation, s.lightness);
        };
        return slot == o.slot && model == o.model && piece.token == o.piece.token && piece.race == o.piece.race && skin == o.skin &&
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
    std::shared_ptr<const castlemist::composite::Composite> comp;
    int comp_race = 0;   // its place in comp
    Wanted parts;        // the race's own, then the worn ones
};

struct Editor::Groundwork {
    std::shared_ptr<bv::CharacterRig> rig;
    std::optional<Bare> bare;
    std::shared_ptr<Stock> parts;
    std::shared_ptr<ModelPreview> joints;   // the race's rig, its joints alone
    std::optional<castlemist::face::SliderSet> sliders;
    std::shared_ptr<const castlemist::infusion::Effects> infusion;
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
        // A layer painted over keeps the normals under it, as the Ripper's atlas does.
        if (p.normal && !p.over) {
            if (!normal) normal = blank_atlas(*p.normal, true);
            paint_rects(*p.normal, p.rects, *normal);
        }
        if (p.skin_layer) {
            ModelTextureCPU layer = *p.skin_layer;
            if (const std::optional<Rgb> t = tint_for(slot)) tint_rgba(layer.rgba, *t);
            paint_rects(layer, p.solid_rects, *diffuse, BlitMode::Cutout);
            paint_rects(layer, p.skin_rects, *diffuse, BlitMode::Over);
        }
    }
}

// Hands the composed atlas to every part on the surface that samples it.
void Editor::share_atlas(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal) {
    std::vector<int> slots;
    for (const auto& [slot, piece] : pieces_)
        if (piece->diffuse && !piece->rects.empty()) slots.push_back(slot);
    if (diffuse && !slots.empty()) bv::set_part_atlases(slots, diffuse, normal ? normal : &empty_atlas(true));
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

Editor::Editor(Gw2Dat& dat, bv::View* view) : dat_(dat), view_(view) {}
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
    castlemist::ripper::apply_first_colours(p->look, p->manifest.race, p->manifest.gender, !content_map_building());
    // The first hair style is the bald one ("baldieha"): show the first with hair.
    for (size_t i = 0; i < r.hair_styles.size(); ++i)
        if (token_name(r.hair_styles[i]).rfind("bald", 0) != 0) {
            p->look.hair = (int)i;
            break;
        }
    want_plan(*p);
    return p;
}

Editor::Look Editor::look_of(const castlemist::ripper::AssemblyOptions& look) {
    return {look.face, look.hair, look.ears, look.beard, look.skin_tint, look.hair_tint, look.hair_tint2};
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
        const std::optional<Slot> slot = slot_for_manifest(piece.slot);
        if (!slot) continue;
        castlemist::character::ManifestPiece dressed = piece;
        castlemist::character::add_back_dyes(dressed, castlemist::character::CmapAssetLookup{});
        as.dyes[(int)*slot] = dressed.dyes;
        Resolution r;
        if (piece.skin_id) r = resolve_source(*slot, SourceKind::Skin, std::to_string(piece.skin_id), lookups(p.race));
        if (!r.ok() && !piece.file_ids.empty()) r = {{piece.file_ids.front()}, 0, false, {}};
        if (r.ok()) want_piece(p.parts, as, (int)*slot, r.models.front(), skin_piece(*slot, r));
    }
    if (p.outfit.id) want_garments(p.parts, as, garments(p.race, p.outfit.id, 0));
}

std::shared_ptr<const Editor::Plan> Editor::plan(const castlemist::character::CharacterManifest& manifest,
                                                 const castlemist::ripper::AssemblyOptions& look, std::string& error,
                                                 castlemist::character::WornOutfit outfit) {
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
    p->look = look;
    want_plan(*p);
    return p;
}

std::shared_ptr<Editor::Groundwork> Editor::prepare(Gw2Dat& dat, const Plan& plan) {
    auto ground = std::make_shared<Groundwork>();
    try {
        ground->rig = bv::read_character_rig(dat, plan.rig_file, ground->error);
        if (ground->rig) {
            ground->bare = paint_bare(plan.dat_path, plan.manifest, plan.look);
            ground->parts = read(dat, plan.parts);
            const castlemist::composite::CompositeRace& r = plan.comp->races[(size_t)plan.comp_race];
            if (const std::shared_ptr<ModelPreview> rig = ::load_model_by_fileid(dat, r.skeleton_file, false)) {
                ground->joints = std::make_shared<ModelPreview>();
                ground->joints->joints = std::move(rig->joints);
            }
            for (const castlemist::face::SliderSet& s : *castlemist::ripper::face_slider_sets(dat))
                if (s.race == r.name) ground->sliders = s;
            if (plan.manifest.infusion) ground->infusion = read_infusion(dat, plan.manifest.infusion, r.name);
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

// The bare body (the first skin style: chest, feet, hands, legs) and ears as the base; the look's
// face and hair (the first ones without a look) in their slots; the underwear.
std::vector<std::pair<int, uint64_t>> Editor::race_parts(int race, const std::optional<Look>& look, bool beard) const {
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race]];
    std::vector<std::pair<int, uint64_t>> out;
    if (!r.skin_styles.empty())
        for (int k = 0; k < 4; ++k) out.emplace_back(kBase + k, r.skin_styles[0][(size_t)k]);
    // A look's own choice, the first when it is out of range.
    const auto chosen = [](const std::vector<uint64_t>& list, int i) {
        return list[i >= 0 && (size_t)i < list.size() ? (size_t)i : 0];
    };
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
    const bool outfit = parts.count(kOutfitCoat) != 0;
    std::vector<int> out;
    for (const auto& [slot, piece] : parts)
        if (piece && is_garment(slot) && (slot >= kOutfit) == outfit && !undergarments_.count(piece->model) &&
            (slot != kOutfitHelm || outfit_helm_))
            out.push_back(slot);
    return out;
}

// Whether the piece in slot @p by covers the bare part @p body (chest, feet, hands, legs): it is the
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
// (the piece has the skin that shows), or hair strands and a beard a helm hides (its hideFlags). The
// scalp stays, as in the Ripper: a helm can leave part of the head open.
bool Editor::covered(int draw) const {
    constexpr uint32_t kHideFlagBeard = 1u << 17, kHideFlagChest = 0x800;   // ripper/assemble.cpp
    const int slot = bv::draw_slot(draw);
    const Parts all = parts();
    if (is_garment(piece_slot(slot))) return !shows(all, slot);
    const std::vector<int> on = worn(all);
    if (slot >= kBase && slot < kBase + 4) {
        const int body = slot - kBase;
        if (std::any_of(on.begin(), on.end(), [&](int by) { return covers(by, *all.at(by), body); })) return true;
        // Underwear has its own skin; its hideFlags name the part it stands in for.
        for (const Slot s : {Slot::Chest, Slot::Legs}) {
            const auto under = all.find((int)s);
            if (under == all.end() || !undergarments_.count(under->second->model) || !shows(all, (int)s)) continue;
            if (hides(*under->second) & (kHideFlagChest << body)) return true;
        }
        return false;
    }
    if (slot != (int)Slot::Hair && slot != kBeard) return false;
    const uint32_t flag = slot == kBeard ? kHideFlagBeard : castlemist::ripper::kHideFlagHair;
    const auto piece = pieces_.find(slot);
    if (piece != pieces_.end() && slot != kBeard && piece->second->skin_materials.count(bv::draw_material(draw))) return false;
    return std::any_of(on.begin(), on.end(), [&](int by) {
        return (hides(*all.at(by)) & flag) && (slot != kBeard || shows(all, by));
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

void Editor::composed(castlemist::character::CharacterManifest& manifest, castlemist::ripper::AssemblyOptions& look) const {
    namespace c = castlemist::character;
    manifest = {};
    look = look_options_ ? *look_options_ : castlemist::ripper::AssemblyOptions{};
    look.weapons = castlemist::ripper::WeaponPlacement::Stowed;
    if (race_ < 0) return;
    manifest.name = race_label(races_[(size_t)race_]);
    std::tie(manifest.race, manifest.gender) = race_and_gender(races_[(size_t)race_]);
    manifest.infusion = infusion_;
    // The face and the hair the slots hold, by their place in the race's lists.
    const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)race_]];
    const auto index_of = [&](const std::vector<uint64_t>& list, Slot slot, int& into) {
        const uint64_t token = token_of(equipped(slot), (int)slot);
        const auto it = token ? std::find(list.begin(), list.end(), token) : list.end();
        if (it != list.end()) into = (int)(it - list.begin());
    };
    index_of(r.faces, Slot::Face, look.face);
    look.face_sliders = slider_values_;
    if (!slider_values_.empty()) look.face_as_made = false;
    index_of(r.hair_styles, Slot::Hair, look.hair);
    static const std::pair<Slot, const char*> kSlots[] = {
        {Slot::MainHand, "WeaponA1"}, {Slot::OffHand, "WeaponA2"}, {Slot::Shield, "WeaponA2"}, {Slot::Back, "Backpack"},
        {Slot::Head, "Helm"},         {Slot::Shoulders, "Shoulders"}, {Slot::Outfit, "Coat"}, {Slot::Chest, "Coat"},
        {Slot::Gloves, "Gloves"},     {Slot::Legs, "Leggings"},    {Slot::Boots, "Boots"}};
    const uint32_t outfit = equipped(Slot::Outfit);
    for (const auto& [slot, name] : kSlots) {
        const uint32_t model = equipped(slot);
        if (outfit && (is_garment((int)slot) || (slot == Slot::Outfit && outfit_id_))) continue;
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
            if (slot != Slot::Back && (rq == requests_.end() || rq->second.wield == (int)ch::Wield::Held))
                look.weapons = castlemist::ripper::WeaponPlacement::Hands;
        } else {
            p.skin_type = "Armor";
            const uint64_t token = pieces_.at(slot == Slot::Outfit ? kOutfitCoat : (int)slot)->token;
            p.skin_token = file_data(race_, token, model) ? token : token_of(model, (int)slot);
            if (!p.skin_token) continue;
        }
        if (const auto dyes = piece_dyes_.find((int)slot); dyes != piece_dyes_.end()) p.dyes = dyes->second;
        else if (p.skin_token) p.dyes = dyes_for(dress(), (int)slot, model);   // no dye chosen: the colours Game 1:1 shows
        manifest.pieces.push_back(std::move(p));
    }
    if (outfit && outfit_id_)
        c::wear_outfit(manifest, c::outfit_pieces(outfit_id_, *comp_, races_[(size_t)race_], c::CmapAssetLookup{}), outfit_helm_);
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
    const int type = look_options_ ? look_options_->physique : -1;
    const bool typed = type >= 0 && (size_t)type < r.body_bone_scales.size();
    std::optional<castlemist::ripper::FaceRig> face;
    // An NPC's face is as its model is until a slider is moved.
    if (sliders_ && !(look_options_ && look_options_->face_as_made && slider_values_.empty()))
        face = castlemist::ripper::make_face_rig(*sliders_, r, face_index());
    std::vector<bv::BoneShape> shape;
    if (joints_)
        for (castlemist::ripper::JointShape& j : castlemist::ripper::body_shape(
                 *joints_, typed ? &r.body_bone_scales[(size_t)type] : nullptr, face ? &*face : nullptr, slider_values_))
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
    if (it != as.dyes.end() && !as.underwear.count(model)) return it->second;
    return castlemist::ripper::default_preview_dyes();
}

Editor::Dress Editor::dress() const { return {race_, look_, piece_dyes_, undergarments_}; }

Editor::Want Editor::want(const Dress& as, int slot, uint32_t model, uint64_t token) const {
    Want w;
    w.slot = slot;
    w.model = model;
    if (token && as.race >= 0) w.piece = {races_[(size_t)as.race], token};
    w.dyes = dyes_for(as, slot, model);
    if (as.look && as.look->skin && is_skin_part(slot)) w.skin = castlemist::ripper::dye_matrix(*as.look->skin);
    // Not the overlap mesh: its piece paints the skin once.
    if (as.race >= 0 && (slot == (int)Slot::Hair || is_garment(slot) ||
                         (slot < kBase && slot != (int)Slot::Face && !ch::is_socket_slot((Slot)slot)))) {
        const castlemist::composite::CompositeRace& r = comp_->races[(size_t)race_index_[(size_t)as.race]];
        if (!r.skin_styles.empty())
            if (const auto chest = r.file_data.find(r.skin_styles[0][0]); chest != r.file_data.end()) w.body = chest->second.mesh_base;
        if (slot == (int)Slot::Hair) w.face = face_rects(as.race, model);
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

// What an outfit puts on the race, the coat first; or, without an outfit, one coat by its model file.
std::vector<Editor::Garment> Editor::garments(int race, uint32_t outfit, uint32_t coat) const {
    std::vector<Garment> out;
    if (race < 0 || !comp_) return out;
    if (outfit) {
        const castlemist::character::CmapAssetLookup assets;
        for (castlemist::character::ManifestPiece& p :
             castlemist::character::outfit_pieces(outfit, *comp_, races_[(size_t)race], assets))
            if (const std::optional<Slot> slot = slot_for_manifest(p.slot))
                out.push_back({*slot, p.file_ids.front(), p.skin_token, std::move(p.dyes)});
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
    auto out = std::make_shared<Wanted>();
    if (slot == Slot::Outfit) {
        want_garments(*out, as, garments(race_, r.outfit ? r.appearance : 0, r.models.front()));
        return out;
    }
    if (slot == Slot::Back && (r.appearance != dyed_back_ || !piece_dyes_.count((int)slot)))
        as.dyes[(int)slot] = castlemist::character::CmapAssetLookup{}.back_dyes(r.appearance);
    want_piece(*out, as, (int)slot, r.models.front(), skin_piece(slot, r));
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
    choose(Slot::Face, r.faces, head->look.face);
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
    return part;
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
    }
    item.atlasDiffuse = tinted ? &*tinted : shares ? &empty_atlas(false) : nullptr;
    item.atlasNormal = tinted_normal ? &*tinted_normal : shares ? &empty_atlas(true) : nullptr;
    item.atlasLater = shares;
    if (slot == (int)Slot::Back)   // dyed in its shader, where armor's dyes are in the atlas
        if (!w.dyes.empty()) item.uniforms = castlemist::ripper::manifest_dye_uniforms(w.dyes);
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

std::optional<Slot> slot_for_manifest(const std::string& m) {
    static const std::pair<const char*, Slot> kMap[] = {
        {"Helm", Slot::Head},       {"Shoulders", Slot::Shoulders}, {"Coat", Slot::Chest},
        {"Gloves", Slot::Gloves},   {"Leggings", Slot::Legs},       {"Boots", Slot::Boots},
        {"Backpack", Slot::Back},   {"WeaponA1", Slot::MainHand},   {"WeaponA2", Slot::OffHand}};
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
    const castlemist::ripper::AssemblyOptions& look = plan->look;
    race_ = plan->race;
    requests_.clear();
    candidates_.clear();
    notes_.clear();
    pieces_.clear();
    outfit_id_ = 0;
    hidden_by_hand_.clear();
    shown_by_hand_.clear();
    piece_dyes_.clear();
    dyed_back_ = 0;
    undergarments_ = underwear_of(race_);
    bare_ = std::move(ground.bare);
    to_infuse_.clear();
    effects_ = std::move(ground.infusion);
    infusion_ = effects_ ? plan->manifest.infusion : 0;
    if (plan->manifest.infusion && !infusion_) notes.push_back("the infusion");
    look_ = look_of(look);
    look_options_ = std::make_shared<const castlemist::ripper::AssemblyOptions>(look);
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
        notes.push_back("the beard, the skin pattern and the eye colour");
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
    rest_.reset();
    stock_.reset();
    rebuilding_ = false;
    if (live()) refresh_atlases();
    atlas_later_ = false;
    return false;
}

// A ripped character's piece in its slot, or a note why not.
void Editor::put_piece(const castlemist::character::ManifestPiece& p, std::vector<std::string>& notes) {
    const std::optional<Slot> slot = slot_for_manifest(p.slot);
    if (!slot || (p.skin_id == 0 && p.file_ids.empty())) return;
    std::string why;
    SlotRequest req;
    castlemist::character::ManifestPiece dressed = p;   // a back item with no dyes wears its own
    castlemist::character::add_back_dyes(dressed, castlemist::character::CmapAssetLookup{});
    piece_dyes_[(int)*slot] = dressed.dyes;
    if (*slot == Slot::Back) dyed_back_ = p.skin_id;
    if (p.skin_id) {
        req.kind = SourceKind::Skin;
        req.text = std::to_string(p.skin_id);
        if (apply(*slot, req, why)) return;
    }
    if (!p.file_ids.empty()) {
        std::string why2;
        req.kind = SourceKind::ModelFile;
        req.text = std::to_string(p.file_ids.front());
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
    opt.physique = -1;
    opt.face_morphs = opt.animations = opt.vrchat = opt.research = false;
    opt.game_materials = true;
    ModelPreview m;
    if (!castlemist::ripper::assemble_character_model(nothing_on, dat_path, m, opt).ok) return std::nullopt;
    fit_model_bounds(m);
    // The atlases the game's shaders of the body read (AssemblyOptions::game_materials).
    const ModelTextureCPU *d = nullptr, *n = nullptr;
    for (const ModelTextureCPU& t : m.textures) {
        if (t.fileId != 0 || t.width != kAtlasSide || t.height != kAtlasSide) continue;
        if (t.isNormal) n = n ? n : &t;
        else d = &t;   // the last one: the first is the exports', its seams sealed
    }
    if (!d || !n) return std::nullopt;
    return Bare{*d, *n, {}, {m.center[0], m.center[1], m.center[2]}, m.radius};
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
        const std::vector<Garment> set = garments(race_, r.outfit ? r.appearance : 0, r.models.front());
        if (set.empty()) error = "that is not a coat, which an outfit needs";
        if (set.empty() || !wear_garments(r.outfit ? r.appearance : 0, set, error)) return false;
        requests_[s] = request;
        candidates_.erase(s);   // stepping goes through the outfits
        notes_[s] = r.note;
        return true;
    }
    requests_[s] = request;
    const auto dyes_before = piece_dyes_;
    const uint32_t dyed_before = dyed_back_;
    if (slot == Slot::Back && (r.appearance != dyed_back_ || !piece_dyes_.count(s))) {
        dyed_back_ = r.appearance;
        piece_dyes_[s] = castlemist::character::CmapAssetLookup{}.back_dyes(r.appearance);
    }
    // The first candidate the surface takes: a skin's assets can include models that
    // do not belong in this slot (the surface refuses them and says why).
    std::string first_error;
    for (uint32_t m : r.models) {
        std::string why;
        if (equip_model(s, m, why, skin_piece(slot, r))) {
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
    if (slot == Slot::Outfit) {
        if (!wear_garments(model, garments(race_, model, 0), error)) return false;
        notes_[s] = "outfit " + std::to_string(model);
        return true;
    }
    std::vector<uint32_t> list = step_list(slot);
    if (!equip_model(s, model, error)) return false;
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
}

bool Editor::outfit_has_helm() const { return pieces_.count(kOutfitHelm) != 0; }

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
        if (is_garment(p.slot) && p.slot < kOutfit && equipped(Slot::Outfit)) s += " The outfit hides it.";
        return s;
    }
    return std::string(ch::slot_label(slot)) + " is empty. " + bv::last_status();
}

} // namespace castlemist::ui::char_editor
