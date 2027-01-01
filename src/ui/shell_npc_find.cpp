/// @file
/// @brief The NPC window's search (castlemist/ui/shell_npc_find.h).

#include "castlemist/ui/shell_npc_find.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_text_names.h"

#include <algorithm>
#include <charconv>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace castlemist::ui::shell {
namespace {

constexpr uint64_t kScene = 1ull << 32;   // above every textId
constexpr uint64_t kSkillName = 1ull << 33;

std::wstring wide(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(std::max(n, 0)), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

// Bytes that sort the way a dictionary does, any case ("Älteste" beside "Alte").
std::string sort_key(const std::string& utf8) {
    const std::wstring w = wide(utf8);
    constexpr DWORD kFlags = LCMAP_SORTKEY | NORM_IGNORECASE;
    const int n = w.empty() ? 0 : LCMapStringEx(LOCALE_NAME_INVARIANT, kFlags, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr, 0);
    std::string key(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) LCMapStringEx(LOCALE_NAME_INVARIANT, kFlags, w.data(), static_cast<int>(w.size()), reinterpret_cast<LPWSTR>(key.data()), n, nullptr, nullptr, 0);
    return key;
}

std::string trimmed(const std::string& s) {
    const size_t from = s.find_first_not_of(" \t\r\n");
    return from == std::string::npos ? std::string() : s.substr(from, s.find_last_not_of(" \t\r\n") - from + 1);
}

// Calls fn(piece) for each piece of @p text that has @p needle in it. The pieces end at @p ends.
template <class Fn>
void each_hit(const std::string& text, const std::vector<uint32_t>& ends, const std::string& needle, Fn&& fn) {
    for (size_t at = 0; (at = text.find(needle, at)) != std::string::npos;) {
        const auto end = std::upper_bound(ends.begin(), ends.end(), static_cast<uint32_t>(at));
        if (end == ends.end()) return;
        fn(static_cast<uint32_t>(end - ends.begin()));
        at = *end;
    }
}

} // namespace

std::string npc_utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::string npc_fold(std::string_view utf8) {
    if (std::all_of(utf8.begin(), utf8.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; })) {
        std::string out(utf8);
        for (char& c : out)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c | 0x20);
        return out;
    }
    std::wstring w = wide(utf8);
    CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return npc_utf8(w);
}

bool npc_has(const std::wstring& words, const std::string& query) {
    const std::string needle = npc_fold(trimmed(query));
    return !needle.empty() && !words.empty() && npc_fold(npc_utf8(words)).find(needle) != std::string::npos;
}

std::string npc_family_name(const npc::CreatureFamily& family, const NpcWords* words) {
    if (const NpcText* t = words ? words->find(family.name_text) : nullptr; t && !t->locked)
        // The game's writers left "(new string)" where a word was still to come.
        if (std::string word = cmap::clean_text_name(npc_utf8(t->text)); !word.empty() && word != "(new string)") return word;
    return family.code_name == "None" ? std::string() : family.code_name;
}

std::string npc_skill_name(const npc::CreatureBook& book, uint32_t skill, const NpcWords* words, bool& named) {
    named = false;
    const npc::SkillFacts* facts = book.skill(skill);
    const NpcText* t = facts && words ? words->find(facts->name_text) : nullptr;
    if (!t) return {};
    if (t->locked) return "Locked (text " + std::to_string(facts->name_text) + ")";
    std::string word = cmap::clean_text_name(npc_utf8(t->text));
    named = !word.empty();
    return word;
}

