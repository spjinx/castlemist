#include "castlemist/ui/char_closet.h"

#include <windows.h>

#include <algorithm>
#include <functional>
#include <sstream>
#include <utility>

#include "castlemist/armor/dress.h"
#include "castlemist/character/resolver.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ripper/look.h"
#include "castlemist/ui/char_wardrobe_link.h"
#include "detail/app_state.h"

namespace castlemist::ui::char_editor {
namespace {

using character::CharacterManifest;
using character::ClosetLook;
using character::ClosetPick;
using character::ClosetPiece;
using character::ClosetRgb;
using character::DyeShift;
using character::ManifestDye;
using character::ManifestPiece;

struct Place {
    const char* name;    // the closet's
    const char* label;   // for people
    Slot slot;
};
// In the order a comparison lists them.
constexpr Place kPlaces[] = {
    {"Outfit", "Outfit", Slot::Outfit},          {"Helm", "Head", Slot::Head},     {"Shoulders", "Shoulders", Slot::Shoulders},
    {"Coat", "Chest", Slot::Chest},              {"Gloves", "Gloves", Slot::Gloves}, {"Leggings", "Legs", Slot::Legs},
    {"Boots", "Boots", Slot::Boots},             {"Backpack", "Back", Slot::Back}, {"WeaponA1", "Main hand", Slot::MainHand},
    {"WeaponA2", "Off hand", Slot::OffHand},     {"Shield", "Shield", Slot::Shield}, {"Hair", "Hair", Slot::Hair},
    {"Face", "Face", Slot::Face}};

std::optional<Slot> slot_named(const std::string& name) {
    for (const Place& p : kPlaces)
        if (name == p.name) return p.slot;
    return std::nullopt;
}
std::string name_of(Slot slot) {
    for (const Place& p : kPlaces)
        if (slot == p.slot) return p.name;
    return {};
}
bool is_weapon(const std::string& slot) { return slot.starts_with("Weapon") || slot == "Shield"; }
// The weapons of @p set.
const std::vector<ClosetPiece>& weapons_of(const ClosetLook& l, int set) {
    static const std::vector<ClosetPiece> none;
    if (set == l.weapon_set) return l.pieces;   // with the armor
    const auto it = l.other_sets.find(set);
    return it == l.other_sets.end() ? none : it->second;
}
bool is_armor(const std::string& slot) { return !is_weapon(slot) && slot != "Backpack"; }

Rgb to_rgb(const ClosetRgb& c) { return {c[0], c[1], c[2]}; }
ClosetRgb to_rgb(const Rgb& c) { return {c.r, c.g, c.b}; }

std::string name_or(uint32_t type, uint32_t id, const char* what) {
    std::string name = content_name_copy(type, id).value_or(std::string());
    return name.empty() ? what + std::to_string(id) : name;
}
std::string piece_name(const ClosetPiece& p) { return p.skin ? name_or(cmap::CONTENT_TYPE_SKIN, p.skin, "Skin ") : "Model " + std::to_string(p.file); }
std::string outfit_name(uint32_t id) { return name_or(cmap::CONTENT_TYPE_OUTFIT, id, "Outfit "); }

ClosetPick pick_of(int index, const std::vector<uint64_t>& list) {
    return {index, index >= 0 && static_cast<size_t>(index) < list.size() ? list[static_cast<size_t>(index)] : 0};
}

// Its place in this archive; @p without when it is not there.
int place_of(const ClosetPick& p, const std::vector<uint64_t>& list, int without, const char* what, std::vector<std::string>& left_out) {
    if (p.index < 0) return p.index;
    if (p.token) {
        const auto it = std::find(list.begin(), list.end(), p.token);
        if (it != list.end()) return static_cast<int>(it - list.begin());
    } else if (static_cast<size_t>(p.index) < list.size()) {
        return p.index;
    }
    left_out.push_back(what);
    return without;
}
// An index into a list of @p size, or -1 for none.
int in_list(int index, size_t size) { return index >= 0 && static_cast<size_t>(index) < size ? index : -1; }

// The manifest's name for a slot of the closet, whose weapons are @p set's.
std::string key_of(const std::string& slot, int set) { return is_weapon(slot) ? weapon_key(set, *slot_named(slot)) : slot; }

ManifestPiece piece_of(const ClosetPiece& p, int set) {
    ManifestPiece m;
    m.slot = key_of(p.slot, set);
    m.skin_id = p.skin;
    m.skin_token = p.token;
    if (p.file) m.file_ids = {p.file};
    m.skin_type = is_weapon(p.slot) ? "Weapon" : p.slot == "Backpack" ? "Back" : "Armor";
    m.dyes = p.dyes;
    for (ManifestDye& d : m.dyes)
        if (d.color_id) d.color_name = ripper::color_name(d.color_id);
    m.status = character::PieceStatus::Ok;
    m.version = p.version;
    return m;
}

SlotRequest request_of(const ClosetPiece& p) {
    SlotRequest r;
    r.wield = p.wield;
    r.socket = p.socket;
    r.grip = p.grip;
    r.item_pose = p.item_pose;
    r.version = p.version;
    return r;
}

character::WornOutfit outfit_of(const ClosetLook& look) {
    character::WornOutfit w;
    w.id = look.outfit;
    w.helm = look.outfit_helm;
    w.dyes = look.outfit_dyes;
    if (look.outfit && look.outfit_hidden) w.hidden.insert("Outfit");
    for (const ClosetPiece& p : look.pieces)
        if (p.hidden) w.hidden.insert(key_of(p.slot, look.weapon_set));
    for (const auto& [set, pieces] : look.other_sets)
        for (const ClosetPiece& p : pieces)
            if (p.hidden) w.hidden.insert(key_of(p.slot, set));
    return w;
}

// The weapon sets that are not in the hands, and how all weapons are worn.
void bag_to(const ClosetLook& look, std::vector<ManifestPiece>& pieces, Extras& extras) {
    extras.weapon_set = look.weapon_set;
    extras.worn.clear();
    extras.put_by.clear();
    for (const ClosetPiece& p : look.pieces)
        if (!is_armor(p.slot)) extras.worn[*slot_named(p.slot)] = request_of(p);
    for (const auto& [set, all] : look.other_sets)
        for (const ClosetPiece& p : all) {
            pieces.push_back(piece_of(p, set));
            extras.put_by[{set, *slot_named(p.slot)}] = request_of(p);
        }
}

void body_to(const ClosetLook& look, const composite::Composite& comp, const composite::CompositeRace& race, ripper::AssemblyOptions& o, std::vector<std::string>& left_out) {
    const size_t before = left_out.size();
    o.face = place_of(look.face, race.faces, 0, "the face", left_out);
    if (left_out.size() == before) o.face_variant = look.face_variant;
    o.hair = place_of(look.hair, race.hair_styles, 0, "the hair", left_out);
    o.ears = place_of(look.ears, race.ears, 0, "the ears", left_out);
    o.beard = place_of(look.beard, race.beards, -1, "the beard", left_out);
    if (const int style = in_list(look.skin_style, race.skin_styles.size()); style >= 0) o.skin_style = style;   // else the usual one
    o.physique = in_list(look.physique, race.body_bone_scales.size());
    o.npc_build = in_list(look.npc_build, comp.bone_scales.size());
    o.pattern = in_list(look.pattern, race.skin_patterns.size());
    if (o.physique != look.physique || o.npc_build != look.npc_build) left_out.push_back("the body type");
    if (o.pattern != look.pattern) left_out.push_back("the skin pattern");
    o.skin_tint = look.skin_tint;
    o.hair_tint = look.hair_tint;
    o.hair_tint2 = look.hair_tint2;
    o.beard_tints = look.beard_tints;
    o.eye_tint = look.eye_tint;
    o.pattern_tint = look.pattern_tint;
    o.glow_rgb = look.glow;
    o.glow_swatch = look.glow_swatch;
    o.glow_intensity = look.glow_intensity;
    o.face_sliders = look.sliders;
    o.face_as_made = look.face_as_made;
    o.painted_skin = look.painted_skin;
    o.back_parts = {look.back_parts.begin(), look.back_parts.end()};
}

// The dye ids by channel, as armor::dress() takes them.
std::array<uint32_t, 4> dye_ids(const std::vector<ManifestDye>& dyes) {
    std::array<uint32_t, 4> out{};
    for (const ManifestDye& d : dyes)
        if (d.slot >= 0 && d.slot < 4) out[static_cast<size_t>(d.slot)] = d.color_id;
    return out;
}

bool same(const DyeShift& a, const DyeShift& b) {
    return a.brightness == b.brightness && a.contrast == b.contrast && a.hue == b.hue && a.saturation == b.saturation && a.lightness == b.lightness;
}
bool same(const std::optional<DyeShift>& a, const std::optional<DyeShift>& b) { return a.has_value() == b.has_value() && (!a || same(*a, *b)); }
bool same(const std::vector<ManifestDye>& a, const std::vector<ManifestDye>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const ManifestDye& x, const ManifestDye& y) {
        return x.slot == y.slot && x.color_id == y.color_id && (x.color_id || same(x.shift, y.shift));
    });
}

