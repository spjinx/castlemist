#include "castlemist/armor/dress.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "castlemist/ripper/armor_preview.h"

namespace castlemist::armor {
namespace {

using character::CharacterManifest;
using character::DressChange;
using character::DressLook;
using character::ManifestDye;
using character::ManifestPiece;
using cmap::SkinFacts;

size_t slot_index(std::string_view slot) {
    size_t i = 0;
    while (i < kDressSlots.size() && slot != kDressSlots[i].key) ++i;
    return i;
}

bool is_weapon(std::string_view slot) { return slot.starts_with("Weapon"); }

int material_index(const std::string& material) {
    for (int m = 0; m < 4; ++m)
        if (material == ripper::kDyeMaterials[m]) return m;
    return 0;
}

// Dye @p color on channel @p channel, its shift for @p material; none when the dye is not known.
std::optional<ManifestDye> dye_on(uint32_t color, int channel, int material) {
    std::array<ripper::DyeChoice, 4> choice{};
    choice[static_cast<size_t>(channel)] = {color, material};
    ManifestDye d = ripper::preview_dyes(choice)[static_cast<size_t>(channel)];
    if (d.color_id != color) return std::nullopt;
    d.known = true;
    return d;
}

const composite::CompositeFileData* race_piece(const DressSource& source, const CharacterManifest& m, uint64_t token) {
    const composite::CompositeRace* race = source.comp ? source.comp->race(m.race + m.gender) : nullptr;
    const composite::CompositeFileData* fd = race && token ? source.comp->piece(*race, token) : nullptr;
    return fd && (fd->mesh_base || fd->mesh_overlap) ? fd : nullptr;
}

// The dyes a skin wears by itself, one per channel that takes a dye.
std::vector<ManifestDye> own_dyes(const DressSource& source, const CharacterManifest& m, uint32_t id, const DressSkin& skin) {
    std::vector<ManifestDye> out;
    if (skin.facts.type == SkinFacts::kBack) return source.assets ? source.assets->back_dyes(id) : out;
    const composite::CompositeFileData* fd = skin.facts.type == SkinFacts::kArmor ? race_piece(source, m, skin.token) : nullptr;
    for (int c = 0; fd && source.dye && c < 4; ++c) {
        if (!fd->offers_dye(static_cast<size_t>(c))) continue;
        const int material = static_cast<int>((fd->dye_flags >> (2 * c)) & 3u);
        const uint32_t color = skin.default_dyes[static_cast<size_t>(c)];
        std::optional<ManifestDye> d = source.dye(color ? color : ripper::kDyeRemover, c, material);
        if (!d) d = source.dye(ripper::kDyeRemover, c, material);
        if (d) out.push_back(std::move(*d));
    }
    return out;
}

void put_dyes(std::vector<ManifestDye>& dyes, const std::array<uint32_t, 4>& picked, const std::vector<ManifestDye>& own,
              const DressSource& source, const std::string& label, std::vector<std::string>& notes) {
    for (int c = 0; c < 4; ++c) {
        const uint32_t color = picked[static_cast<size_t>(c)];
        if (color == character::kDyeAsWorn) continue;
        const auto on = [c](const ManifestDye& d) { return d.slot == c; };
        const auto have = std::find_if(dyes.begin(), dyes.end(), on);
        const auto mine = std::find_if(own.begin(), own.end(), on);
        if (have == dyes.end() && mine == own.end()) continue;   // this piece has no such channel
        std::optional<ManifestDye> d;
        if (color == character::kDyeOwnColor) {
            if (mine != own.end()) d = *mine;
        } else if (source.dye) {
            d = source.dye(color, c, material_index(mine != own.end() ? mine->material : have->material));
            if (!d) notes.push_back(label + ": dye " + std::to_string(color) + " is not in this Gw2.dat.");
        }
        if (!d) continue;
        if (have != dyes.end()) *have = std::move(*d);
        else dyes.insert(std::find_if(dyes.begin(), dyes.end(), [c](const ManifestDye& e) { return e.slot > c; }), std::move(*d));
    }
}

const char* weight_class(uint8_t weight) {
    static const char* const kNames[] = {"Clothing", "Light", "Medium", "Heavy"};
    return weight < std::size(kNames) ? kNames[weight] : "";
}

uint32_t skin_in(const DressLook& look, const CharacterManifest& worn, const std::string& slot) {
    if (const DressChange c = look.change(slot); c.skin) return *c.skin;
    const ManifestPiece* p = worn_piece(worn, slot);
    return p ? p->skin_id : 0;
}

// The other slot of a weapon set, and which of the two is the main hand; "" for the rest.
std::string other_hand(std::string_view slot) {
    if (slot == "WeaponA1") return "WeaponA2";
    if (slot == "WeaponA2") return "WeaponA1";
    if (slot == "WeaponB1") return "WeaponB2";
    if (slot == "WeaponB2") return "WeaponB1";
    return {};
}

// Whether two skins of one weapon set need more than two hands. 0: that hand is empty.
bool hands_clash(const std::string& slot, uint32_t here, uint32_t there, const DressSource& source) {
    if (!here || !there || !source.skin) return false;
    const std::optional<DressSkin> held = source.skin(slot.back() == '1' ? here : there);
    return held && two_handed(held->facts);
}

// After @p slot changed: a two-handed weapon leaves no room for the other hand's.
void settle_hands(DressLook& look, const CharacterManifest& worn, const std::string& slot, const DressSource& source) {
    const std::string other = other_hand(slot);
    if (other.empty() || !hands_clash(slot, skin_in(look, worn, slot), skin_in(look, worn, other), source)) return;
    DressChange c = look.change(other);
    const ManifestPiece* p = worn_piece(worn, other);
    if (p) c.skin = 0;
    else c.skin.reset();
    look.set(other, c);
}

}  // namespace

const char* dress_label(std::string_view slot) {
    const size_t i = slot_index(slot);
    return i < kDressSlots.size() ? kDressSlots[i].label : "";
}

bool two_handed(const SkinFacts& f) {
    if (f.type != SkinFacts::kWeapon) return false;
    for (uint8_t p : {1, 2, 3, 6, 10, 12, 17, 18, 19, 20, 21})   // SkinFacts::part
        if (f.part == p) return true;
    return false;
}

bool fits_slot(std::string_view slot, const SkinFacts& f) {
    if (slot == "Backpack") return f.type == SkinFacts::kBack;
    if (is_weapon(slot)) {
        if (f.type != SkinFacts::kWeapon) return false;
        if (slot.starts_with("WeaponAquatic")) return f.part >= 19 && f.part <= 21;
        const bool either = f.part == 0 || f.part == 4 || f.part == 5 || f.part == 7 || f.part == 8;
        if (slot.back() == '2') return either || (f.part >= 13 && f.part <= 16);
        return either || f.part == 11 || (two_handed(f) && f.part != 20 && f.part != 21);
    }
    if (f.type != SkinFacts::kArmor) return false;
    static constexpr const char* kParts[] = {"Coat", "Leggings", "Gloves", "Helm", "HelmAquatic", "Boots", "Shoulders"};
    return f.part < std::size(kParts) && slot == kParts[f.part];
}

DressSource dress_source(const composite::Composite* comp, std::function<std::string(uint32_t, uint32_t)> name) {
    static const character::CmapAssetLookup kAssets;
    DressSource s;
    s.comp = comp;
    s.dye = dye_on;
    s.assets = &kAssets;
    s.skin = [name](uint32_t id) -> std::optional<DressSkin> {
        const auto it = cmap::skin_facts().find(id);
        if (it == cmap::skin_facts().end()) return std::nullopt;
        DressSkin d;
        d.facts = it->second;
        d.token = cmap::skin_token(id);
        d.files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, id);
        if (const cmap::ArmorSkinFacts* a = cmap::armor_skin(id)) d.default_dyes = a->default_dyes;
        if (name) d.name = name(cmap::CONTENT_TYPE_SKIN, id);
        return d;
    };
    if (name) s.outfit_name = [name](uint32_t id) { return name(cmap::CONTENT_TYPE_OUTFIT, id); };
    return s;
}

