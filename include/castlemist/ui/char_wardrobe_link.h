/// @file
/// @brief Wardrobe template links in Character Creation: a link on a character of any race, and what the
///        character on show wears as a link (armor/wardrobe_look.h).
/// @ingroup ui
///
/// Nothing here goes online. Reads the content map: UI thread, and not while it is being built.
#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

#include "castlemist/armor/dress.h"
#include "castlemist/armor/npc_look.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/ui/char_face_code.h"

namespace castlemist::ui::char_editor {

class Editor;

/// The game's skins are read (the content map): what follows can be asked.
bool wardrobe_links_ready();
/// Has them read when nobody did yet. "" when they are there or on their way, else what is missing.
std::string want_wardrobe_links(HWND notify);

/// The wardrobe link in @p text, or nullopt with @p why.
std::optional<chat::LookLink> read_wardrobe_link(const std::string& text, std::string& why);

struct WardrobeChange : LookChange {
    std::string said;     ///< what did not go on and what is not shown; "" for nothing
    std::string hidden;   ///< "Hidden: helm."; "" for nothing
};
/// @p link on race @p race (a place in Editor::races()). The character on show keeps its face, hair and body
/// when it is of that race; another race has the ones it starts with. What was worn goes.
WardrobeChange with_wardrobe_link(Editor& editor, const chat::LookLink& link, int race);

/// What the character on show wears, as a link's numbers. @p opened: the link it was dressed with, if any.
/// @p left_out: the pieces that are no skin players have. @p close_dyes: a color was no dye, and the link has the
/// one most like it. Nullopt with no character.
std::optional<chat::LookLink> wardrobe_link_on_show(const Editor& editor, const std::optional<chat::LookLink>& opened,
                                                    std::vector<std::string>& left_out, bool* close_dyes = nullptr);

/// @name For clothes from elsewhere (char_npc_look.h)
/// @{
armor::DressSource dress_source_of(const Editor& editor);
/// Who the clothes go on, into @p to: the character on show where it is of @p race, else that race's first look.
/// False with its error set when there is no such race.
bool body_for(Editor& editor, int race, LookChange& to);
/// What the character on show wears, each piece with the skin a player has it as. @p opened: as above.
void worn_on_show(const Editor& editor, const std::optional<chat::LookLink>& opened, const armor::PieceIndex& index,
                  character::CharacterManifest& worn, character::WornOutfit& outfit);
/// Gives each piece of @p worn, which the editor knows by its model, a skin that has this model: the one it was
/// put on as where that is known. 0: none has. Only while wardrobe_links_ready().
void find_skin_ids(const Editor& editor, const std::optional<chat::LookLink>& opened, const armor::PieceIndex& index,
                   character::CharacterManifest& worn);
/// @}

/// @name For the exports (char_export.h)
/// @{
/// The character on show as Editor::composed() has it, each piece with the skin a player has it as and its name:
/// the files are those the Character Ripper makes of the same look. The weapon set on show is the first one, which a
/// file has in the hands; the others come after it.
void composed_for_files(const Editor& editor, character::CharacterManifest& manifest, ripper::AssemblyOptions& options);
/// What only this window shows, in one line: "Not in the files: the colors you picked."; "" for nothing.
std::string not_in_files(const Editor& editor);
/// @}

} // namespace castlemist::ui::char_editor