// "Abyss, Celestial".
std::string dye_names(const std::vector<ManifestDye>& dyes) {
    std::string s;
    for (const ManifestDye& d : dyes) {
        std::string name = d.color_id ? ripper::color_name(d.color_id) : "a color of its own";
        if (name.empty()) name = "Dye " + std::to_string(d.color_id);
        s += (s.empty() ? "" : ", ") + name;
    }
    return s.empty() ? "no dyes" : s;
}

} // namespace

ClosetLook closet_look_of(const CharacterManifest& manifest, const ripper::AssemblyOptions& o, const character::WornOutfit& outfit,
                          const composite::Composite& comp, int set) {
    ClosetLook l;
    l.weapon_set = set < 0 ? worn_weapon_set(manifest) : set;
    l.race = manifest.race;
    l.gender = manifest.gender;
    const std::vector<std::string>& slots = character::closet_piece_slots();
    for (const ManifestPiece& p : manifest.pieces) {
        const auto weapon = weapon_place(p.slot);
        const std::string slot = weapon ? name_of(weapon->second) : p.slot;
        if (std::find(slots.begin(), slots.end(), slot) == slots.end() || (!p.skin_id && p.file_ids.empty())) continue;
        std::vector<ClosetPiece>& into = weapon && weapon->first != l.weapon_set ? l.other_sets[weapon->first] : l.pieces;
        if (std::any_of(into.begin(), into.end(), [&](const ClosetPiece& q) { return q.slot == slot; })) continue;
        ClosetPiece c;
        c.slot = slot;
        c.skin = p.skin_id;
        c.file = p.file_ids.empty() ? 0 : p.file_ids.front();
        c.token = p.skin_token;
        c.dyes = p.dyes;
        c.hidden = outfit.hidden.count(p.slot) != 0;
        c.version = p.version;
        into.push_back(std::move(c));
    }
    l.outfit = outfit.id;
    if (l.outfit) {
        l.outfit_helm = outfit.helm;
        l.outfit_hidden = outfit.hidden.count("Outfit") != 0;
        for (const auto& [slot, dyes] : outfit.dyes)
            if (std::find(slots.begin(), slots.end(), slot) != slots.end()) l.outfit_dyes[slot] = dyes;
    }
    l.infusion = manifest.infusion;
    l.emblem = manifest.emblem;
    l.face = {o.face, 0};
    l.hair = {o.hair, 0};
    l.ears = {o.ears, 0};
    l.beard = {o.beard, 0};
    if (const composite::CompositeRace* race = comp.race(l.race_key())) {
        l.face = pick_of(o.face, race->faces);
        l.hair = pick_of(o.hair, race->hair_styles);
        l.ears = pick_of(o.ears, race->ears);
        l.beard = pick_of(o.beard, race->beards);
    }
    l.face_variant = o.face_variant;
    l.skin_style = o.skin_style;
    l.physique = o.physique;
    l.npc_build = o.npc_build;
    l.pattern = o.pattern;
    l.skin_tint = o.skin_tint;
    l.hair_tint = o.hair_tint;
    l.hair_tint2 = o.hair_tint2;
    l.eye_tint = o.eye_tint;
    l.pattern_tint = o.pattern_tint;
    l.beard_tints = o.beard_tints;
    l.glow = o.glow_rgb;
    l.glow_swatch = o.glow_swatch;
    l.glow_intensity = o.glow_intensity;
    for (const auto& [name, at] : o.face_sliders) l.sliders[name] = std::clamp(at, 0.0f, 1.0f);
    l.face_as_made = o.face_as_made;
    l.painted_skin = o.painted_skin;
    l.back_parts.assign(o.back_parts.begin(), o.back_parts.end());
    return l;
}

