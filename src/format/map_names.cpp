/// @file
/// @brief Map names from the archive (castlemist/format/map_names.h).

#include "castlemist/format/map_names.h"

#include "castlemist/core/packfile.h"
#include "castlemist/format/map_metadata.h"
#include "castlemist/format/strs_keys.h"

#include <windows.h>

#include <algorithm>
#include <charconv>
#include <map>
#include <string_view>

namespace castlemist::format {
namespace {

constexpr std::string_view kHeader = "castlemist map names 1\t";
constexpr std::string_view kFooter = "end\t";

/// Two maps whose name texts are known: Queensdale and Lion's Arch. When the field at that
/// offset has neither, the record's layout moved.
constexpr struct { uint32_t map_id, name_text; } kAnchors[] = {{15, 28682}, {50, 18856}};

bool all_digits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/// Tabs and line ends would break the text file's rows.
std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\t' || c == '\n' || c == '\r') c = ' ';
    return s;
}

bool number(std::string_view s, uint32_t& out) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
    return r.ec == std::errc() && r.ptr == s.data() + s.size();
}

/// French, German and Spanish texts carry grammar marks the game resolves: "[F]Punition"
/// (the word's gender), "Pousse[s] sauvage" (an ending), "Gladiator[f:"Gladiatorin"]"
/// (another form). A map list shows the plain form. Anything else in brackets stays.
std::string without_grammar(const std::string& s) {
    const auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '[') {
            size_t at = i + 1;
            while (at < s.size() && letter(s[at])) ++at;
            const size_t letters = at - (i + 1);
            if (letters && letters <= 2 && at < s.size()) {
                if (s[at] == ']') {
                    i = at + 1;
                    continue;
                }
                if (const size_t end = s.compare(at, 2, ":\"") == 0 ? s.find("\"]", at + 2) : std::string::npos; end != std::string::npos) {
                    i = end + 2;
                    continue;
                }
            }
        }
        out += s[i++];
    }
    return out;
}

const std::string kNone;

} // namespace

int map_type_rank(uint32_t type) {
    switch (type) {
    case 5: return 0;                                        // Public
    case 16: return 1;                                       // Public, the other kind
    case 9: case 10: case 11: case 12: case 14: case 15: return 2;   // World versus World
    case 2: return 3;                                        // PvP
    case 7: return 4;                                        // Tutorial
    case 4: return 5;                                        // Instance
    default: return 6;
    }
}

uint32_t TextManifest::file_of(uint32_t text_id, uint32_t language) const {
    if (!per_file || language >= languages.size()) return 0;
    const std::vector<uint32_t>& files = languages[language];
    const uint32_t at = text_id / per_file;
    return at < files.size() ? files[at] : 0;
}

TextManifest read_text_manifest(const std::vector<uint8_t>& bytes) {
    TextManifest out;
    core::PackfileReader r;
    size_t root = 0;
    if (!core::open_chunk(bytes, "txtm", r, root)) return out;
    const size_t entry = r.array_ptr_size(), pointer = static_cast<size_t>(r.pointer_size());
    // An array's elements must lie inside the file: compared by division, so nothing wraps.
    const auto fits = [&](size_t first, uint32_t count, size_t each) {
        return first <= bytes.size() && count <= (bytes.size() - first) / each;
    };
    size_t langs = 0;
    const uint32_t count = r.array(root + 4, langs);
    if (!fits(langs, count, entry) || count > 64) return out;
    std::vector<std::vector<uint32_t>> languages(count);
    for (uint32_t l = 0; l < count; ++l) {
        size_t files = 0;
        const uint32_t n = r.array(langs + l * entry, files);
        if (n && !fits(files, n, pointer)) return out;
        for (uint32_t i = 0; i < n; ++i) languages[l].push_back(r.fileref(files + i * pointer));
    }
    out.per_file = r.u32(root);
    out.languages = std::move(languages);
    return out;
}