const ManifestPiece* worn_piece(const CharacterManifest& worn, std::string_view slot) {
    for (const ManifestPiece& p : worn.pieces)
        if (p.slot == slot) return p.skin_id ? &p : nullptr;
    return nullptr;
}

void pick_skin(DressLook& look, const CharacterManifest& worn, std::string_view slot, uint32_t skin, const DressSource& source) {
    const std::string key(slot);
    if (slot_index(slot) == kDressSlots.size()) return;
    const ManifestPiece* p = worn_piece(worn, slot);
    DressChange c = look.change(key);
    if (skin == (p ? p->skin_id : 0)) c.skin.reset();
    else c.skin = skin;
    if (!skin) c.dyes = {};
    look.set(key, c);
    settle_hands(look, worn, key, source);
}

void pick_dye(DressLook& look, const CharacterManifest& worn, std::string_view slot, int channel, uint32_t color) {
    if (slot_index(slot) == kDressSlots.size() || channel < 0 || channel > 3) return;
    const std::string key(slot);
    DressChange c = look.change(key);
    const ManifestPiece* p = worn_piece(worn, slot);
    if (!c.skin && p)
        for (const ManifestDye& d : p->dyes)
            if (d.slot == channel && d.color_id == color) color = character::kDyeAsWorn;
    if (c.skin && color == character::kDyeOwnColor) color = character::kDyeAsWorn;   // another skin has its own anyway
    c.dyes[static_cast<size_t>(channel)] = color;
    look.set(key, c);
}

void reset_slot(DressLook& look, const CharacterManifest& worn, std::string_view slot, const DressSource& source) {
    const std::string key(slot);
    const uint32_t before = skin_in(look, worn, key);
    look.set(key, {});
    if (slot == kOutfitSlot) look.outfit_helm = true;
    // The other hand goes back too when this slot had emptied it, or it now has no room for the
    // worn weapon here.
    if (const std::string other = other_hand(slot); !other.empty()) {
        const ManifestPiece* mine = worn_piece(worn, key);
        const ManifestPiece* theirs = worn_piece(worn, other);
        const uint32_t here = mine ? mine->skin_id : 0, there = theirs ? theirs->skin_id : 0, now = skin_in(look, worn, other);
        const bool emptied = !now && hands_clash(key, before, there, source);
        if ((emptied || hands_clash(key, here, now, source)) && !hands_clash(key, here, there, source)) look.set(other, {});
    }
    settle_hands(look, worn, key, source);
}

