#ifndef CASTLEMIST_EXTRACT_CARRIED_ITEM_H
#define CASTLEMIST_EXTRACT_CARRIED_ITEM_H
/// @file carried_item.h
/// @brief Which parts of a weapon or back item show on a character: one rule for the hands, the back and the belt,
///        in the Ripper, in the game view and in the windows that show a weapon alone.
///
/// One model file can hold a sword in four colors, a bundle as it lies on the ground and as it is held, or a pet
/// with the glider it turns into. The item's own clips say what shows (docs/research/gw2-model-looks.md, "In the
/// hands"): "drawna" in the hand, "stoweda" put away.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "castlemist/extract/clip_visibility.h"

namespace castlemist {

enum class Carry {
    InHand,   ///< the "drawn" clips
    PutAway,  ///< the "stowed" clips: on the back, the belt or a holster
};

/// The moment of its clip an item is carried in: the start.
inline constexpr float kCarryTime = 0.0f;

/// What the name of a "drawn" or "stowed" clip says; nothing for another clip. Large and small letters are the same.
struct CarryName {
    char version = 'a';   ///< "drawnb" is b, "drawn" is a
    int part = 0;         ///< the loop (08) before a clip without a number before the way in or out
};
inline std::optional<CarryName> read_carry_name(std::string_view name, Carry carry) {
    const std::string_view want = carry == Carry::InHand ? "drawn" : "stowed";
    std::string rest(name);
    while (!rest.empty() && rest.back() == ' ') rest.pop_back();   // some lists pad their names
    for (char& c : rest) c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    if (!rest.starts_with(want)) return std::nullopt;
    rest.erase(0, want.size());
    CarryName n;
    if (!rest.empty() && rest[0] >= 'a' && rest[0] <= 'z') n.version = rest[0];
    n.part = rest.ends_with("08") ? 0 : !rest.empty() && rest.back() >= '0' && rest.back() <= '9' ? 2 : 1;
    return n;
}

/// The clip of each version for @p carry, by its letter.
template <class NameOf>
std::map<char, int> carried_versions(size_t clips, NameOf&& name_of, Carry carry) {
    std::map<char, int> out;
    std::map<char, int> parts;
    for (size_t i = 0; i < clips; ++i)
        if (const std::optional<CarryName> n = read_carry_name(name_of(i), carry))
            if (const auto [at, fresh] = parts.try_emplace(n->version, n->part); fresh || n->part < at->second) {
                at->second = n->part;
                out[n->version] = static_cast<int>(i);
            }
    return out;
}

/// The clip an item is carried in, -1 when it has none.
///
/// A file with several versions gives each a letter, "drawna" to "drawnf". Without a choice it is the version the model
/// shows at rest: by day and not by night, and of a red, a green, a blue and a plain sword the plain one ("drawnd"; the
/// colors are the teams of World versus World). When none is as at rest, it is the first.
///
/// A clip's last two digits are its part, as in the emotes: 04 the way in, 08 the loop, 12 the way out ("stoweda04"
/// ends where "stoweda08" starts in 70 of 72 back skins). So the loop, else the clip without digits.
///
/// @p clips are the clips' visibility keys, @p name_of gives a clip's name by index, @p bones the bones the item's
/// parts name (ModelMeshCPU::visBone). @p version is the letter of the version somebody chose (item_versions.h), 0 for
/// none; a letter the file does not have is none.
template <class NameOf>
int carried_clip(const std::vector<extract::ClipVisTracks>& clips, NameOf&& name_of, Carry carry, const std::vector<uint64_t>& bones,
                 char version = 0) {
    const std::map<char, int> versions = carried_versions(clips.size(), name_of, carry);
    if (versions.empty()) return -1;
    if (const auto chosen = versions.find(version); chosen != versions.end()) return chosen->second;
    const int rest = extract::rest_visibility_clip(clips.size(), [&](size_t i) { return std::string(std::string_view(name_of(i))); });
    if (rest >= 0)
        for (const auto& [letter, clip] : versions)
            if (std::all_of(bones.begin(), bones.end(), [&, at = clip](uint64_t b) {
                    return extract::bone_visible_at(clips[static_cast<size_t>(at)], b, kCarryTime) ==
                           extract::bone_visible_at(clips[static_cast<size_t>(rest)], b, kCarryTime);
                }))
                return clip;
    return versions.begin()->second;
}

/// The clip whose start says which parts of a carried item show: carried_clip(), and without one what the model shows at
/// rest. A held clip that hides every part leaves only an effect, so that is the rest too; put away, an item may well
/// be gone. -1: every part, as for a model whose rest hides them all and that has no such clip. A chosen @p version
/// that has a clip only for the other way to carry shows the parts of that one.
template <class NameOf>
int carried_look_clip(const std::vector<extract::ClipVisTracks>& clips, NameOf&& name_of, Carry carry,
                      const std::vector<uint64_t>& bones, char version = 0) {
    const auto shows = [&](int clip) {
        return clip >= 0 && std::any_of(bones.begin(), bones.end(), [&](uint64_t b) {
            return extract::bone_visible_at(clips[static_cast<size_t>(clip)], b, kCarryTime);
        });
    };
    if (version && !carried_versions(clips.size(), name_of, carry).count(version)) {
        const auto other = carried_versions(clips.size(), name_of, carry == Carry::InHand ? Carry::PutAway : Carry::InHand);
        if (const auto it = other.find(version); it != other.end() && shows(it->second)) return it->second;
    }
    const int clip = carried_clip(clips, name_of, carry, bones, version);
    if (clip >= 0 && (carry == Carry::PutAway || shows(clip))) return clip;
    const int rest = extract::rest_visibility_clip(clips.size(), [&](size_t i) { return std::string(std::string_view(name_of(i))); });
    return shows(rest) ? rest : clip;
}

} // namespace castlemist

#endif // CASTLEMIST_EXTRACT_CARRIED_ITEM_H