std::optional<ClosetLook> closet_look_on_show(const Editor& editor) {
    const auto comp = editor.composite_file();
    if (!editor.live() || editor.race() < 0 || !comp) return std::nullopt;
    CharacterManifest worn;
    ripper::AssemblyOptions options;
    character::WornOutfit outfit;
    editor.composed(worn, options, &outfit);
    if (wardrobe_links_ready()) find_skin_ids(editor, std::nullopt, armor::piece_index(), worn);
    ClosetLook l = closet_look_of(worn, options, outfit, *comp, editor.weapon_set());
    const Extras x = editor.extras();
    const auto as_asked = [](ClosetPiece& p, const SlotRequest& r) {
        p.wield = r.wield;
        p.socket = r.socket;
        p.grip = r.grip;
        p.item_pose = r.item_pose;
        p.version = r.version;
        // The game's data is still being read: what was asked for is the skin.
        if (const Pasted id = r.kind == SourceKind::Skin && !p.skin ? parse_pasted(r.text) : Pasted{};
            id.kind == Pasted::Kind::Number || id.kind == Pasted::Kind::SkinLink)
            p.skin = id.id;
    };
    for (ClosetPiece& p : l.pieces)
        if (const auto it = x.worn.find(slot_named(p.slot).value_or(Slot::Count)); it != x.worn.end()) as_asked(p, it->second);
    for (auto& [set, pieces] : l.other_sets)
        for (ClosetPiece& p : pieces)
            if (const auto it = x.put_by.find({set, *slot_named(p.slot)}); it != x.put_by.end()) as_asked(p, it->second);
    for (const auto& [slot, c] : x.colors) l.colors[name_of(slot)] = to_rgb(c);
    if (x.skin) l.skin_tone = to_rgb(*x.skin);
    for (const auto& [slot, model] : x.head) l.other_head[name_of(slot)] = model;
    for (const Slot s : x.gone) l.gone.push_back(name_of(s));
    l.hidden_meshes.assign(x.hidden.begin(), x.hidden.end());
    l.shown_meshes.assign(x.shown.begin(), x.shown.end());
    return l;
}

