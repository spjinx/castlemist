/// @file
/// @brief Which of a file's names a list shows (detail/text_names.h).

#include "detail/text_names.h"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <string_view>

#include <nlohmann/json.hpp>

namespace castlemist::ui {

namespace cmap = castlemist::cmap;

NameChoice choose_name(const std::vector<cmap::ContentRef>& users, const NameLookup& api, const cmap::ContentTextNames& text) {
    enum { kApi, kText, kOtherText, kHiddenText, kNone };
    NameChoice out;
    int best = kNone;
    size_t can_have = 0;
    const auto offer = [&](int rank, const std::string& name, const cmap::ContentRef& r) {
        if (rank >= best || name.empty()) return;
        best = rank;
        out.name = name;
        out.of = r;
    };
    for (const cmap::ContentRef& r : users) {
        if (!cmap::named_kind(r.type) || cmap::minor_kind(r.type)) continue;
        ++can_have;
        if (!cmap::content_kind(r.type)) {
            if (best > kOtherText) offer(kOtherText, text.name(r.type, r.id), r);
            continue;
        }
        if (best == kApi) continue;
        const std::string* n = api(r.type, r.id);
        if (n && !n->empty()) {
            offer(kApi, *n, r);
            continue;
        }
        if (!n && out.unknown.size() < 8) out.unknown.push_back(r);
        const int rank = n ? kHiddenText : kText;
        if (best > rank) offer(rank, text.name(r.type, r.id), r);
    }
    if (best == kApi) out.unknown.clear();
    out.others = can_have ? can_have - 1 : 0;
    return out;
}

size_t minor_others(size_t users, std::span<const cmap::ContentTextNames::FileName> minor) {
    size_t objects = 0;
    for (const auto& n : minor) objects += n.objects;
    const size_t all = std::max(users, objects);
    return all ? all - 1 : 0;
}

std::string profession_suffix(const cmap::ContentProfessions& professions, const cmap::ContentRef& of, const std::string& name,
                              uint32_t file_id) {
    std::string out;
    const uint16_t mask = professions.of(of.type, of.id);
    if (std::popcount(mask) <= 3)
        for (size_t i = 0; i < cmap::kProfessions.size(); ++i)
            if ((mask >> i & 1) && name.find(cmap::kProfessions[i]) == std::string::npos)
                out.append(out.empty() ? " [" : ", ").append(cmap::kProfessions[i]);
    if (!out.empty()) out += ']';
    if (of.type == cmap::kSpecializationType) {
        const cmap::ImageRole role = professions.role(file_id);
        if (role == cmap::ImageRole::Icon) out += ", icon";
        if (role == cmap::ImageRole::Background) out += ", background";
    }
    return out;
}

std::vector<std::pair<uint32_t, std::string>> profession_pictures(const std::string& json) {
    std::vector<std::pair<uint32_t, std::string>> out;
    const auto list = nlohmann::json::parse(json, nullptr, false);
    if (!list.is_array()) return out;
    const auto text = [](const nlohmann::json& o, const char* key) {
        const auto it = o.find(key);
        return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
    };
    for (const auto& p : list) {
        if (!p.is_object()) continue;
        const std::string name = text(p, "name");
        for (const char* key : {"icon", "icon_big"}) {
            const std::string url = text(p, key);   // ".../file/<hash>/156634.png": the file id
            const size_t slash = url.rfind('/');
            const uint32_t file = slash == std::string::npos ? 0 : static_cast<uint32_t>(std::strtoul(url.c_str() + slash + 1, nullptr, 10));
            if (file && !name.empty()) out.emplace_back(file, name);
        }
    }
    return out;
}

uint32_t api_list_number(const std::string& api_id) {
    uint32_t n = 2166136261u;   // FNV-1a
    for (const char c : api_id) n = (n ^ static_cast<uint8_t>(c >= 'a' && c <= 'z' ? c - 32 : c)) * 16777619u;
    return n;
}

std::vector<std::pair<uint32_t, std::string>> api_list_names(const std::string& json) {
    std::vector<std::pair<uint32_t, std::string>> out;
    const auto list = nlohmann::json::parse(json, nullptr, false);
    if (!list.is_array()) return out;
    for (const auto& o : list) {
        if (!o.is_object() || !o.contains("id") || !o.contains("name") || !o["name"].is_string()) continue;
        std::string name = o["name"].get<std::string>();
        if (name.empty()) continue;
        if (o["id"].is_number_unsigned()) out.emplace_back(o["id"].get<uint32_t>(), std::move(name));
        else if (o["id"].is_string()) out.emplace_back(api_list_number(o["id"].get<std::string>()), std::move(name));
    }
    return out;
}

bool gadget_query(const std::wstring& key) { return key == L"gadget" || key == L"gadgets"; }

ProfessionQuery profession_query(const std::wstring& key) {
    ProfessionQuery q;
    const auto stop = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'[' || c == L']' || c == L','; };
    for (size_t i = 0; i < key.size();) {
        if (stop(key[i])) {
            ++i;
            continue;
        }
        const size_t from = i;
        while (i < key.size() && !stop(key[i])) ++i;
        const std::wstring_view word = std::wstring_view(key).substr(from, i - from);
        bool is_profession = false;
        for (size_t p = 0; p < cmap::kProfessions.size(); ++p) {
            const std::string_view name = cmap::kProfessions[p];
            if (std::equal(word.begin(), word.end(), name.begin(), name.end(), [](wchar_t a, char b) { return a == (b | 0x20); })) {
                q.mask |= static_cast<uint16_t>(1u << p);
                is_profession = true;
            }
        }
        if (is_profession) continue;
        if (!q.rest.empty()) q.rest += L' ';
        q.rest += word;
    }
    return q;
}

} // namespace castlemist::ui
