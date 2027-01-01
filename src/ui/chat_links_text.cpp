/// @file
/// @brief All chat links without its window: what is typed, the names and the list (castlemist/ui/shell_chat_links.h).

#include "castlemist/ui/shell_chat_links.h"

#include "detail/link_words.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {

using chat::LinkList;
using chat::LinkMark;
using chat::LinkRow;
using namespace link_words;

namespace {

// "CraftingMaterial" -> "crafting material".
std::string spaced(const char* name) {
    std::string out;
    for (const char* p = name; p && *p; ++p) {
        const bool big = *p >= 'A' && *p <= 'Z';
        if (big && p != name) out += ' ';
        out += big ? static_cast<char>(*p + 32) : *p;
    }
    return out;
}

std::string capital(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

} // namespace

LinkSearch parse_link_search(const std::string& typed) {
    LinkSearch s;
    const std::string text = trimmed(typed);
    if (text.empty()) return s;
    if (text.starts_with("[&") || text.starts_with("&")) {
        s.link = chat::decode(text);
        const chat::Decoded& d = s.link;
        s.kind = d.ok ? chat::link_kind_of_header(d.header) : -1;
        s.by = s.kind >= 0 ? LinkSearch::By::Link : LinkSearch::By::OtherLink;
        s.id = d.primary_id;
        if (s.by == LinkSearch::By::OtherLink && d.ok) s.other = d.type;
        if (const auto item = chat::item_of(d)) s.item = *item;
        return s;
    }
    if (const auto id = number(text)) {
        s.by = LinkSearch::By::Id;
        s.id = *id;
        s.words = {text};
        return s;
    }
    s.by = LinkSearch::By::Words;
    const std::string low = lower(text);
    for (size_t at = 0; at < low.size();) {
        const size_t from = low.find_first_not_of(" \t\r\n", at);
        if (from == std::string::npos) break;
        at = std::min(low.find_first_of(" \t\r\n", from), low.size());
        s.words.push_back(low.substr(from, at - from));
    }
    return s;
}

std::shared_ptr<const NamedLinks> name_links(std::shared_ptr<const LinkList> list, std::vector<std::string> names,
                                             const std::unordered_map<uint32_t, std::string>& maps, const std::atomic<bool>* stop) {
    auto out = std::make_shared<NamedLinks>();
    const std::vector<LinkRow>& rows = list->rows();
    names.resize(rows.size());
    out->marks.resize(rows.size());
    out->key_at.reserve(rows.size() + 1);
    out->by_name.resize(rows.size());
    std::vector<uint32_t> name_end;   // where each name ends in keys: what follows is only for the search
    name_end.reserve(rows.size());
    for (size_t i = 0; i < rows.size(); ++i) {
        if (stop && *stop) return nullptr;
        const LinkRow& r = rows[i];
        out->marks[i] = static_cast<uint8_t>(LinkList::mark(r, names[i]));
        out->key_at.push_back(static_cast<uint32_t>(out->keys.size()));
        out->keys += lower(names[i]);
        name_end.push_back(static_cast<uint32_t>(out->keys.size()));
        if (r.kind == chat::kMapPointLinks) {
            if (const char* what = chat::map_point_name(r.what)) out->keys += '\n' + lower(what);
            if (const auto map = maps.find(r.target); map != maps.end()) out->keys += '\n' + lower(map->second);
        }
        out->by_name[i] = static_cast<uint32_t>(i);
    }
    out->key_at.push_back(static_cast<uint32_t>(out->keys.size()));
    const auto name = [&](uint32_t i) { return std::string_view(out->keys).substr(out->key_at[i], name_end[i] - out->key_at[i]); };
    std::stable_sort(out->by_name.begin(), out->by_name.end(), [&](uint32_t a, uint32_t b) {
        const std::string_view x = name(a), y = name(b);
        if (x.empty() || y.empty()) return !x.empty() && y.empty();
        return x < y;
    });
    out->list = std::move(list);
    out->names = std::move(names);
    return out;
}

LinkView view_links(const NamedLinks& links, const LinkQuery& q) {
    LinkView out;
    const std::vector<LinkRow>& rows = links.list->rows();
    using By = LinkSearch::By;
    if (q.search.by == By::OtherLink) return out;
    if (q.search.by == By::Link) {   // that one, whatever kind and mark are picked
        if (const int row = links.list->find(static_cast<size_t>(q.search.kind), q.search.id); row >= 0) {
            out.rows.push_back(static_cast<uint32_t>(row));
            out.kinds[static_cast<size_t>(q.search.kind)] = out.marks[links.marks[static_cast<size_t>(row)]] = 1;
            out.all_kinds = out.all_marks = 1;
        }
        return out;
    }
    const auto found = [&](uint32_t i) {
        if (q.search.by == By::Nothing) return true;
        if (q.search.by == By::Id && rows[i].id == q.search.id) return true;
        const std::string_view key = links.key(i);
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return key.find(w) != std::string_view::npos; });
    };
    const auto take = [&](uint32_t i) {
        const bool kind = q.kind < 0 || rows[i].kind == q.kind, mark = q.mark < 0 || links.marks[i] == q.mark;
        if ((!kind && !mark) || !found(i)) return;
        if (mark) ++out.kinds[rows[i].kind], ++out.all_kinds;
        if (kind) ++out.marks[links.marks[i]], ++out.all_marks;
        if (kind && mark) out.rows.push_back(i);
    };
    if (q.column == LinkColumn::Name)
        for (uint32_t i : links.by_name) take(i);
    else
        for (uint32_t i = 0; i < rows.size(); ++i) take(i);
    if (q.column == LinkColumn::Users)
        std::ranges::stable_sort(out.rows, [&](uint32_t a, uint32_t b) { return rows[a].users < rows[b].users; });
    if (!q.ascending) std::ranges::reverse(out.rows);
    if (q.column == LinkColumn::Name && !q.ascending)   // those without a name stay last
        std::ranges::stable_partition(out.rows, [&](uint32_t i) { return !links.names[i].empty(); });
    if (q.search.by == By::Id)   // the ids themselves before the names with that number in them
        std::ranges::stable_partition(out.rows, [&](uint32_t i) { return rows[i].id == q.search.id; });
    return out;
}