ClosetChange with_closet_look(const ClosetLook& look, const composite::Composite& comp) {
    ClosetChange out;
    const composite::CompositeRace* race = comp.race(look.race_key());
    if (!race) {
        out.error = "This race is not in your game files.";
        return out;
    }
    out.manifest.race = look.race;
    out.manifest.gender = look.gender;
    out.manifest.infusion = look.infusion;
    out.manifest.emblem = look.emblem;
    body_to(look, comp, *race, out.options, out.left_out);
    out.outfit = outfit_of(look);
    auto extras = std::make_shared<Extras>();
    for (const ClosetPiece& p : look.pieces) out.manifest.pieces.push_back(piece_of(p, look.weapon_set));
    bag_to(look, out.manifest.pieces, *extras);
    for (const auto& [slot, c] : look.colors) extras->colors[*slot_named(slot)] = to_rgb(c);
    if (look.skin_tone) extras->skin = to_rgb(*look.skin_tone);
    for (const auto& [slot, model] : look.other_head) extras->head[*slot_named(slot)] = model;
    for (const std::string& slot : look.gone) extras->gone.insert(*slot_named(slot));
    extras->hidden = {look.hidden_meshes.begin(), look.hidden_meshes.end()};
    extras->shown = {look.shown_meshes.begin(), look.shown_meshes.end()};
    out.extras = std::move(extras);
    return out;
}

