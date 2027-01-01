#include "castlemist/armor/npc_look.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

#include "castlemist/armor/wardrobe_look.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/look.h"

namespace castlemist::armor {
namespace {

using character::CharacterManifest;
using character::DyeShift;
using character::ManifestDye;
using character::ManifestPiece;
using character::WornOutfit;
using composite::CompositeFileData;

using Bytes = std::array<int, 5>;
// A shift as a look stores it (npc::candidate_color_shift, the other way).
Bytes bytes_of(const DyeShift& s) {
    const auto n = [](float v) { return static_cast<int>(std::lround(v)); };
    return {n(s.brightness + 128.0f), n(s.contrast * 128.0f), n(s.hue * 256.0f / 360.0f) & 255, n(s.saturation * 128.0f), n(s.lightness * 128.0f)};
}

const composite::CompositeRace* race_of(const CharacterManifest& m, const DressSource& source) {
    return source.comp ? source.comp->race(m.race + m.gender) : nullptr;
}

// The race's piece for a token, null when it has no model of it.
const CompositeFileData* piece_of(const composite::CompositeRace* race, uint64_t token, const DressSource& source) {
    const CompositeFileData* fd = race && token ? source.comp->piece(*race, token) : nullptr;
    return fd && (fd->mesh_base || fd->mesh_overlap) ? fd : nullptr;
}

int material_of(const CompositeFileData& fd, int channel) { return static_cast<int>((fd.dye_flags >> (2 * channel)) & 3u); }

// The dyes of a piece on the race that wears it now. Channels it has no mask for go.
std::vector<ManifestDye> dyes_on(const std::vector<ManifestDye>& dyes, const CompositeFileData* was, const CompositeFileData& now,
                                 const PieceIndex& index, const DressSource& source) {
    std::vector<ManifestDye> out;
    for (const ManifestDye& d : dyes) {
        if (d.slot < 0 || d.slot > 3 || !now.mask_dye[static_cast<size_t>(d.slot)]) continue;
        const uint32_t id = d.color_id ? d.color_id : d.shift ? same_dye(*d.shift, material_of(was ? *was : now, d.slot), index) : 0;
        std::optional<ManifestDye> named = id && source.dye ? source.dye(id, d.slot, material_of(now, d.slot)) : std::nullopt;
        out.push_back(named ? std::move(*named) : d);
    }
    return out;
}

std::string skin_name(uint32_t skin, const DressSource& source) {
    const std::optional<DressSkin> s = skin && source.skin ? source.skin(skin) : std::nullopt;
    return s && !s->name.empty() ? s->name : skin ? "skin " + std::to_string(skin) : std::string();
}

std::string outfit_name(uint32_t id, const DressSource& source) {
    std::string name = source.outfit_name ? source.outfit_name(id) : std::string();
    return name.empty() ? "outfit " + std::to_string(id) : name;
}

// A player's skin with the same mesh: a piece only NPCs have is often one of those with another texture.
uint32_t skin_of_shape(const composite::CompositeRace& race, const CompositeFileData& fd, const ManifestPiece& piece, const PieceIndex& index,
                       const DressSource& source) {
    if (!fd.mesh_base) return 0;
    for (const CompositeFileData& other : race.file_data_entries) {
        if (other.mesh_base != fd.mesh_base || other.type != fd.type || other.token == fd.token) continue;
        ManifestPiece like = piece;
        like.skin_token = other.token;
        if (const uint32_t skin = player_skin(like, index, source)) return skin;
    }
    return 0;
}

// The outfit the NPC wears whole: all of its armor are pieces of it, and none but the headgear is missing.
uint32_t whole_outfit(const CharacterManifest& npc, const PieceIndex& index, const DressSource& source) {
    std::set<uint64_t> on;
    uint64_t coat = 0;
    for (const ManifestPiece& p : npc.pieces) {
        if (p.skin_type != "Armor") continue;
        on.insert(p.skin_token);
        if (p.slot == "Coat") coat = p.skin_token;
    }
    const auto with_coat = index.outfits.find(coat);
    if (!coat || with_coat == index.outfits.end() || !source.comp || !source.assets) return 0;
    for (const uint32_t id : with_coat->second) {
        const std::vector<ManifestPiece> pieces = character::outfit_pieces(id, *source.comp, npc.race + npc.gender, *source.assets, "");
        const auto worn = [&](const ManifestPiece& p) { return p.slot == "Helm" || on.count(p.skin_token) != 0; };
        const auto its = [&](uint64_t token) {
            const auto it = index.outfits.find(token);
            return it != index.outfits.end() && std::find(it->second.begin(), it->second.end(), id) != it->second.end();
        };
        if (!pieces.empty() && std::all_of(pieces.begin(), pieces.end(), worn) && std::all_of(on.begin(), on.end(), its)) return id;
    }
    return 0;
}

std::string list_of(const std::vector<std::string>& things) {
    std::string s;
    for (size_t i = 0; i < things.size(); ++i) s += (i ? ", " : "") + things[i];
    return s;
}

}  // namespace

PieceIndex piece_index() {
    PieceIndex out;
    const std::vector<uint32_t>& of_outfits = cmap::outfit_skins();
    const std::set<uint32_t> apart(of_outfits.begin(), of_outfits.end());
    for (const auto& [skin, facts] : cmap::skin_facts()) {
        if (facts.type != cmap::SkinFacts::kArmor || apart.count(skin)) continue;
        if (const uint64_t token = cmap::skin_token(skin)) out.skins[token].push_back(skin);
    }
    for (const auto& [outfit, skins] : cmap::outfits())
        for (const uint32_t skin : skins)
            if (const uint64_t token = cmap::skin_token(skin)) out.outfits[token].push_back(outfit);
    for (auto* list : {&out.skins, &out.outfits})
        for (auto& [token, ids] : *list) std::sort(ids.begin(), ids.end());
    if (const cmap::Palette* palette = ripper::dye_palette()) {
        out.dyed = palette->base;
        for (const cmap::PaletteColor& c : palette->colors) {
            if (!c.id || c.materials.empty()) continue;
            PieceIndex::Dye d;
            d.id = c.id;
            for (size_t m = 0; m < 4; ++m) d.shifts[m] = ripper::to_dye_shift(c.materials[std::min(m, c.materials.size() - 1)]);
            out.dyes.push_back(d);
        }
    }
    return out;
}

uint32_t player_skin(const ManifestPiece& piece, const PieceIndex& index, const DressSource& source) {
    const auto it = piece.skin_token ? index.skins.find(piece.skin_token) : index.skins.end();
    if (it == index.skins.end()) return 0;
    for (const uint32_t skin : it->second)
        if (const std::optional<DressSkin> s = source.skin ? source.skin(skin) : std::nullopt; s && fits_slot(piece.slot, s->facts)) return skin;
    return 0;
}

uint32_t same_dye(const DyeShift& shift, int material, const PieceIndex& index) {
    const Bytes want = bytes_of(shift);
    for (const PieceIndex::Dye& d : index.dyes)
        if (bytes_of(d.shifts[static_cast<size_t>(material & 3)]) == want) return d.id;
    return 0;
}

uint32_t nearest_dye(const DyeShift& shift, int material, const PieceIndex& index) {
    if (const uint32_t same = same_dye(shift, material, index)) return same;
    // As seen on a dark and on a light place of the cloth.
    std::array<uint8_t, 3> light = index.dyed;
    for (uint8_t& v : light) v = static_cast<uint8_t>(std::min(255, v + 64));
    const auto seen = [&](const DyeShift& s) {
        const ripper::ColorMatrix m = ripper::dye_matrix(s);
        return std::array{ripper::apply_dye(m, index.dyed), ripper::apply_dye(m, light)};
    };
    const auto want = seen(shift);
    uint32_t best = 0;
    int least = 0;
    for (const PieceIndex::Dye& d : index.dyes) {
        const auto has = seen(d.shifts[static_cast<size_t>(material & 3)]);
        int off = 0;
        for (size_t i = 0; i < want.size(); ++i)
            for (size_t c = 0; c < 3; ++c) off += (want[i][c] - has[i][c]) * (want[i][c] - has[i][c]);
        if (!best || off < least) best = d.id, least = off;
    }
    return best;
}

std::string NpcLookWorn::words() const {
    std::string s;
    const auto add = [&](const std::string& t) { s += (s.empty() ? "" : " ") + t; };
    for (const std::string& t : left_out) add(t);
    if (!npc_only.empty()) add("Only NPCs have: " + list_of(npc_only) + ".");
    if (!of_outfits.empty()) add("Players have these only in an outfit: " + list_of(of_outfits) + ".");
    return s;
}

NpcLookWorn wear_npc_look(const CharacterManifest& npc, const CharacterManifest& body, const PieceIndex& index, const DressSource& source) {
    CharacterManifest clothes = npc;
    WornOutfit outfit;
    if (const uint32_t id = whole_outfit(npc, index, source)) {
        outfit.id = id;
        outfit.helm = false;
        std::erase_if(clothes.pieces, [&](const ManifestPiece& p) {
            if (p.skin_type != "Armor") return false;
            // Its headgear can be a crown, which a look has in the slot of the breather.
            const std::string slot = p.slot == "HelmAquatic" ? "Helm" : p.slot;
            outfit.helm = outfit.helm || slot == "Helm";
            outfit.dyes[slot] = p.dyes;
            return true;
        });
    }
    return wear_on_race(clothes, outfit, {}, body, index, source);
}

NpcLookWorn wear_on_race(const CharacterManifest& worn, const WornOutfit& outfit, const std::vector<ManifestPiece>& kept,
                         const CharacterManifest& body, const PieceIndex& index, const DressSource& source) {
    NpcLookWorn out;
    out.manifest = body;
    out.manifest.pieces.clear();
    out.manifest.look.clear();
    out.manifest.look_slots.clear();
    const composite::CompositeRace* from = race_of(worn, source);
    const composite::CompositeRace* to = race_of(body, source);
    if (!to) return out;
    const std::string who = body.race + " " + body.gender;
    std::vector<std::string> players, npcs;   // not made for it

    std::vector<ManifestPiece> pieces = worn.pieces;
    for (const ManifestPiece& p : kept)
        if (std::none_of(pieces.begin(), pieces.end(), [&](const ManifestPiece& q) { return q.slot == p.slot; })) pieces.push_back(p);
    for (ManifestPiece& p : pieces) {
        if (p.skin_type != "Armor") {   // weapons and back items are the same on every race
            out.manifest.pieces.push_back(std::move(p));
            continue;
        }
        if (p.slot == "HelmAquatic") {
            out.left_out.push_back("Head: there are two head pieces, and only one goes on.");
            continue;
        }
        if (!p.skin_id) p.skin_id = player_skin(p, index, source);
        const auto of = index.outfits.find(p.skin_token);
        const std::string in = p.skin_id || of == index.outfits.end() ? std::string() : outfit_name(of->second.front(), source);
        const CompositeFileData* fd = piece_of(to, p.skin_token, source);
        if (!fd) {
            const std::string name = p.skin_id ? skin_name(p.skin_id, source) : in;
            if (name.empty()) npcs.push_back(wardrobe_word(p.slot));
            else players.push_back(wardrobe_word(p.slot) + " (" + name + ")");
            out.kept.push_back(std::move(p));
            continue;
        }
        p.dyes = dyes_on(p.dyes, piece_of(from, p.skin_token, source), *fd, index, source);
        p.file_ids = {fd->mesh_base ? fd->mesh_base : fd->mesh_overlap};
        p.status = character::PieceStatus::Ok;
        if (p.skin_id) {
            p.skin_name = skin_name(p.skin_id, source);
        } else if (!in.empty()) {
            out.of_outfits.push_back(wardrobe_word(p.slot) + " (" + in + ")");
        } else {
            const uint32_t like = skin_of_shape(*to, *fd, p, index, source);
            out.npc_only.push_back(wardrobe_word(p.slot) + (like ? " (same shape as " + skin_name(like, source) + ")" : std::string()));
        }
        out.manifest.pieces.push_back(std::move(p));
    }
    if (outfit.id && source.comp && source.assets) {
        const std::vector<ManifestPiece> made = character::outfit_pieces(outfit.id, *source.comp, body.race + body.gender, *source.assets, "");
        if (made.empty()) {
            out.left_out.push_back("Outfit: " + outfit_name(outfit.id, source) + " is not made for " + who + ".");
        } else {
            out.outfit = outfit;
            for (auto& [slot, dyes] : out.outfit.dyes)
                for (const ManifestPiece& p : made)
                    if (p.slot == slot)
                        if (const CompositeFileData* fd = piece_of(to, p.skin_token, source))
                            dyes = dyes_on(dyes, piece_of(from, p.skin_token, source), *fd, index, source);
        }
    }
    if (!players.empty()) out.left_out.push_back("Not made for " + who + ": " + list_of(players) + ".");
    if (!npcs.empty()) out.left_out.push_back("Only NPCs have these, and not for " + who + ": " + list_of(npcs) + ".");
    return out;
}

bool name_dyes(CharacterManifest& worn, WornOutfit& outfit, const PieceIndex& index, const DressSource& source) {
    bool any = false;
    const composite::CompositeRace* race = race_of(worn, source);
    const auto name = [&](std::vector<ManifestDye>& dyes, uint64_t token) {
        const CompositeFileData* fd = piece_of(race, token, source);
        for (ManifestDye& d : dyes) {
            if (d.color_id || !d.shift || !fd || d.slot < 0 || d.slot > 3 || !fd->mask_dye[static_cast<size_t>(d.slot)]) continue;
            const int material = material_of(*fd, d.slot);
            any = any || !same_dye(*d.shift, material, index);
            d.color_id = nearest_dye(*d.shift, material, index);
        }
    };
    for (ManifestPiece& p : worn.pieces) name(p.dyes, p.skin_token);
    if (outfit.id && source.comp && source.assets)
        for (const ManifestPiece& p : character::outfit_pieces(outfit.id, *source.comp, worn.race + worn.gender, *source.assets, ""))
            if (const auto it = outfit.dyes.find(p.slot); it != outfit.dyes.end()) name(it->second, p.skin_token);
    return any;
}

}  // namespace castlemist::armor