Dressed dress(const CharacterManifest& worn, const DressLook& look, const DressSource& source, const std::string& name) {
    Dressed out;
    out.manifest = worn;
    CharacterManifest& m = out.manifest;
    for (const DressSlot& s : kDressSlots) {
        const auto it = look.slots.find(s.key);
        if (it == look.slots.end() || std::string_view(s.key) == kOutfitSlot) continue;
        const DressChange& c = it->second;
        const std::string label = s.label;
        const auto at = std::find_if(m.pieces.begin(), m.pieces.end(), [&](const ManifestPiece& p) { return p.slot == s.key; });
        if (c.skin && *c.skin == 0) {
            if (at != m.pieces.end()) m.pieces.erase(at);
            m.look_slots.push_back(s.key);
            continue;
        }
        const uint32_t id = c.skin ? *c.skin : at != m.pieces.end() ? at->skin_id : 0;
        if (!id) continue;
        const std::optional<DressSkin> skin = source.skin ? source.skin(id) : std::nullopt;
        if (c.skin && (at == m.pieces.end() || at->skin_id != id)) {
            if (!skin || (!is_weapon(s.key) && skin->files.empty() && !skin->token)) {
                out.notes.push_back(label + ": skin " + std::to_string(id) + " is not in this Gw2.dat.");
                continue;
            }
            const bool armor = skin->facts.type == SkinFacts::kArmor;
            if (!fits_slot(s.key, skin->facts)) {
                out.notes.push_back(label + ": skin " + std::to_string(id) + " does not go there.");
                continue;
            }
            if (armor ? source.comp && !race_piece(source, m, skin->token) : skin->files.empty()) {
                out.notes.push_back(label + ": skin " + std::to_string(id) +
                                    (armor ? " is not made for " + m.race + " " + m.gender + "." : " has no model."));
                continue;
            }
            ManifestPiece p;
            p.slot = s.key;
            p.skin_id = id;
            p.skin_name = skin->name;
            p.weight_class = armor ? weight_class(skin->facts.weight) : "";
            p.skin_type = armor ? "Armor" : is_weapon(s.key) ? "Weapon" : "Back";
            p.skin_token = skin->token;
            p.file_ids = skin->files;
            p.status = character::PieceStatus::Ok;
            p.dyes = own_dyes(source, m, id, *skin);
            put_dyes(p.dyes, c.dyes, p.dyes, source, label, out.notes);
            if (at != m.pieces.end()) {
                *at = std::move(p);
            } else {
                const size_t mine = slot_index(s.key);
                m.pieces.insert(std::find_if(m.pieces.begin(), m.pieces.end(),
                                             [&](const ManifestPiece& q) {
                                                 const size_t i = slot_index(q.slot);
                                                 return i < kDressSlots.size() && i > mine;
                                             }),
                                std::move(p));
            }
        } else {
            put_dyes(at->dyes, c.dyes, skin ? own_dyes(source, m, id, *skin) : std::vector<ManifestDye>{}, source, label, out.notes);
        }
        m.look_slots.push_back(s.key);
    }
    out.under = m;
    if (const DressChange c = look.change(kOutfitSlot); c.skin && *c.skin && source.comp && source.assets) {
        const std::string outfit = source.outfit_name ? source.outfit_name(*c.skin) : std::string();
        out.outfit = character::outfit_pieces(*c.skin, *source.comp, worn.race + worn.gender, *source.assets, outfit);
        if (out.outfit.empty()) {
            out.notes.push_back("Outfit " + std::to_string(*c.skin) + " is not made for " + worn.race + " " + worn.gender + ".");
        } else {
            for (ManifestPiece& p : out.outfit) put_dyes(p.dyes, c.dyes, p.dyes, source, "Outfit", out.notes);
            character::wear_outfit(m, out.outfit, look.outfit_helm);
            m.look_slots.push_back(kOutfitSlot);
        }
    }
    if (look.infusion) {
        m.infusion = *look.infusion;
        m.infusion_name = m.infusion && source.infusion_name ? source.infusion_name(m.infusion) : std::string();
        m.look_slots.push_back(kInfusionSlot);
        out.under.infusion = m.infusion;
        out.under.infusion_name = m.infusion_name;
    }
    if (look.emblem) {
        out.under.emblem = m.emblem = *look.emblem;
        m.look_slots.push_back(kEmblemSlot);
    }
    std::sort(out.notes.begin(), out.notes.end());
    out.notes.erase(std::unique(out.notes.begin(), out.notes.end()), out.notes.end());
    if (!m.look_slots.empty()) m.look = name;
    return out;
}

}  // namespace castlemist::armor
