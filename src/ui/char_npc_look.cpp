#include "castlemist/ui/char_npc_look.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "castlemist/armor/npc_look.h"
#include "castlemist/npc/look.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_wardrobe_link.h"

namespace castlemist::ui::char_editor {
namespace {

void put(armor::NpcLookWorn worn, NpcLookChange& out) {
    out.manifest = std::move(worn.manifest);
    out.manifest.name.clear();
    out.outfit = std::move(worn.outfit);
    out.left_out = worn.left_out;
    out.said = worn.words();
    out.kept = std::move(worn.kept);
}

} // namespace

std::string npc_look_blocker(const npc::NpcRecord& npc) {
    if (npc.model) return "This NPC has a model of its own, so there are no clothes to copy.";
    if (npc.looks.empty()) return "The game files do not say what this NPC wears.";
    if (npc::player_race(npc, 0).empty()) return "Players cannot be of this NPC's race.";
    return {};
}

NpcLookChange with_npc_look(Editor& editor, const npc::NpcRecord& npc, bool whole, int race) {
    NpcLookChange out;
    out.error = npc_look_blocker(npc);
    if (!out.error.empty()) return out;
    const auto& races = editor.races();
    const auto comp = editor.composite_file();
    const auto own = std::find(races.begin(), races.end(), npc::player_race(npc, 0));
    std::string why;
    std::optional<npc::NpcAssembly> look = comp && own != races.end() ? npc::npc_assembly(npc, 0, *comp, &why) : std::nullopt;
    if (!look) {
        out.error = "The look of this NPC could not be read" + (why.empty() ? std::string() : " (" + why + ")") + ".";
        return out;
    }
    out.race = whole || race < 0 ? static_cast<int>(own - races.begin()) : race;
    if (whole) {
        out.manifest.race = look->manifest.race;
        out.manifest.gender = look->manifest.gender;
        out.options = look->options;
        out.options.animations = false;     // as for any character here
        out.options.painted_skin = false;   // it is a character now: its face is bare in every view
        out.options.weapons = ripper::WeaponPlacement::Hands;
    } else if (!body_for(editor, out.race, out)) {
        return out;
    }
    put(armor::wear_npc_look(look->manifest, out.manifest, armor::piece_index(), dress_source_of(editor)), out);
    return out;
}

NpcLookChange with_clothes_on(Editor& editor, const std::vector<character::ManifestPiece>& kept, int race) {
    NpcLookChange out;
    out.race = race;
    if (!body_for(editor, race, out)) return out;
    const armor::PieceIndex index = armor::piece_index();
    character::CharacterManifest worn;
    character::WornOutfit outfit;
    worn_on_show(editor, std::nullopt, index, worn, outfit);
    put(armor::wear_on_race(worn, outfit, kept, out.manifest, index, dress_source_of(editor)), out);
    return out;
}

} // namespace castlemist::ui::char_editor