NpcFinder::NpcFinder(const Source& source) : catalogue_(source.catalogue), facts_(source.facts), book_(source.book) {
    if (!catalogue_) return;
    std::vector<std::string> families;
    if (book_)
        for (const npc::CreatureFamily& f : book_->families) families.push_back(npc_family_name(f, source.words.get()));
    std::vector<std::string> keys;
    std::vector<Row> rows;
    rows.reserve(catalogue_->npcs.size());
    keys.reserve(catalogue_->npcs.size());
    std::unordered_map<uint32_t, std::string> looks;   // many NPCs share a model
    for (const npc::NpcRecord& n : catalogue_->npcs) {
        Row r;
        r.npc = &n;
        r.fact = facts_ ? facts_->find(n.id) : nullptr;
        r.creature = book_ ? book_->find(n.id) : nullptr;
        if (r.creature && r.creature->family >= 0) r.family = families[static_cast<size_t>(r.creature->family)];
        bool locked = false;
        std::string game;
        if (const NpcText* text = source.words && r.fact ? source.words->find(r.fact->name_text) : nullptr) {
            locked = text->locked;
            game = cmap::clean_text_name(npc_utf8(text->text));
        } else if (!source.words && source.game_name) {
            game = source.game_name(n.id);
        }
        if (!game.empty()) r.name = std::move(game), r.named = NpcNamed::Game;
        else if (!n.name.empty() && !cmap::is_missing_text(n.name)) r.name = n.name, r.named = NpcNamed::Online;
        else if (locked) r.name = "Locked (text " + std::to_string(r.fact->name_text) + ")", r.named = NpcNamed::Locked;
        else if (n.minipet) r.name = "(mini " + std::to_string(n.minipet) + ")", r.named = NpcNamed::Mini;
        named_ += r.has_name();
        locked_ += r.named == NpcNamed::Locked;
        if (n.model && source.looks_like) {
            const auto [it, fresh] = looks.try_emplace(n.model);
            if (fresh) it->second = source.looks_like(n.model);
            r.looks = it->second;
        }
        keys.push_back(r.has_name() ? sort_key(r.name) : std::string());
        rows.push_back(std::move(r));
    }
    // Named first, by name; the catalogue is by number, and a stable sort keeps that for the rest.
    std::vector<uint32_t> order(rows.size());
    for (uint32_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        if (rows[a].has_name() != rows[b].has_name()) return rows[a].has_name();
        return keys[a] < keys[b];
    });
    rows_.reserve(rows.size());
    for (uint32_t i : order) rows_.push_back(std::move(rows[i]));

    std::unordered_map<uint32_t, std::string> skills;
    const auto skill = [&](uint32_t id) -> const std::string& {
        const auto [it, fresh] = skills.try_emplace(id);
        if (fresh) it->second = source.skill_name(id);
        return it->second;
    };
    std::vector<std::pair<uint64_t, uint32_t>> lines;   // {text or scene, row}
    find_end_.reserve(rows_.size());
    for (uint32_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        const npc::NpcRecord& n = *r.npc;
        std::string words = std::to_string(n.id) + '\t' + std::to_string(n.model);
        for (const std::string* s : {&n.codename, &n.race, &n.name, &r.looks, &r.family})
            if (!s->empty()) words += '\t' + *s;
        if (r.named == NpcNamed::Game) words += '\t' + r.name;
        if (r.creature)
            for (const npc::CreatureSkill& s : book_->skills_of(*r.creature)) lines.emplace_back(kSkillName | s.skill, i);
        else if (source.skill_name)
            for (uint32_t id : n.skills)
                if (const std::string& s = skill(id); !s.empty()) words += '\t' + s;
        for (char& c : words)
            if (c == '\n') c = ' ';
        find_ += npc_fold(words) + '\n';
        find_end_.push_back(static_cast<uint32_t>(find_.size()));

        const auto number = [&](uint32_t v) {
            if (v) numbers_.emplace_back(v, i);
        };
        number(n.sound_script);
        for (const npc::Weapon& w : n.weapons) number(w.model);
        if (source.files)
            for (uint32_t f : source.files(n.id)) number(f);
        if (r.fact) {
            number(r.fact->name_text);
            number(r.fact->about_text);
            if (r.fact->about_text) lines.emplace_back(r.fact->about_text, i);
            for (uint32_t f : r.fact->scenes) {
                number(f);
                lines.emplace_back(kScene | f, i);
            }
            for (uint32_t t : r.fact->lines) {
                number(t);
                lines.emplace_back(t, i);
            }
        }
    }
    std::sort(numbers_.begin(), numbers_.end());
    numbers_.erase(std::unique(numbers_.begin(), numbers_.end()), numbers_.end());

    std::sort(lines.begin(), lines.end());
    for (const auto& [text, row] : lines) {
        if (!source.words) break;
        if (said_text_.empty() || said_text_.back() != text) {
            std::wstring words;
            if (text & kSkillName) {
                const auto id = static_cast<uint32_t>(text);
                bool named = false;
                std::string name = npc_skill_name(*book_, id, source.words.get(), named);
                if (!named) name = source.skill_name ? source.skill_name(id) : std::string();
                words = wide(name);
            } else if (text & kScene) {
                if (const auto s = source.words->scenes.find(static_cast<uint32_t>(text)); s != source.words->scenes.end())
                    for (const NpcSceneLine& l : s->second) words += (words.empty() ? L"" : L"\t") + l.text;
            } else if (const NpcText* t = source.words->find(static_cast<uint32_t>(text)); t && !t->locked) {
                words = t->text;
            }
            if (words.empty()) continue;
            std::string s = npc_fold(npc_utf8(words));
            for (char& c : s)
                if (c == '\n' || c == '\r') c = ' ';
            said_ += s + '\n';
            said_end_.push_back(static_cast<uint32_t>(said_.size()));
            said_text_.push_back(text);
        }
        says_.emplace_back(static_cast<uint32_t>(said_text_.size() - 1), row);
    }
}

