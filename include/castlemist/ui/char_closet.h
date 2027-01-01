/// @file
/// @brief The outfit closet of Character Creation: the character on show as a look to save
///        (character/closet_store.h), a saved look on the character, and what differs between two.
/// @ingroup ui
///
/// Nothing here opens a file or goes online. Reads the content map: UI thread, and not while it is being
/// built (wardrobe_links_ready()).
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/closet_store.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_face_code.h"

namespace castlemist::ui::char_editor {

/// The character on show: all that the window can set. No id, name or time. Nullopt with no character.
std::optional<character::ClosetLook> closet_look_on_show(const Editor& editor);
/// The same for a character as the Character Ripper hands it over (CharCreator::build()), with all its weapon sets.
/// @p set: the one in the hands; -1: the one the game has there.
character::ClosetLook closet_look_of(const character::CharacterManifest& manifest, const ripper::AssemblyOptions& options,
                                     const character::WornOutfit& outfit, const composite::Composite& comp, int set = -1);

/// What CharCreator::build() takes to put a look on.
using ClosetChange = LookChange;
/// All of @p look, on its own race. @p comp: Editor::composite_file().
ClosetChange with_closet_look(const character::ClosetLook& look, const composite::Composite& comp);
/// The clothes of @p look (armor, outfit, weapons, back item, dyes) on the character on show, which keeps its
/// race, face, hair and body. left_out has a sentence for each piece that does not fit.
ClosetChange with_closet_clothes(const Editor& editor, const character::ClosetLook& look);
/// The look for a picture of it (ripper::assemble_character_model): the outfit is on, what is hidden is off.
void closet_model(const character::ClosetLook& look, const composite::Composite& comp, character::CharacterManifest& manifest,
                  ripper::AssemblyOptions& options);

/// "Dark Harvest Mantle": what is worn most visibly, for the name of a new look. @p taken: the names there are; it is
/// none of them ("... 2").
std::string closet_name_for(const character::ClosetLook& look, const std::vector<character::ClosetLook>& taken);
/// The places in @p looks whose name, race or clothes have all the words of @p query, in the same order.
std::vector<size_t> find_in_closet(const std::vector<character::ClosetLook>& looks, const std::string& query);

/// One line of a comparison. Both texts empty: it differs, and there is no name for how.
struct ClosetDifference {
    std::string what, left, right;
    bool operator==(const ClosetDifference&) const = default;
};
/// What differs, the clothes first. The face and the body only for the same race.
std::vector<ClosetDifference> closet_differences(const character::ClosetLook& left, const character::ClosetLook& right);

} // namespace castlemist::ui::char_editor
