/// @file
/// @brief Face codes ("CFP1-...", format/saved_look.h) in Character Creation: the character on show
///        with the look of a code, and its look as a code.
/// @ingroup ui
///
/// A code is 45 numbers: race, face, hair, colours, body type and sliders. It holds no name and no
/// gear. Nothing here goes online or close_to the running game.
#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/format/saved_look.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ripper/assemble.h"

namespace castlemist::ui::char_editor {

class Editor;
struct Extras;   // char_editor.h

/// "Norn Female", for people; "" for a look of no known race.
std::string saved_look_who(const look::SavedLook& look);

/// The file's text when it is a small text file (a .txt with a code in it), else empty.
std::string face_code_file(const std::wstring& path);

/// What CharCreator::build() takes for the character on show with another look.
struct LookChange {
    character::CharacterManifest manifest;
    ripper::AssemblyOptions options;
    character::WornOutfit outfit;
    std::shared_ptr<const Extras> extras;   ///< what goes along besides; null: nothing
    std::vector<std::string> left_out;   ///< what could not be used, a few words each ("the height")
    std::string error;                   ///< set: nothing to build
};
/// @p look on the character of @p editor. Its armor goes along, in the pieces of the look's race
/// where that is another; with no character on show it wears nothing.
LookChange with_saved_look(Editor& editor, Gw2Dat& dat, const look::SavedLook& look);

/// The look of the character on show. @p opened: the look it was built from, whose numbers stay
/// where nothing was changed. @p close_to: what the numbers cannot say exactly. Nullopt with no character.
std::optional<look::SavedLook> saved_look_on_show(Editor& editor, Gw2Dat& dat, const std::optional<look::SavedLook>& opened,
                                                  std::vector<std::string>& close_to);

/// "the height, the glow colour": a list for a sentence.
std::string words_of(const std::vector<std::string>& things);

} // namespace castlemist::ui::char_editor
