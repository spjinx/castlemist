#ifndef CASTLEMIST_CHARACTER_LOOK_STORE_H
#define CASTLEMIST_CHARACTER_LOOK_STORE_H

// Per-character look presets -- the face, hair style, beard and colours the GW2 API
// does not expose -- kept in a plain-text JSON file beside the castlemist
// checkout (git-ignored), keyed by character name:
//   {"looks": {"Musa Blossom": {"face": 3, "hair": 12, "skin_color": 1048, ...}}}
// Colours are colour ids from the race's character-creator palettes
// (ripper/look.h), stable across game builds; 0 = as the texture is authored.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace castlemist::character {

struct CharacterLook {
    int face = 0;               // index into the race's faces
    int hair = 0;               // index into the race's hair styles
    uint32_t skin_color = 0;    // colour id in the race's skin palette
    uint32_t hair_color = 0;    // colour id in the race's hair palette
    uint32_t hair_color2 = 0;   // the hair's second dye channel (not sylvari): colour id in the accessory palette; 0 = none
    int ears = 0;               // index into the race's ears
    uint32_t eye_color = 0;     // colour id in the race's eye palette
    int pattern = -1;           // index into the race's skin patterns; -1 = none
    uint32_t pattern_color = 0; // colour id in the race's pattern palette
    uint32_t glow_color = 0;    // sylvari: colour id in the glow palette; 0 = no glow
    float glow_intensity = 1;   // 0..2
    int physique = -1;          // index into the race's physiques (body types); -1 = not set
    int skin_style = -1;        // for a body type the game has with two skins: which; -1 = the body type's first
    /// The game's face sliders by name (format/face_sliders.h, e.g. "Jaw Width") ->
    /// 0..1, 0.5 = the middle; missing = 0.5. A file of an older Castlemist has other
    /// names: face::match_sliders.
    std::map<std::string, float> sliders;
    int beard = -1;             // index into the race's beards; -1 = none

    bool operator==(const CharacterLook&) const = default;
};

class LookStore {
public:
    /// Missing file -> true with an empty store. Malformed file -> false with
    /// `*error` set and the store left exactly as it was.
    bool load(const std::filesystem::path& file, std::string* error);
    /// Pretty-printed (2-space indent).
    bool save(const std::filesystem::path& file, std::string* error) const;

    std::optional<CharacterLook> get(const std::string& character) const;
    void set(const std::string& character, const CharacterLook& look);
    bool remove(const std::string& character);
    const std::map<std::string, CharacterLook>& all() const { return looks_; }

private:
    std::map<std::string, CharacterLook> looks_;
};

/// find_castlemist_root(<this exe's directory>) / "character_looks.json".
std::filesystem::path default_look_file();

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_LOOK_STORE_H