std::string item_facts(const LinkRow& row) {
    if (row.kind != chat::kItemLinks) return {};
    std::string out = spaced(cschema::to_string(static_cast<cschema::ItemType>(row.what)));
    if (out == "gathering") out = "gathering tool";
    if (const char* rarity = cschema::to_string(static_cast<cschema::ItemRarity>(row.rarity)))
        out = lower(rarity) + " " + (out.empty() ? "item" : out);
    if (row.level && !out.empty()) out += ", level " + std::to_string(row.level);
    return capital(out);
}

std::string skin_facts_text(const cmap::SkinFacts& f) {
    static constexpr const char* kArmor[] = {"coat", "leggings", "gloves", "helm", "breather", "boots", "shoulders"};
    static constexpr const char* kWeapon[] = {"Sword", "Hammer", "Longbow", "Short bow", "Axe", "Dagger", "Greatsword", "Mace", "Pistol",
                                              nullptr, "Rifle", "Scepter", "Staff", "Focus", "Torch", "Warhorn", "Shield", "Bundle",
                                              "Bundle", "Spear", "Harpoon gun", "Trident"};
    static constexpr const char* kWeight[] = {"clothing", "light", "medium", "heavy"};
    using F = cmap::SkinFacts;
    if (f.type == F::kBack) return "Back item";
    if (f.type == F::kTool) return "Gathering tool";
    if (f.type == F::kWeapon) return f.part < std::size(kWeapon) && kWeapon[f.part] ? kWeapon[f.part] : "Weapon";
    if (f.type != F::kArmor || f.part >= std::size(kArmor)) return {};
    if (f.weight == 0) return capital(std::string(kArmor[f.part]) + ", for any class");
    return capital((f.weight < std::size(kWeight) ? std::string(kWeight[f.weight]) + " " : std::string()) + kArmor[f.part]);
}

} // namespace castlemist::ui::shell
