/// @file
/// @brief The 45 numbers the game keeps for how a character looks, and the text codes that carry them.
///
/// The game writes them into a homestead layout for a figure on an armor stand; "CFP1-..." face codes
/// (the CoS Face Presets add-on) hold the same 45. What each number means was read in Gw2-64.exe and
/// checked on the game's own ready-made looks: docs/research/gw2-saved-looks.md.
/// They hold no name, no account and no gear.
/// @ingroup format
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::look {

inline constexpr size_t kSavedLookBytes = 45;

/// The places of the numbers that are no slider.
namespace look_byte {
inline constexpr size_t kBeard = 0;           ///< human and norn men: 0 none, else the beard + 1. Sylvari: how strong the glow is
inline constexpr size_t kBeardVariant = 1, kBody = 2, kEars = 4, kEarsVariant = 5, kFace = 12, kFaceVariant = 13;
inline constexpr size_t kHairColor = 14, kHairColor2 = 15;   ///< a sylvari's hair colour is the second
inline constexpr size_t kHair = 16, kHairVariant = 17, kRace = 27, kHeight = 28, kSex = 29, kSkinColor = 30;
inline constexpr size_t kPattern = 31;        ///< 0 none, else the pattern + 1
inline constexpr size_t kPatternColor = 32, kGlowColor = 37, kEyeColor = 44;
}

struct SavedLook {
    std::array<uint8_t, kSavedLookBytes> bytes{};
    bool operator==(const SavedLook&) const = default;

    bool female() const { return bytes[look_byte::kSex] == 1; }
    const char* race() const;                ///< "Human"; "" for a race the game has no number for
    const char* gender() const { return female() ? "Female" : "Male"; }
    std::string race_key() const;            ///< "HumanFemale"
    /// The race is one of the five and the sex one of the two.
    bool usable() const { return bytes[look_byte::kRace] <= 4 && bytes[look_byte::kSex] <= 1; }
    /// The size of the whole character the height slider gives: 0.9 to 1.1.
    float height() const;
};

/// The race's number (0..4) by its name ("Human"); -1 for another.
int saved_look_race(std::string_view race);

/// The option of the game's character creator (its number in the content records) -> the place of
/// its number; -1 for none.
int look_byte_of_option(uint32_t option);

/// Standard and web Base64, with or without the '=' at the end. False when it is not.
bool decode_base64(std::string_view text, std::vector<uint8_t>& out);

/// @name Face codes
/// "CFP1-" and 108 letters: 32 fixed bytes, the 45 numbers, and a checksum.
/// @{
inline constexpr size_t kFaceCodeLetters = 113;
std::string face_code(const SavedLook& look);
/// Reads the first code in @p text (spaces and line ends in it do not matter). False, with a plain
/// sentence in @p why, when there is none or it is damaged.
bool read_face_code(std::string_view text, SavedLook& look, std::string& why);
/// @}

}  // namespace castlemist::look