ClosetChange with_closet_clothes(const Editor& editor, const ClosetLook& look) {
    ClosetChange out;
    const auto comp = editor.composite_file();
    if (!editor.live() || editor.race() < 0 || !comp) {
        out.error = "Build a character first.";
        return out;
    }
    editor.composed(out.manifest, out.options);
    out.manifest.name.clear();
    out.manifest.pieces.clear();
    out.options.back_parts = {look.back_parts.begin(), look.back_parts.end()};
    out.outfit = outfit_of(look);
    Extras x = editor.extras();
    std::erase_if(x.colors, [](const auto& c) { return c.first != Slot::Hair && c.first != Slot::Face; });
    std::erase_if(x.gone, [](Slot s) { return s != Slot::Hair && s != Slot::Face; });
    for (const auto& [slot, c] : look.colors)
        if (slot != "Hair" && slot != "Face") x.colors[*slot_named(slot)] = to_rgb(c);
    for (const std::string& slot : look.gone)
        if (slot != "Hair" && slot != "Face") x.gone.insert(*slot_named(slot));
    const std::string race = out.manifest.race + out.manifest.gender;
    const auto finish = [&] {
        bag_to(look, out.manifest.pieces, x);
        out.extras = std::make_shared<const Extras>(std::move(x));
    };
    if (race == look.race_key()) {
        for (const ClosetPiece& p : look.pieces) out.manifest.pieces.push_back(piece_of(p, look.weapon_set));
        finish();
        return out;
    }
    // Another race: the same skins as this race has them, by the wardrobe's own code.
    const std::string who = race_label(race);
    character::DressLook clothes;
    std::vector<const ClosetPiece*> by_model;
    for (const ClosetPiece& p : look.pieces) {
        if (is_armor(p.slot) && p.skin) {
            character::DressChange c;
            c.skin = p.skin;
            c.dyes = dye_ids(p.dyes);
            clothes.set(p.slot, c);
        } else {
            by_model.push_back(&p);
        }
    }
    if (look.outfit) {
        character::DressChange c;
        c.skin = look.outfit;
        for (const auto& [slot, dyes] : look.outfit_dyes) {
            const auto of = dye_ids(dyes);   // its pieces share the four
            for (size_t k = 0; k < 4; ++k)
                if (!c.dyes[k]) c.dyes[k] = of[k];
        }
        clothes.set(armor::kOutfitSlot, c);
    }
    const armor::DressSource source =
        armor::dress_source(comp.get(), [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); });
    armor::Dressed on = armor::dress(out.manifest, clothes, source);
    out.manifest.pieces = std::move(on.under.pieces);
    // "Chest: skin 809 is not made for Charr Male." With its name, where it has one.
    for (std::string& note : on.notes) {
        for (const ClosetPiece& p : look.pieces)
            if (const std::string id = "skin " + std::to_string(p.skin); p.skin)
                if (const size_t at = note.find(id + " "); at != std::string::npos) note.replace(at, id.size(), piece_name(p));
        if (const std::string id = "Outfit " + std::to_string(look.outfit); look.outfit)
            if (const size_t at = note.find(id + " "); at != std::string::npos) note.replace(at, id.size(), outfit_name(look.outfit));
        out.left_out.push_back(std::move(note));
    }
    const composite::CompositeRace* mine = comp->race(race);
    for (const ClosetPiece* p : by_model) {
        ManifestPiece m = piece_of(*p, look.weapon_set);
        if (is_armor(p->slot)) {   // a piece that is no skin: by its token
            const composite::CompositeFileData* fd = mine && p->token ? comp->piece(*mine, p->token) : nullptr;
            if (!fd || !fd->mesh_base) {
                out.left_out.push_back(std::string(armor::dress_label(p->slot)) + ": this piece is not made for " + who + ".");
                continue;
            }
            m.file_ids = {fd->mesh_base};
        }
        out.manifest.pieces.push_back(std::move(m));
    }
    out.outfit.dyes.clear();
    if (on.outfit.empty()) {
        out.outfit.id = 0;
        out.outfit.hidden.erase("Outfit");
    }
    for (const ManifestPiece& p : on.outfit) out.outfit.dyes[p.slot] = p.dyes;
    finish();
    std::erase_if(out.outfit.hidden, [&](const std::string& slot) {
        return slot != "Outfit" && std::none_of(out.manifest.pieces.begin(), out.manifest.pieces.end(), [&](const ManifestPiece& p) { return p.slot == slot; });
    });
    return out;
}

void closet_model(const ClosetLook& look, const composite::Composite& comp, CharacterManifest& manifest, ripper::AssemblyOptions& options) {
    ClosetChange all = with_closet_look(look, comp);
    manifest = std::move(all.manifest);
    options = std::move(all.options);
    options.weapons = ripper::WeaponPlacement::Stowed;
    std::erase_if(manifest.pieces, [&](const ManifestPiece& p) {
        const auto weapon = weapon_place(p.slot);
        return all.outfit.hidden.count(p.slot) != 0 || (weapon && weapon->first != look.weapon_set);
    });
    for (ManifestPiece& p : manifest.pieces)   // the set in the hands, which the assembly takes for the first
        if (const auto weapon = weapon_place(p.slot)) p.slot = weapon_key(0, weapon->second);
    const bool off_hand = std::any_of(manifest.pieces.begin(), manifest.pieces.end(), [](const ManifestPiece& p) { return p.slot == "WeaponA2"; });
    if (off_hand) std::erase_if(manifest.pieces, [](const ManifestPiece& p) { return p.slot == "Shield"; });
    for (const ClosetPiece& p : look.pieces)
        if (is_weapon(p.slot) && !p.hidden && p.wield == 0) options.weapons = ripper::WeaponPlacement::Hands;
    for (ManifestPiece& p : manifest.pieces)
        if (p.slot == "Shield") p.slot = "WeaponA2";
    if (!look.outfit || look.outfit_hidden) return;
    std::vector<ManifestPiece> pieces = character::outfit_pieces(look.outfit, comp, look.race_key(), character::CmapAssetLookup{});
    if (pieces.empty()) return;
    for (ManifestPiece& p : pieces)
        if (const auto it = look.outfit_dyes.find(p.slot); it != look.outfit_dyes.end()) p.dyes = it->second;
    character::wear_outfit(manifest, pieces, look.outfit_helm);
}

