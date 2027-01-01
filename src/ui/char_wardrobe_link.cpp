#include "castlemist/ui/char_wardrobe_link.h"

#include <algorithm>
#include <iterator>
#include <set>
#include <string_view>

#include "castlemist/armor/wardrobe_look.h"
#include "castlemist/format/composite.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/shell_windows.h"
#include "detail/app_state.h"

namespace castlemist::ui::char_editor {
namespace {

// The skin of a piece the editor only knows by its model: one of @p likely, else the first there is.
uint32_t skin_of(const character::ManifestPiece& piece, const std::vector<uint32_t>& likely, const armor::PieceIndex& index,
                 const armor::DressSource& source) {
    using Facts = cmap::SkinFacts;
    if (piece.skin_type == "Armor") {
        const auto has = index.skins.find(piece.skin_token);
        if (has != index.skins.end())
            for (const uint32_t skin : likely)
                if (std::find(has->second.begin(), has->second.end(), skin) != has->second.end() && armor::fits_slot(piece.slot, cmap::skin_facts().at(skin)))
                    return skin;
        return armor::player_skin(piece, index, source);
    }
    const uint8_t type = piece.skin_type == "Back" ? Facts::kBack : Facts::kWeapon;
    const uint32_t model = piece.file_ids.empty() ? 0 : piece.file_ids.front();
    const auto is = [&](uint32_t skin) {
        const auto it = cmap::skin_facts().find(skin);
        if (it == cmap::skin_facts().end() || it->second.type != type) return false;
        const std::vector<uint32_t> files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, skin);
        return std::find(files.begin(), files.end(), model) != files.end();
    };
    for (const uint32_t skin : likely)
        if (skin && is(skin)) return skin;
    uint32_t first = 0;
    for (const auto& [skin, facts] : cmap::skin_facts())
        if (facts.type == type && (!first || skin < first) && is(skin)) first = skin;
    return first;
}

} // namespace

armor::DressSource dress_source_of(const Editor& editor) {
    return armor::dress_source(editor.composite_file().get(),
                               [](uint32_t type, uint32_t id) { return content_name_copy(type, id).value_or(std::string()); });
}

bool body_for(Editor& editor, int race, LookChange& to) {
    const auto& races = editor.races();
    if (race < 0 || static_cast<size_t>(race) >= races.size()) {
        to.error = "Choose a race first.";
        return false;
    }
    if (editor.live() && editor.race() == race) {
        editor.composed(to.manifest, to.options);
        to.options.weapons = ripper::WeaponPlacement::Hands;
        to.options.back_parts.clear();   // they were the last back item's
    } else {
        to.options = editor.first_look(race);
        const std::string& key = races[static_cast<size_t>(race)];
        const size_t cut = key.ends_with("Female") ? key.size() - 6 : key.size() - 4;   // "HumanFemale", "HumanMale"
        to.manifest.race = key.substr(0, cut);
        to.manifest.gender = key.substr(cut);
    }
    return true;
}

bool wardrobe_links_ready() { return !content_map_building() && content_map_current(); }

std::string want_wardrobe_links(HWND notify) {
    const CmapEnsure e = ensure_content_map(notify);
    return e == CmapEnsure::NeedIndex || e == CmapEnsure::NeedDat ? "This needs the index of your game files. " + castlemist::ui::shell::menu_place("tools.setup") + " builds it."
                                                                  : std::string();
}

std::optional<chat::LookLink> read_wardrobe_link(const std::string& text, std::string& why) {
    const chat::Decoded d = chat::decode(text);
    if (d.ok && d.header == chat::kWardrobeLink && d.look) return d.look;
    why = d.ok ? "This is a link of another kind (" + d.type + "). Copy a wardrobe template in the game." : "This is not a wardrobe link.";
    return std::nullopt;
}

WardrobeChange with_wardrobe_link(Editor& editor, const chat::LookLink& link, int race) {
    WardrobeChange out;
    if (!body_for(editor, race, out)) return out;
    armor::WardrobeLook worn = armor::wear_wardrobe_link(link, out.manifest, dress_source_of(editor));
    out.manifest = std::move(worn.manifest);
    out.manifest.name.clear();
    out.outfit = std::move(worn.outfit);
    out.left_out = worn.left_out;
    out.said = worn.words();
    out.hidden = worn.hidden_words();
    return out;
}

void worn_on_show(const Editor& editor, const std::optional<chat::LookLink>& opened, const armor::PieceIndex& index,
                  character::CharacterManifest& worn, character::WornOutfit& outfit) {
    ripper::AssemblyOptions options;
    editor.composed(worn, options, &outfit);
    find_skin_ids(editor, opened, index, worn);
    // A manifest has a shield in the off hand, and one of the two.
    for (const char* hand : {"WeaponA2", "WeaponB2"}) {
        const std::string shield = std::string(hand) == "WeaponA2" ? "Shield" : "ShieldB";
        const bool taken = std::any_of(worn.pieces.begin(), worn.pieces.end(), [&](const character::ManifestPiece& p) { return p.slot == hand; });
        if (taken) std::erase_if(worn.pieces, [&](const character::ManifestPiece& p) { return p.slot == shield; });
        for (character::ManifestPiece& p : worn.pieces)
            if (p.slot == shield) p.slot = hand;
        if (outfit.hidden.erase(shield) && !taken) outfit.hidden.insert(hand);
    }
}

