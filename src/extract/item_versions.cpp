/// @file
/// @brief The versions of a weapon that one model file holds (castlemist/extract/item_versions.h).

#include "castlemist/extract/item_versions.h"

#include "castlemist/extract/carried_item.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <string_view>
#include <utility>

namespace castlemist::extract {
namespace {

enum Called { kRed, kGreen, kBlue, kPlain, kDay, kNight };
constexpr const char* kShown[] = {"Red", "Green", "Blue", "Plain", "Day", "Night"};
constexpr std::string_view kWords[] = {"red", "green", "blue", "base", "day", "night"};
constexpr size_t kLongest = 12;   // a name in the file has at most 12 letters: "greatswordre"

/// What a bone is called after: "swordred", "red", "nighthammer", "greatswordgr".
std::optional<Called> called(uint64_t bone) {
    std::string name = model::labelName64(bone);
    while (!name.empty() && (name.back() == ' ' || (name.back() >= '0' && name.back() <= '9'))) name.pop_back();
    for (size_t i = 0; i < std::size(kWords); ++i)
        if (name.starts_with(kWords[i]) || name.ends_with(kWords[i])) return static_cast<Called>(i);
    if (name.size() == kLongest)
        for (size_t i = 0; i < std::size(kWords); ++i)
            for (size_t cut = kWords[i].size() - 1; cut >= 2; --cut)
                if (name.ends_with(kWords[i].substr(0, cut))) return static_cast<Called>(i);
    return std::nullopt;
}

} // namespace

std::vector<ItemVersion> item_versions(const std::vector<ClipVisTracks>& clips, const std::vector<std::string>& names,
                                       const std::vector<uint64_t>& bones) {
    const auto name_of = [&](size_t i) { return std::string_view(names[i]); };
    if (clips.size() != names.size()) return {};
    Carry carry = Carry::InHand;
    std::map<char, int> all = carried_versions(clips.size(), name_of, carry);
    if (all.empty()) all = carried_versions(clips.size(), name_of, carry = Carry::PutAway);
    if (all.size() < 2) return {};

    using Shown = std::vector<bool>;   // by bone
    const auto shown = [&](int clip) {
        Shown s(bones.size());
        for (size_t i = 0; i < bones.size(); ++i) s[i] = bone_visible_at(clips[static_cast<size_t>(clip)], bones[i], kCarryTime);
        return s;
    };
    const Shown first = shown(carried_clip(clips, name_of, carry, bones));
    std::vector<std::pair<char, Shown>> found;
    for (const auto& [letter, clip] : all) {
        Shown s = shown(clip);
        if (std::find(s.begin(), s.end(), true) == s.end()) continue;
        if (std::any_of(found.begin(), found.end(), [&](const auto& f) { return f.second == s; })) continue;
        found.emplace_back(letter, std::move(s));
    }
    if (found.size() < 2) return {};
    std::stable_partition(found.begin(), found.end(), [&](const auto& f) { return f.second == first; });

    // One word for all parts that not every version has.
    std::vector<std::optional<Called>> words;
    for (const auto& [letter, parts] : found) {
        std::set<Called> said;
        for (size_t i = 0; i < bones.size(); ++i)
            if (parts[i] && !std::all_of(found.begin(), found.end(), [&](const auto& f) { return f.second[i]; }))
                if (const auto w = called(bones[i])) said.insert(*w);
        words.push_back(said.size() == 1 ? std::optional(*said.begin()) : std::nullopt);
    }
    if (words.size() == 2 && words[0].has_value() != words[1].has_value()) {
        const Called one = *(words[0] ? words[0] : words[1]);
        if (one == kDay || one == kNight) (words[0] ? words[1] : words[0]) = one == kDay ? kNight : kDay;
    }
    const auto time = [](const std::optional<Called>& w) { return w == kDay || w == kNight; };
    const bool named = std::all_of(words.begin(), words.end(), [&](const auto& w) { return w && time(w) == time(words[0]); }) &&
                       std::set(words.begin(), words.end()).size() == words.size();

    std::vector<ItemVersion> out;
    for (size_t i = 0; i < found.size(); ++i)
        out.push_back({found[i].first, named ? kShown[*words[i]] : "Version " + std::to_string(i + 1)});
    return out;
}

} // namespace castlemist::extract
