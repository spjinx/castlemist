/// @file
/// @brief What makes a player character sound: its sound script by race and sex, what its armor
///        says of its sound, and the values the game sets for the script.
/// @ingroup extract
///
/// A race model names no sound script (ModelFileData.soundScript is 0). The game takes it from the
/// one content object of type 148, a list of {race, sex, script}; the ten rows of the playable
/// bodies are here, and an archive test holds them against that object. The rules are in
/// docs/research/gw2-engine-character-effects.md, part 1.

#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "castlemist/extract/sound_code.h"

namespace castlemist::extract {

/// One of the ten playable bodies, in the words the scripts use.
struct CharacterBody {
    const char* race;       ///< "charr"
    const char* sex;        ///< "male"
    uint32_t model;         ///< its race model (the Composite file's skeleton_file)
    uint32_t script;        ///< its sound script
    uint64_t bones;         ///< bones_mark() of its race model; the two bodies of the asura and of the charr share theirs
};
std::span<const CharacterBody> character_bodies();
/// The body whose race model @p file is; null for any other model.
const CharacterBody* character_body(uint32_t file);
/// The body of a race and a sex, whatever their case ("Charr", "Female"); null for none.
const CharacterBody* character_body(std::string_view race, std::string_view sex);

/// A number for a set of bones, by their names in any order.
uint64_t bones_mark(std::vector<std::string> names);
/// The body with exactly these bones: a dressed human the game keeps as a model of its own has a human's.
/// Null for no body, and for one of two that share them.
const CharacterBody* character_body_of_bones(const std::vector<std::string>& names);

/// A named word of a model file: "armortype" -> "cloth".
using ModelWord = std::pair<std::string, std::string>;
/// The words among the named values of a model file (chunk PRPS, ModelFileProperties). Empty when it
/// has none, or when @p model is not a model.
std::vector<ModelWord> read_model_words(std::span<const uint8_t> model);

/// What a character's gear says of its sounds, as the game reads it.
struct CharacterFeet {
    std::string armor = "flesh";   ///< armortype
    std::string bling = "none";    ///< blingtype
    std::string foot = "br";       ///< foottype: br bare, hd hard, sf soft, pw paws
    /// The chest and the legs sound differently. The game shows one of them and which is not known:
    /// here the chest's. This is what the legs say; "" when they agree.
    std::string legs;
    bool operator==(const CharacterFeet&) const = default;
};
/// From the words of the chest's, the legs' and the boots' model; an empty list for a slot with nothing on.
CharacterFeet character_feet(std::string_view race, const std::vector<ModelWord>& chest, const std::vector<ModelWord>& legs,
                             const std::vector<ModelWord>& boots);
/// "Hard shoes, metal armor. The legs are cloth: we chose the chest"
std::string character_feet_note(const CharacterFeet& feet);

/// The word of a weapon in hand, by its type (cmap::SkinFacts::part of a weapon skin): 6 is "grtsword".
/// "" for a type the game has no word for.
const char* weapon_sound_word(int type);

/// The values the game sets for a character of your own. @p main and @p off: weapon_sound_word().
std::vector<SoundRunSetting> character_sound_settings(const CharacterBody& body, const CharacterFeet& feet, const std::string& main,
                                                      const std::string& off);

/// How fast a clip or a walk is for the scripts: 1 at the run speed out of combat, or faster.
float sound_speed(float inches_a_second, bool in_combat = false);

/// The 19 grounds a character can stand on (the program's table), by name. The word is what `terraintype` gets.
std::span<const std::pair<const char*, const char*>> character_grounds();
/// The plain name of a ground word: of these 19, else script_ground()'s.
std::string ground_name(const std::string& word);
/// "Bare feet", "Hard shoes", "Soft shoes", "Paws"; "" for a word that is not one of the four.
const char* foot_name(std::string_view word);

} // namespace castlemist::extract