void find_skin_ids(const Editor& editor, const std::optional<chat::LookLink>& opened, const armor::PieceIndex& index,
                   character::CharacterManifest& worn) {
    const armor::DressSource source = dress_source_of(editor);
    for (character::ManifestPiece& p : worn.pieces) {
        std::vector<uint32_t> likely;
        if (opened)
            for (size_t i = 0; i < opened->slots.size() && i < armor::kWardrobeSlots.size(); ++i)
                if (p.slot == armor::kWardrobeSlots[i] || (weapon_place(p.slot) && i >= 9)) likely.push_back(opened->slots[i].skin);
        const auto asked = [&](const SlotRequest* rq) {
            if (!rq || rq->kind != SourceKind::Skin) return;
            if (const Pasted id = parse_pasted(rq->text); id.kind == Pasted::Kind::Number || id.kind == Pasted::Kind::SkinLink) likely.push_back(id.id);
        };
        if (const auto at = weapon_place(p.slot)) {
            asked(editor.weapon_request(at->first, at->second));
            if (at->second == Slot::OffHand) asked(editor.weapon_request(at->first, Slot::Shield));
        } else if (const auto slot = slot_for_manifest(p.slot); slot && editor.equipped(*slot)) {
            asked(editor.request(*slot));
        }
        p.skin_id = skin_of(p, likely, index, source);
    }
}

void composed_for_files(const Editor& editor, character::CharacterManifest& manifest, ripper::AssemblyOptions& options) {
    editor.composed(manifest, options);
    // The weapons of every set, each by its own name.
    std::erase_if(manifest.pieces, [](const character::ManifestPiece& p) { return weapon_place(p.slot).has_value(); });
    character::CharacterManifest all;
    ripper::AssemblyOptions unused;
    character::WornOutfit worn;
    editor.composed(all, unused, &worn);
    std::erase_if(all.pieces, [&](const character::ManifestPiece& p) { return !weapon_place(p.slot) || worn.hidden.count(p.slot); });
    manifest.pieces.insert(manifest.pieces.begin(), all.pieces.begin(), all.pieces.end());
    if (wardrobe_links_ready()) find_skin_ids(editor, std::nullopt, armor::piece_index(), manifest);
    // A file holds the first set in its hands, so the one on show goes there, and the other land set after it.
    const int shown = editor.weapon_set();
    std::set<std::string> taken;
    std::vector<character::ManifestPiece> pieces;
    for (character::ManifestPiece& p : manifest.pieces) {
        if (const auto at = weapon_place(p.slot)) {
            const int set = at->first == shown ? 0 : is_water_set(at->first) ? at->first : at->first == 0 ? 1 : is_water_set(shown) ? -1 : 1;
            if (set < 0) continue;   // a water weapon is in the hands: one land set too many
            p.slot = weapon_key(set, at->second == Slot::Shield ? Slot::OffHand : at->second);
            if (!taken.insert(p.slot).second) continue;   // a shield beside something else in that hand
        }
        pieces.push_back(std::move(p));
    }
    manifest.pieces = std::move(pieces);
    // In the order an account's character has them: the files are numbered by it.
    static constexpr std::string_view kOrder[] = {"Coat", "Boots", "Gloves", "Helm", "Leggings", "Shoulders", "Backpack",
                                                  "WeaponAquaticA", "WeaponAquaticB", "WeaponA1", "WeaponA2", "WeaponB1", "WeaponB2"};
    std::ranges::stable_sort(manifest.pieces, {}, [](const character::ManifestPiece& p) { return std::ranges::find(kOrder, p.slot) - std::begin(kOrder); });
    if (!wardrobe_links_ready()) return;
    for (character::ManifestPiece& p : manifest.pieces) {
        if (!p.skin_id) continue;
        p.skin_name = content_name_copy(cmap::CONTENT_TYPE_SKIN, p.skin_id).value_or(std::string());
        if (std::vector<uint32_t> files = cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, p.skin_id); !files.empty() && files.front() == p.file_ids.front())
            p.file_ids = std::move(files);
    }
}

std::string not_in_files(const Editor& editor) {
    if (!editor.live()) return {};
    const Extras x = editor.extras();
    std::vector<std::string> what;
    if (!x.colors.empty() || x.skin) what.push_back("the colors you picked");
    if (!x.hidden.empty() || !x.shown.empty()) what.push_back("the meshes you hid or showed");
    if (std::any_of(x.worn.begin(), x.worn.end(), [](const auto& w) { return !w.second.socket.empty() || !w.second.grip.empty(); }))
        what.push_back("the bones you picked");
    if (!x.head.empty()) what.push_back("the hair or face from a file");
    if (!x.gone.empty()) what.push_back("the parts you took off the body");
    std::string s;
    for (size_t i = 0; i < what.size(); ++i) s += (i == 0 ? "" : i + 1 == what.size() ? " and " : ", ") + what[i];
    return s.empty() ? s : "Not in the files: " + s + ".";
}

std::optional<chat::LookLink> wardrobe_link_on_show(const Editor& editor, const std::optional<chat::LookLink>& opened,
                                                    std::vector<std::string>& left_out, bool* close_dyes) {
    if (!editor.live() || editor.race() < 0) return std::nullopt;
    const armor::PieceIndex index = armor::piece_index();
    const armor::DressSource source = dress_source_of(editor);
    character::CharacterManifest worn;
    character::WornOutfit outfit;
    worn_on_show(editor, opened, index, worn, outfit);
    const bool close = armor::name_dyes(worn, outfit, index, source);
    if (close_dyes) *close_dyes = close;
    return armor::wardrobe_link_of(worn, outfit, opened ? &*opened : nullptr, source, &left_out);
}

} // namespace castlemist::ui::char_editor