std::vector<uint32_t> NpcFinder::find(const NpcQuery& asked) const {
    const std::string& query = asked.text;
    std::vector<uint32_t> out;
    std::string needle = npc_fold(trimmed(query));
    uint32_t number = 0, own = 0;
    bool whole = false;
    if (needle.starts_with("[&")) {   // a chat link: only a text's (header 3) can lead to an NPC
        const chat::Decoded link = chat::decode(trimmed(query));
        if (!link.ok || link.header != 3) return out;
        number = static_cast<uint32_t>(link.primary_id);
        whole = true;
    } else if (!needle.empty()) {
        const auto parsed = std::from_chars(needle.data(), needle.data() + needle.size(), number);
        if (parsed.ec != std::errc{} || parsed.ptr != needle.data() + needle.size()) number = 0;
        own = number;
    }
    std::vector<uint8_t> hit(rows_.size(), needle.empty() ? 1 : 0);
    if (!whole && !needle.empty()) {
        std::replace(needle.begin(), needle.end(), '\n', ' ');
        each_hit(find_, find_end_, needle, [&](uint32_t row) { hit[row] = 1; });
        each_hit(said_, said_end_, needle, [&](uint32_t line) {
            for (auto it = std::lower_bound(says_.begin(), says_.end(), std::pair<uint32_t, uint32_t>(line, 0)); it != says_.end() && it->first == line; ++it)
                hit[it->second] = 1;
        });
    }
    if (number)
        for (auto it = std::lower_bound(numbers_.begin(), numbers_.end(), std::pair<uint32_t, uint32_t>(number, 0)); it != numbers_.end() && it->first == number; ++it)
            hit[it->second] = 1;
    size_t first = 0;
    for (uint32_t i = 0; i < rows_.size(); ++i) {
        const Row& r = rows_[i];
        if (!hit[i] || (asked.named_only && !r.has_name()) || (asked.has_skills && !r.skills()) || (asked.has_model && !r.has_model())) continue;
        if (asked.rank >= 0 && (!r.creature || static_cast<int>(r.creature->rank) != asked.rank)) continue;
        if (own && rows_[i].npc->id == own) out.insert(out.begin() + static_cast<ptrdiff_t>(first++), i);
        else out.push_back(i);
    }
    return out;
}

bool NpcFinder::says(uint32_t text, const std::string& query) const {
    const std::string needle = npc_fold(trimmed(query));
    const auto it = std::lower_bound(said_text_.begin(), said_text_.end(), uint64_t(text));
    if (needle.empty() || it == said_text_.end() || *it != text) return false;
    const size_t at = static_cast<size_t>(it - said_text_.begin());
    const size_t from = at ? said_end_[at - 1] : 0;
    return std::string_view(said_).substr(from, said_end_[at] - from).find(needle) != std::string_view::npos;
}

bool NpcFinder::named_by(uint32_t row, const std::string& query) const {
    const std::string needle = npc_fold(trimmed(query));
    if (needle.empty() || row >= rows_.size()) return false;
    const size_t from = row ? find_end_[row - 1] : 0;
    return std::string_view(find_).substr(from, find_end_[row] - from).find(needle) != std::string_view::npos;
}

} // namespace castlemist::ui::shell
