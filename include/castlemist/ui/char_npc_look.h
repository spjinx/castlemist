/// @file
/// @brief An NPC's look in Character Creation: its clothes on a character of any race, or all of it
///        (npc/look.h reads the look, armor/npc_look.h puts the clothes on).
/// @ingroup ui
///
/// Nothing here goes online. Reads the content map: UI thread, once wardrobe_links_ready().
#pragma once

#include <string>
#include <vector>

#include "castlemist/npc/catalogue.h"
#include "castlemist/ui/char_face_code.h"

namespace castlemist::ui::char_editor {

class Editor;

/// Why @p npc has no look to copy, a short sentence; "" when it has one.
std::string npc_look_blocker(const npc::NpcRecord& npc);

struct NpcLookChange : LookChange {
    int race = -1;      ///< a place in Editor::races()
    std::string said;   ///< which pieces no player has, and what did not go on; "" for nothing
    std::vector<character::ManifestPiece> kept;   ///< the clothes this race has no model of (with_clothes_on)
};
/// The look the NPC catalogue shows (the NPC's first), as what CharCreator::build() takes.
/// @p whole: also its race, face, hair, colors and body. Else its clothes, on @p race as with_wardrobe_link()
/// puts them on; -1: on the NPC's own race.
NpcLookChange with_npc_look(Editor& editor, const npc::NpcRecord& npc, bool whole, int race);

/// What the character on show wears on another race. @p kept: what the last race had no model of.
NpcLookChange with_clothes_on(Editor& editor, const std::vector<character::ManifestPiece>& kept, int race);

} // namespace castlemist::ui::char_editor