std::string closet_name_for(const ClosetLook& look, const std::vector<ClosetLook>& taken) {
    std::string name;
    if (look.outfit && !look.outfit_hidden) name = outfit_name(look.outfit);
    for (const char* slot : {"Coat", "Leggings", "Shoulders", "Helm", "Boots", "Gloves", "Backpack", "WeaponA1", "WeaponA2", "Shield"})
        for (const ClosetPiece& p : look.pieces)
            if (name.empty() && p.slot == slot && p.skin && !p.hidden) name = content_name_copy(cmap::CONTENT_TYPE_SKIN, p.skin).value_or(std::string());
    name = character::closet_name(name);
    if (name.empty()) name = race_label(look.race_key());
    const auto is_taken = [&](const std::string& n) { return std::any_of(taken.begin(), taken.end(), [&](const ClosetLook& l) { return l.name == n; }); };
    std::string out = name;
    for (int n = 2; is_taken(out); ++n) out = name + " " + std::to_string(n);
    return out;
}

std::vector<size_t> find_in_closet(const std::vector<ClosetLook>& looks, const std::string& query) {
    std::vector<std::string> words;
    std::istringstream in(lower_text(query));
    for (std::string w; in >> w;) words.push_back(w);
    std::vector<size_t> out;
    for (size_t i = 0; i < looks.size(); ++i) {
        std::string all;
        if (!words.empty()) {
            all = looks[i].name + "\n" + race_label(looks[i].race_key());
            for (const ClosetPiece& p : looks[i].pieces) all += "\n" + piece_name(p);
            for (const auto& [set, pieces] : looks[i].other_sets)
                for (const ClosetPiece& p : pieces) all += "\n" + piece_name(p);
            if (looks[i].outfit) all += "\n" + outfit_name(looks[i].outfit);
            all = lower_text(all);
        }
        if (std::all_of(words.begin(), words.end(), [&](const std::string& w) { return all.find(w) != std::string::npos; })) out.push_back(i);
    }
    return out;
}

