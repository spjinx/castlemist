/// @file
/// @brief Names and pictures of a build's parts (castlemist/format/build_names.h).

#include "castlemist/format/build_names.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

namespace castlemist::build {

const Named& Names::of(const std::unordered_map<uint32_t, Named>& all, uint32_t id) {
    static const Named none;
    const auto it = all.find(id);
    return it == all.end() ? none : it->second;
}

Names read_names(const Book& book, cmap::GameTexts& texts) {
    Names out;
    // In the order of their numbers: neighbours share a file.
    struct Ask {
        uint32_t text;
        const char* kind;
        uint32_t id;
        Named* to;
        bool name, whole;   ///< a name; a description that is wanted, not only whether it reads
    };
    std::vector<Ask> asks;
    const auto add = [&](const char* kind, uint32_t id, Named& to, uint32_t name, uint32_t about, bool whole) {
        asks.push_back({name, kind, id, &to, true, true});
        if (about) asks.push_back({about, kind, id, &to, false, whole});
    };
    // First every row, so that none moves any more.
    for (const auto& [id, s] : book.skill_at) out.skills[id].icon = s.icon;
    for (const auto& [id, s] : book.trait_at) out.traits[id].icon = s.icon;
    for (const Spec& s : book.specs) out.specs[s.id].icon = s.icon;
    for (const Pet& p : book.pets) out.pets[p.id].icon = p.icon;
    for (const auto& [id, s] : book.skill_at) add("Skill ", id, out.skills[id], s.name_text, s.about_text, false);
    for (const auto& [id, s] : book.trait_at) add("Trait ", id, out.traits[id], s.name_text, s.about_text, false);
    for (const Spec& s : book.specs) add("Specialization ", s.id, out.specs[s.id], s.name_text, s.about_text, true);
    for (const Pet& p : book.pets) add("Pet ", p.id, out.pets[p.id], p.name_text, p.about_text, true);
    std::ranges::sort(asks, {}, &Ask::text);
    for (const Ask& a : asks) {
        cmap::GameText t = texts.read(a.text);
        if (a.name) a.to->name = t.text.empty() ? a.kind + std::to_string(a.id) : std::move(t.text);
        else if (t.locked) a.to->text_locked = true;
        else if (a.whole) a.to->about = std::move(t.text);
    }
    return out;
}

ProfessionPictures profession_pictures(uint8_t profession) {
    // The files the web API's icon and icon_big are, by a build's numbers.
    static constexpr ProfessionPictures kFiles[] = {{156634, 156633}, {156643, 156642}, {156632, 156631}, {156640, 156639}, {156641, 103581},
                                                    {156630, 156629}, {156636, 156635}, {156638, 156637}, {961390, 965717}};
    return profession >= 1 && profession <= std::size(kFiles) ? kFiles[profession - 1] : ProfessionPictures{};
}

std::unordered_map<uint32_t, std::string> read_web_texts(const std::string& json) {
    std::unordered_map<uint32_t, std::string> out;
    const auto j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_array()) return out;
    for (const auto& one : j) {
        if (!one.is_object()) continue;
        const auto id = one.find("id"), words = one.find("description");
        if (id == one.end() || !id->is_number_unsigned() || words == one.end() || !words->is_string()) continue;
        if (std::string text = cmap::clean_game_text(words->get<std::string>()); !text.empty()) out.emplace(id->get<uint32_t>(), std::move(text));
    }
    return out;
}

} // namespace castlemist::build
