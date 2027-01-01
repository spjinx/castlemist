#ifndef CASTLEMIST_CHARACTER_DRESS_STORE_H
#define CASTLEMIST_CHARACTER_DRESS_STORE_H

// The looks of the Character Ripper's "Dress up" page: per character, by name, which skins and
// dyes it wears in place of its own. Kept in a plain-text JSON file beside character_looks.json
// (git-ignored):
//   {"version": 1, "looks": {"<character>": {"<look>": {
//       "slots": {"Coat": {"skin": 6533, "dyes": [0, 473, -1, 0]}, "Outfit": {"skin": 17}},
//       "outfit_helm": false, "infusion": 81761}}}}
// Skin ids, outfit ids, dye ids and an infusion's item id only: nothing of the account, no key.
// "infusion" is left out when the look does not change it, and 0 when it takes the worn one off.
// "guild_emblem" (manifest_json.h) the same: left out, or all 0.

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"

namespace castlemist::character {

/// DressChange::dyes: as the character has it, or the skin's own dye when the skin is another.
constexpr uint32_t kDyeAsWorn = 0;
/// DressChange::dyes: the skin's own dye (-1 in the file).
constexpr uint32_t kDyeOwnColor = 0xFFFFFFFFu;

/// What a look changes in one slot.
struct DressChange {
    std::optional<uint32_t> skin;     ///< none: as worn; 0: nothing on; for "Outfit" an outfit id
    std::array<uint32_t, 4> dyes{};   ///< dye ids by channel, kDyeAsWorn or kDyeOwnColor
    bool empty() const { return !skin && dyes == std::array<uint32_t, 4>{}; }
    bool operator==(const DressChange&) const = default;
};

/// One look: the changes by manifest slot ("Helm", "WeaponA1", ... and "Outfit").
struct DressLook {
    std::map<std::string, DressChange> slots;
    bool outfit_helm = true;          ///< the outfit's headgear is on
    std::optional<uint32_t> infusion; ///< an infusion that shows (format/infusions.h), by item id; none: as worn; 0: none on
    std::optional<GuildEmblem> emblem;   ///< on guild gear; none: as the character has it; an empty one: plain
    /// The change in @p slot; an empty one when there is none.
    DressChange change(const std::string& slot) const;
    /// Puts @p change in @p slot; an empty one takes the slot out.
    void set(const std::string& slot, const DressChange& change);
    bool empty() const { return slots.empty() && !infusion && !emblem; }
    bool operator==(const DressLook&) const = default;
};

class DressStore {
public:
    /// Missing file -> true with an empty store. Damaged file -> false with `*error` set and the
    /// store left as it was: do not save over it.
    bool load(const std::filesystem::path& file, std::string* error);
    bool save(const std::filesystem::path& file, std::string* error) const;

    std::vector<std::string> names(const std::string& character) const;   ///< by name
    std::optional<DressLook> get(const std::string& character, const std::string& name) const;
    void set(const std::string& character, const std::string& name, const DressLook& look);
    bool remove(const std::string& character, const std::string& name);
    /// False when there is no @p from, or another look is called @p to.
    bool rename(const std::string& character, const std::string& from, const std::string& to);
    bool operator==(const DressStore&) const = default;

private:
    std::map<std::string, std::map<std::string, DressLook>> looks_;
};

/// "dress_looks.json" beside default_look_file(), or in $CASTLEMIST_KEY_DIR when it is set.
std::filesystem::path default_dress_file();

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_DRESS_STORE_H