std::string clean_map_name(const std::string& text) {
    const std::string stored = without_grammar(text);
    std::string s;
    // "%str1%", "%num2%": filled in by the game.
    for (size_t i = 0; i < stored.size();) {
        if (stored[i] == '%') {
            size_t end = i + 1;
            while (end < stored.size() && ((stored[end] >= 'a' && stored[end] <= 'z') || (stored[end] >= '0' && stored[end] <= '9'))) ++end;
            if (end > i + 1 && end < stored.size() && stored[end] == '%') {
                i = end + 1;
                continue;
            }
        }
        s += stored[i++];
    }
    const bool cut = s.size() != stored.size();
    if (cut)
        for (size_t at; (at = s.find("()")) != std::string::npos;) s.erase(at, 2);
    const auto blank = [cut](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || (cut && c == '-'); };
    size_t from = 0, to = s.size();
    while (from < to && blank(s[from])) ++from;
    while (to > from && blank(s[to - 1])) --to;
    s = s.substr(from, to - from);
    if (s == "[null]") return {};
    if (s.size() > 4 && s.starts_with("((") && s.ends_with("))") && all_digits(std::string_view(s).substr(2, s.size() - 4))) return {};
    return s;
}

MapNames::MapNames(std::vector<MapName> maps) : maps_(std::move(maps)) {
    std::stable_sort(maps_.begin(), maps_.end(), [](const MapName& a, const MapName& b) { return a.map_id < b.map_id; });
    for (const MapName& m : maps_)
        if (m.file_id) by_file_[m.file_id].push_back(&m);
    for (auto& [file, list] : by_file_) {
        std::stable_sort(list.begin(), list.end(), [](const MapName* a, const MapName* b) {
            if (a->name.empty() != b->name.empty()) return b->name.empty();
            if (a->file_id == kContentPlaceholderMapFile) return false;   // no map is more its own than another: by id
            return map_type_rank(a->type) < map_type_rank(b->type);
        });
        files_.push_back(file);
        if (const std::string& n = file_name(file); !n.empty()) ++files_called_[n];
    }
    std::sort(files_.begin(), files_.end());
}

const MapName* MapNames::by_id(uint32_t map_id) const {
    const auto it = std::lower_bound(maps_.begin(), maps_.end(), map_id,
                                     [](const MapName& m, uint32_t id) { return m.map_id < id; });
    return it != maps_.end() && it->map_id == map_id ? &*it : nullptr;
}

const std::vector<const MapName*>& MapNames::by_file(uint32_t file_id) const {
    static const std::vector<const MapName*> none;
    const auto it = by_file_.find(file_id);
    return it == by_file_.end() ? none : it->second;
}

const std::string& MapNames::file_name(uint32_t file_id) const {
    const auto& maps = by_file(file_id);
    return maps.empty() || file_id == kContentPlaceholderMapFile ? kNone : maps.front()->name;
}

std::string MapNames::file_label(uint32_t file_id) const {
    if (file_id == kContentPlaceholderMapFile && !by_file(file_id).empty()) return by_file(file_id).front()->name;
    const std::string& name = file_name(file_id);
    if (name.empty()) return {};
    const auto same = files_called_.find(name);
    if (same == files_called_.end() || same->second < 2) return name;
    return name + " \xC2\xB7 map " + std::to_string(by_file(file_id).front()->map_id);
}

const std::string& MapNames::file_codename(uint32_t file_id) const {
    const auto& maps = by_file(file_id);
    return maps.empty() ? kNone : maps.front()->codename;
}

std::string map_id_and_type(const MapName& m) {
    const char* type = m.type <= 0xff ? map_type_name(static_cast<uint8_t>(m.type)) : "";
    std::string s = "map " + std::to_string(m.map_id);
    if (*type) return s + ", " + type;
    return m.type < 0xff ? s + ", type " + std::to_string(m.type) : s;
}

std::string map_folder_name(const MapNames& names, uint32_t file_id) {
    std::string s = "map_" + std::to_string(file_id), word;
    for (const char c : names.file_name(file_id)) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) word += c;
        else if (c != '\'' && !word.empty() && word.back() != '_') word += '_';
        if (word.size() == 40) break;   // export paths are long already
    }
    while (!word.empty() && word.back() == '_') word.pop_back();
    return word.empty() ? s : s + "_" + word;
}