std::vector<ClosetDifference> closet_differences(const ClosetLook& a, const ClosetLook& b) {
    std::vector<ClosetDifference> out;
    const auto add = [&](std::string what, std::string left = {}, std::string right = {}) { out.push_back({std::move(what), std::move(left), std::move(right)}); };
    const bool one_race = a.race_key() == b.race_key();
    if (!one_race) add("Race", race_label(a.race_key()), race_label(b.race_key()));
    const auto worn = [](const ClosetLook& l, const std::string& slot, int set) {
        const std::vector<ClosetPiece>& pieces = is_weapon(slot) ? weapons_of(l, set) : l.pieces;
        const auto it = std::find_if(pieces.begin(), pieces.end(), [&](const ClosetPiece& p) { return p.slot == slot; });
        return it == pieces.end() ? nullptr : &*it;
    };
    const std::string hidden = " (hidden)", none = "nothing";
    // The outfit: its pieces' dyes in one line.
    if (a.outfit != b.outfit || (a.outfit && a.outfit_hidden != b.outfit_hidden)) {
        const auto say = [&](const ClosetLook& l) { return !l.outfit ? none : outfit_name(l.outfit) + (l.outfit_hidden ? hidden : ""); };
        add("Outfit", say(a), say(b));
    }
    if (a.outfit && a.outfit == b.outfit) {
        const auto dyes = [](const ClosetLook& l) {
            std::vector<ManifestDye> all;
            for (const auto& [slot, of] : l.outfit_dyes)
                for (const ManifestDye& d : of)
                    if (std::none_of(all.begin(), all.end(), [&](const ManifestDye& e) { return e.slot == d.slot; })) all.push_back(d);
            std::sort(all.begin(), all.end(), [](const ManifestDye& x, const ManifestDye& y) { return x.slot < y.slot; });
            return all;
        };
        if (const auto x = dyes(a), y = dyes(b); one_race && !same(x, y)) add("Outfit dyes", dye_names(x), dye_names(y));
        if (a.outfit_helm != b.outfit_helm) add("Outfit's headgear", a.outfit_helm ? "on" : "off", b.outfit_helm ? "on" : "off");
    }
    const auto compare = [&](const Place& place, int set) {
        const ClosetPiece *x = worn(a, place.name, set), *y = worn(b, place.name, set);
        if (!x && !y) return;
        const std::string label = place.label + (set ? std::string(" (") + weapon_set_label(set) + ")" : std::string());
        // One skin has another model for each race.
        const bool same_piece = x && y && (x->skin || y->skin ? x->skin == y->skin : x->token || y->token ? x->token == y->token : x->file == y->file) &&
                                (!one_race || is_armor(place.name) || x->file == y->file);
        if (!same_piece || x->hidden != y->hidden) {
            const auto say = [&](const ClosetPiece* p) { return !p ? none : piece_name(*p) + (p->hidden ? hidden : ""); };
            add(label, say(x), say(y));
        }
        if (same_piece && !same(x->dyes, y->dyes)) add(label + " dyes", dye_names(x->dyes), dye_names(y->dyes));
        if (same_piece && (x->wield != y->wield || x->socket != y->socket || x->grip != y->grip))
            add(label + ", how it is worn", x->wield ? "stowed" : "held", y->wield ? "stowed" : "held");
        if (same_piece && x->version != y->version) add(label + ", version");
    };
    for (const Place& place : kPlaces) compare(place, 0);
    for (int set = 1; set < kWeaponSets; ++set)
        for (const Place& place : kPlaces)
            if (is_weapon(place.name)) compare(place, set);
    if (a.infusion != b.infusion) {
        const auto say = [&](uint32_t id) { return id ? name_or(cmap::CONTENT_TYPE_ITEM, id, "Infusion ") : none; };
        add("Infusion", say(a.infusion), say(b.infusion));
    }
    if (a.emblem != b.emblem) {
        const auto say = [&](const castlemist::character::GuildEmblem& e) { return e.any() ? "number " + std::to_string(e.foreground) : none; };
        add("Guild emblem", say(a.emblem), say(b.emblem));
    }
    if (a.colors != b.colors) add("Colors picked here");
    if (!one_race) return out;
    const auto number = [&](const char* what, const ClosetPick& x, const ClosetPick& y) {
        const auto say = [&](const ClosetPick& p) { return p.index < 0 ? std::string("none") : "number " + std::to_string(p.index + 1); };
        if (x.token || y.token ? x.token != y.token : x.index != y.index) add(what, say(x), say(y));
    };
    const auto list = [&](const char* what, int x, int y) { number(what, {x, 0}, {y, 0}); };
    number("Face", a.face, b.face);
    if (a.face == b.face && (a.sliders != b.sliders || a.face_variant != b.face_variant)) add("Face settings");
    number("Hair", a.hair, b.hair);
    if (a.other_head != b.other_head) add("Head from a file");
    number("Ears", a.ears, b.ears);
    number("Beard", a.beard, b.beard);
    list("Body type", a.physique, b.physique);
    if (a.physique < 0 && b.physique < 0) list("NPC body", a.npc_build, b.npc_build);
    list("Skin pattern", a.pattern, b.pattern);
    if (!same(a.skin_tint, b.skin_tint) || a.skin_tone != b.skin_tone) add("Skin color");
    if (!same(a.hair_tint, b.hair_tint) || !same(a.hair_tint2, b.hair_tint2)) add("Hair color");
    if (!same(a.eye_tint, b.eye_tint)) add("Eye color");
    if (a.pattern == b.pattern && a.pattern >= 0 && !same(a.pattern_tint, b.pattern_tint)) add("Pattern color");
    if (a.glow != b.glow || (a.glow && a.glow_intensity != b.glow_intensity)) add("Glow");
    return out;
}

} // namespace castlemist::ui::char_editor
