#include "castlemist/armor/wardrobe_look.h"

#include <algorithm>
#include <utility>

namespace castlemist::armor {
namespace {

using character::CharacterManifest;
using character::DressChange;
using character::DressLook;
using character::ManifestDye;
using character::ManifestPiece;
using chat::LookLink;

constexpr size_t kSlots = kWardrobeSlots.size();
constexpr size_t kBreather = 0, kOutfit = 8, kSet1 = 11, kSet2 = 13;

// "Helm", as the link's own list names it, but small in a sentence.
std::string small_name(size_t at) {
    static constexpr const char* kNames[kSlots] = {"the breather", "back item", "chest", "boots", "gloves", "helm", "leggings",
        "shoulders", "outfit", "water weapon 1", "water weapon 2", "main hand", "off hand", "main hand", "off hand"};
    return kNames[at];
}

std::string list_of(const std::vector<std::string>& things) {
    std::string s;
    for (size_t i = 0; i < things.size(); ++i) s += (i == 0 ? "" : i + 1 == things.size() ? " and " : ", ") + things[i];
    return s;
}

DressChange change_of(const LookLink::Slot& slot) {
    DressChange c;
    c.skin = slot.skin;
    for (size_t k = 0; k < 4; ++k) c.dyes[k] = slot.dyes[k] <= LookLink::kNoDye ? character::kDyeAsWorn : slot.dyes[k];
    return c;
}

CharacterManifest bare(const CharacterManifest& body) {
    CharacterManifest m = body;
    m.pieces.clear();
    m.look.clear();
    m.look_slots.clear();
    return m;
}

int set_of(const LookLink& link) {
    return link.slots[kSet1].skin || link.slots[kSet1 + 1].skin || !(link.slots[kSet2].skin || link.slots[kSet2 + 1].skin) ? 1 : 2;
}

// "skin 809" -> its name, where it has one.
void put_name(std::string& note, const std::string& number, const std::string& name) {
    if (name.empty()) return;
    const size_t at = note.find(number + " ");
    if (at != std::string::npos) note.replace(at, number.size(), name);
}

using Dyes = std::array<uint32_t, 4>;
// The dye ids by channel. 0: the piece has no such channel, or the color has no number.
Dyes ids(const std::vector<ManifestDye>& dyes) {
    Dyes out{};
    for (const ManifestDye& d : dyes)
        if (d.slot >= 0 && d.slot < 4) out[static_cast<size_t>(d.slot)] = d.color_id;
    return out;
}
// The same over all pieces of an outfit: they share the four.
Dyes ids(const std::map<std::string, std::vector<ManifestDye>>& pieces) {
    Dyes out{};
    for (const auto& [slot, dyes] : pieces) {
        const Dyes of = ids(dyes);
        for (size_t k = 0; k < 4; ++k)
            if (!out[k]) out[k] = of[k];
    }
    return out;
}

std::map<std::string, std::vector<ManifestDye>> dyes_of(const std::vector<ManifestPiece>& outfit) {
    std::map<std::string, std::vector<ManifestDye>> out;
    for (const ManifestPiece& p : outfit) out[p.slot] = p.dyes;
    return out;
}

// What a link's slot gives on @p body; nullopt when it does not go on.
std::optional<Dyes> dyes_worn(size_t at, const std::string& key, const LookLink::Slot& slot, const CharacterManifest& body, const DressSource& source) {
    DressLook one;
    one.set(key, change_of(slot));
    const Dressed d = dress(bare(body), one, source);
    if (at == kOutfit) return d.outfit.empty() ? std::nullopt : std::optional(ids(dyes_of(d.outfit)));
    const ManifestPiece* p = worn_piece(d.manifest, key);
    return p ? std::optional(ids(p->dyes)) : std::nullopt;
}

}  // namespace

std::string wardrobe_word(std::string_view slot) {
    const auto at = std::find(kWardrobeSlots.begin(), kWardrobeSlots.end(), slot);
    return at == kWardrobeSlots.end() ? std::string() : small_name(static_cast<size_t>(at - kWardrobeSlots.begin()));
}

bool can_hide(std::string_view slot) { return slot != "Coat" && slot != "Leggings" && slot != "Boots"; }

std::string WardrobeLook::words() const {
    std::string s;
    const auto add = [&](const std::string& t) { s += (s.empty() ? "" : " ") + t; };
    for (const std::string& t : left_out) add(t);
    if (set == 2) add("Weapon set 1 is empty, so set 2 is in the hands.");
    if (!not_shown.empty()) add("In the link, but not shown here: " + list_of(not_shown) + ".");
    return s;
}

std::string WardrobeLook::hidden_words() const { return hidden.empty() ? std::string() : "Hidden: " + list_of(hidden) + "."; }

WardrobeLook wear_wardrobe_link(const LookLink& link, const CharacterManifest& body, const DressSource& source) {
    WardrobeLook out;
    out.manifest = bare(body);
    if (link.header != chat::kWardrobeLink || link.slots.size() != kSlots) return out;
    out.set = set_of(link);
    // The manifest's slot for one of the link's. Null: no place for it.
    const auto key_of = [](size_t at) -> const char* { return at == kBreather ? nullptr : kWardrobeSlots[at]; };
    DressLook clothes;
    for (size_t i = 0; i < kSlots; ++i)
        if (const char* key = link.slots[i].skin ? key_of(i) : nullptr) clothes.set(key, change_of(link.slots[i]));
    // The game keeps an off hand in the link beside a weapon that needs both hands.
    for (const size_t main : {kSet1, kSet2})
        if (const uint32_t held = link.slots[main].skin; held && link.slots[main + 1].skin && source.skin)
            if (const std::optional<DressSkin> skin = source.skin(held); skin && two_handed(skin->facts)) {
                clothes.set(kWardrobeSlots[main + 1], {});
                out.left_out.push_back(std::string("Off hand") + (main == kSet2 ? " of set 2" : "") + ": the weapon in the main hand needs both hands.");
            }
    Dressed dressed = dress(out.manifest, clothes, source);
    out.manifest = std::move(dressed.under);
    out.manifest.look.clear();
    out.manifest.look_slots.clear();
    for (std::string& note : dressed.notes) {
        for (size_t i = 0; i < kSlots; ++i) {
            const uint32_t id = link.slots[i].skin;
            if (!id) continue;
            if (i == kOutfit) put_name(note, "Outfit " + std::to_string(id), source.outfit_name ? source.outfit_name(id) : "");
            else if (const auto skin = source.skin ? source.skin(id) : std::nullopt) put_name(note, "skin " + std::to_string(id), skin->name);
        }
        out.left_out.push_back(std::move(note));
    }
    if (!dressed.outfit.empty()) {
        out.outfit.id = link.slots[kOutfit].skin;
        out.outfit.dyes = dyes_of(dressed.outfit);
    }
    // One bit for the helm: the armor's, or the outfit's own.
    out.outfit.helm = (link.shown >> 5 & 1) != 0;
    for (size_t i = 0; i < kSlots; ++i) {
        const char* key = key_of(i);
        if (!key || !link.slots[i].skin || (link.shown >> i & 1) || !can_hide(key)) continue;
        if (i == kOutfit ? !out.outfit.id : !worn_piece(out.manifest, key)) continue;
        out.outfit.hidden.insert(key);
        out.hidden.push_back(small_name(i));
    }
    // The helm's bit is clear with no helm in the link: it is the outfit's that is hidden.
    if (!out.outfit.helm && out.outfit.id && !out.outfit.hidden.count(kOutfitSlot) && !link.slots[5].skin && out.outfit.dyes.count("Helm"))
        out.hidden.push_back(small_name(5));
    if (link.slots[kBreather].skin) out.not_shown.push_back(small_name(kBreather));
    return out;
}

LookLink wardrobe_link_of(const CharacterManifest& worn, const character::WornOutfit& outfit, const LookLink* opened,
                          const DressSource& source, std::vector<std::string>* left_out) {
    LookLink out;
    if (opened && opened->header == chat::kWardrobeLink && opened->slots.size() == kSlots) {
        out = *opened;
    } else {
        out.slots.resize(kSlots);
        out.shown = (1u << kSlots) - 1;
    }
    const LookLink was = out;
    const auto say = [&](size_t at) {
        if (left_out) left_out->push_back(small_name(at));
    };
    const auto show = [&](size_t at, bool on) { out.shown = static_cast<uint16_t>(on ? out.shown | 1u << at : out.shown & ~(1u << at)); };
    const auto put = [&](size_t at, const std::string& key, uint32_t skin, const Dyes& now) {
        LookLink::Slot& s = out.slots[at];
        const std::optional<Dyes> before = was.slots[at].skin ? dyes_worn(at, key, was.slots[at], worn, source) : std::nullopt;
        if (!skin) {
            if (before) s = {};   // it went on, and somebody took it off
            return;
        }
        if (skin > 0xffff) {
            s = {};
            return say(at);
        }
        const bool dyed = chat::look_slots(chat::kWardrobeLink)[at].dyes;
        if (was.slots[at].skin == skin && (!dyed || (before && *before == now))) return;
        const bool same = was.slots[at].skin == skin;
        s.skin = static_cast<uint16_t>(skin);
        if (!same) s.dyes.fill(LookLink::kNoDye);
        if (!dyed) return;
        const std::optional<Dyes> own = dyes_worn(at, key, {s.skin, {1, 1, 1, 1}}, worn, source);
        for (size_t k = 0; k < 4; ++k) {
            if (same && before && (*before)[k] == now[k]) continue;
            const bool plain = !now[k] || now[k] > 0xffff || (own && (*own)[k] == now[k]);
            s.dyes[k] = plain ? LookLink::kNoDye : static_cast<uint16_t>(now[k]);
        }
    };
    for (size_t i = 0; i < kSlots; ++i) {
        if (i == kOutfit) {
            put(i, kOutfitSlot, outfit.id, ids(outfit.dyes));
            if (outfit.id) show(i, !outfit.hidden.count(kOutfitSlot));
            continue;
        }
        if (i == kBreather) continue;   // as it was
        const std::string key = kWardrobeSlots[i];
        const ManifestPiece* p = nullptr;
        for (const ManifestPiece& q : worn.pieces)
            if (q.slot == key) p = &q;
        if (p && !p->skin_id) {   // a model by its file
            out.slots[i] = {};
            say(i);
            continue;
        }
        // The off hand a two-handed weapon left no room for stays in the link.
        if (!p && (i == kSet1 + 1 || i == kSet2 + 1) && was.slots[i].skin && was.slots[i - 1].skin && source.skin)
            if (const ManifestPiece* main = worn_piece(worn, kWardrobeSlots[i - 1]); main && main->skin_id == was.slots[i - 1].skin)
                if (const auto skin = source.skin(main->skin_id); skin && two_handed(skin->facts)) continue;
        put(i, key, p ? p->skin_id : 0, p ? ids(p->dyes) : Dyes{});
        if (p) show(i, !outfit.hidden.count(key));
    }
    // One bit for both helms: the one that is seen says.
    if (outfit.id && !outfit.hidden.count(kOutfitSlot) && (outfit.dyes.empty() || outfit.dyes.count("Helm"))) show(5, outfit.helm);
    return out;
}

}  // namespace castlemist::armor