MapNames name_maps(const ContentMapDirectory& directory, const TextManifest& texts, uint32_t language,
                   const std::function<std::vector<uint8_t>(uint32_t file_id)>& text_file, std::string* error) {
    const auto failed = [&](const char* why) {
        if (error) *error = why;
        return MapNames();
    };
    if (directory.maps().empty()) return failed("the content database lists no maps");
    if (!texts.per_file) return failed("the game's text list did not read");
    size_t kept = 0;
    for (const ContentMapRef& m : directory.maps())
        for (const auto& a : kAnchors)
            kept += m.data_id == a.map_id && m.name_text == a.name_text;
    if (!kept) return failed("the game changed its map records, so the names cannot be read");

    std::vector<MapName> out;
    out.reserve(directory.maps().size());
    std::map<uint32_t, std::vector<size_t>> wanted;   // strs file -> rows, so each file is read once
    for (const ContentMapRef& m : directory.maps()) {
        if (m.name_text)
            if (const uint32_t f = texts.file_of(m.name_text, language)) wanted[f].push_back(out.size());
        out.push_back({m.data_id, m.map_file_id, m.type, {}, m.codename});
    }
    const size_t key_count = skeys::key_count();   // before the snapshot: never more than it holds
    const skeys::Snapshot keys = skeys::snapshot();
    for (const auto& [file, rows] : wanted) {
        const std::vector<uint8_t> bytes = text_file(file);
        if (bytes.empty()) continue;
        for (size_t i : rows) {
            const uint32_t text = directory.maps()[i].name_text, at = text % texts.per_file;
            out[i].name = clean_map_name(utf8(
                skeys::decode_record_text(keys, bytes.data(), bytes.size(), static_cast<long long>(text - at), at)));
        }
    }
    MapNames names(std::move(out));
    names.string_keys = key_count;
    if (std::none_of(names.maps().begin(), names.maps().end(), [](const MapName& m) { return !m.name.empty(); }))
        return failed("the archive has no map names in this language");
    return names;
}

std::string map_names_text(const MapNames& names, const std::string& revision) {
    std::string s(kHeader);
    s += one_line(revision) + "\n";
    for (const MapName& m : names.maps())
        s += std::to_string(m.map_id) + "\t" + std::to_string(m.file_id) + "\t" + std::to_string(m.type) + "\t" +
             one_line(m.name) + "\t" + one_line(m.codename) + "\n";
    return s + std::string(kFooter) + std::to_string(names.maps().size()) + "\t" + std::to_string(names.string_keys) + "\n";
}

MapNames parse_map_names(const std::string& text, const std::string& revision) {
    std::string_view rest = text;
    const auto line = [&]() -> std::string_view {
        const size_t end = rest.find('\n');
        if (end == std::string_view::npos) return rest = {}, std::string_view();
        const std::string_view l = rest.substr(0, end);
        rest.remove_prefix(end + 1);
        return l;
    };
    if (line() != std::string(kHeader) + one_line(revision)) return {};
    std::vector<MapName> maps;
    while (!rest.empty()) {
        std::string_view l = line();
        if (l.starts_with(kFooter)) {
            l.remove_prefix(kFooter.size());
            const size_t tab = l.find('\t');
            uint32_t n = 0, keys = 0;
            if (tab == std::string_view::npos || !number(l.substr(0, tab), n) || !number(l.substr(tab + 1), keys) || n != maps.size() ||
                !rest.empty())
                return {};
            MapNames names(std::move(maps));
            names.string_keys = keys;
            return names;
        }
        std::string_view f[5];
        for (size_t i = 0; i < 5; ++i) {
            const size_t tab = i < 4 ? l.find('\t') : l.size();
            if (tab == std::string_view::npos) return {};
            f[i] = l.substr(0, tab);
            l.remove_prefix(std::min(l.size(), tab + 1));
        }
        MapName m;
        if (!number(f[0], m.map_id) || !number(f[1], m.file_id) || !number(f[2], m.type)) return {};
        m.name = f[3];
        m.codename = f[4];
        maps.push_back(std::move(m));
    }
    return {};   // cut off: no last line
}

} // namespace castlemist::format
