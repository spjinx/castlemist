/// @file
/// @brief The words of the NPC window in one language: names, descriptions, lines and what is
///        said in scenes; and which voice says a line.
/// @ingroup ui
///
/// Only texts that read are words here. One that is encrypted is known by its number alone.

#pragma once

#include "castlemist/ui/shell_npc_facts.h"
#include "castlemist/ui/shell_textpack.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::ui::shell {

struct NpcText : PackName {
    uint32_t file = 0;   ///< the text file that holds it; 0 = none
};

/// One line said in a scene (CINP). A scene does not say who speaks it.
struct NpcSceneLine {
    uint32_t scene = 0;     ///< the scene's file
    uint32_t voice = 0;     ///< 0: no sound
    uint32_t text_id = 0;   ///< 0: the words are in the scene file, or there are none
    std::wstring text;      ///< "" when they do not read
};

/// The texts the NPCs use, in one language.
struct NpcWords {
    std::unordered_map<uint32_t, NpcText> texts;   ///< by textId
    std::unordered_map<uint32_t, std::vector<NpcSceneLine>> scenes;   ///< by the scene's file
    const NpcText* find(uint32_t text) const;
};

/// Which voices say a text: the voice table and the variant table together.
class NpcVoices {
public:
    NpcVoices() = default;
    /// The bytes of the two tables (kVoiceTableFile, kVoiceVariantsFile); one that does not read adds nothing.
    NpcVoices(const std::vector<uint8_t>& voices, const std::vector<uint8_t>& variants);
    /// The voices of text @p text, each once; two or more when it is said differently to different heroes.
    std::vector<uint32_t> of(uint32_t text) const;
    /// The text a voice says; 0 = not known.
    uint32_t text_of(uint32_t voice) const;

private:
    std::vector<std::pair<uint32_t, uint32_t>> by_text_, by_voice_;   // sorted
};

/// The words of a scene's texts in @p language (the game's number for it), else in English,
/// else in the first one it has. Each line once, at most kMaxNpcSceneLines.
inline constexpr size_t kMaxNpcSceneLines = 500;
std::vector<NpcSceneLine> npc_scene_lines(const extract::CinematicView& scene, uint32_t file, uint32_t language);

/// Every text of @p facts in the language @p pack shows, the scenes', and the texts @p more (those of
/// the families and skills). Cut short when cancelled.
NpcWords read_npc_words(PackBrowser& pack, const NpcFacts& facts, const NpcVoices& voices, const PackCancel& cancel,
                        const std::vector<uint32_t>& more = {});

} // namespace castlemist::ui::shell
