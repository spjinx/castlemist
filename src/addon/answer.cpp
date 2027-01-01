/// @file
/// @brief castlemist/addon/answer.h, without the .glb reader (glb.cpp).

#include "castlemist/addon/answer.h"

#include "castlemist/addon/folders.h"
#include "castlemist/core/long_path.h"
#include "castlemist/format/wic_image.h"
#include "json_in.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <cwchar>

namespace castlemist::addon {
namespace {

using nlohmann::json;

std::string utf8(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return clean_text({reinterpret_cast<const char*>(s.data()), s.size()});
}

/// How long the character at @p i of @p s is; 0 when no valid UTF-8 starts there.
size_t valid_at(std::string_view s, size_t i) {
    const auto c = [&](size_t k) { return i + k < s.size() ? static_cast<unsigned char>(s[i + k]) : 0u; };
    const auto more = [&](size_t k) { return (c(k) & 0xC0) == 0x80; };
    const unsigned a = c(0);
    if (a < 0x80) return 1;
    if (a >= 0xC2 && a <= 0xDF) return more(1) ? 2 : 0;
    if (a >= 0xE0 && a <= 0xEF) {
        if (!more(1) || !more(2) || (a == 0xE0 && c(1) < 0xA0) || (a == 0xED && c(1) >= 0xA0)) return 0;
        return 3;
    }
    if (a >= 0xF0 && a <= 0xF4) {
        if (!more(1) || !more(2) || !more(3) || (a == 0xF0 && c(1) < 0x90) || (a == 0xF4 && c(1) >= 0x90)) return 0;
        return 4;
    }
    return 0;
}

/// A cell as one short line. True when some of it was cut off.
bool tidy_cell(std::string& cell) {
    cell = clean_text(cell);
    std::replace(cell.begin(), cell.end(), '\n', ' ');
    std::replace(cell.begin(), cell.end(), '\t', ' ');
    if (cell.size() <= kCellMost) return false;
    size_t end = kCellMost;
    while (end > 0 && (static_cast<unsigned char>(cell[end]) & 0xC0) == 0x80) --end;
    cell.resize(end);
    return true;
}

void add_row(Table& t, std::vector<std::string>&& row) {
    if (t.rows.size() >= kRowsMost) {
        t.cut = true;
        return;
    }
    if (row.size() > t.columns.size()) t.cut = true;
    row.resize(t.columns.size());
    for (std::string& c : row) t.cut |= tidy_cell(c);
    t.rows.push_back(std::move(row));
}

void set_columns(Table& t, std::vector<std::string>&& names) {
    if (names.size() > kColumnsMost) t.cut = true, names.resize(kColumnsMost);
    for (std::string& c : names) t.cut |= tidy_cell(c);
    t.columns = std::move(names);
}

std::string cell_text(const json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_null()) return {};
    if (v.is_object()) return "{...}";
    if (v.is_array()) return "[...]";
    return v.dump();
}

} // namespace

std::string clean_text(std::string_view bytes) {
    if (bytes.starts_with("\xEF\xBB\xBF")) bytes.remove_prefix(3);
    std::string out;
    out.reserve(bytes.size());
    for (size_t i = 0; i < bytes.size();) {
        const size_t n = valid_at(bytes, i);
        if (n == 0) {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        const char c = bytes[i];
        if (c == '\r') {
            out += '\n';
            i += i + 1 < bytes.size() && bytes[i + 1] == '\n' ? 2 : 1;
            continue;
        }
        const bool control = n == 1 ? (static_cast<unsigned char>(c) < 0x20 && c != '\n' && c != '\t') || c == 0x7F
                                    : n == 2 && c == '\xC2' && static_cast<unsigned char>(bytes[i + 1]) < 0xA0;
        if (!control) out.append(bytes.substr(i, n));
        i += n;
    }
    return out;
}

Table read_csv(std::string_view s) {
    if (s.starts_with("\xEF\xBB\xBF")) s.remove_prefix(3);
    Table t;
    std::vector<std::string> row;
    std::string cell;
    bool quoted = false, first = true, any = false;
    const auto end_cell = [&] {
        if (row.size() <= kColumnsMost) row.push_back(std::move(cell));   // one more than fits: add_row then says so
        cell.clear();
    };
    const auto end_row = [&] {
        end_cell();
        if (first) set_columns(t, std::move(row)), first = false;
        else add_row(t, std::move(row));
        row.clear();
        any = false;
    };
    for (size_t i = 0; i < s.size() && !(t.rows.size() >= kRowsMost && t.cut); ++i) {
        const char c = s[i];
        if (quoted) {
            if (c != '"') cell += c;
            else if (i + 1 < s.size() && s[i + 1] == '"') cell += '"', ++i;
            else quoted = false;
        } else if (c == '"' && cell.empty()) {
            quoted = any = true;
        } else if (c == ',') {
            end_cell();
            any = true;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < s.size() && s[i + 1] == '\n') ++i;
            if (any || !cell.empty()) end_row();   // an empty line is no row
        } else {
            cell += c;
            any = true;
        }
    }
    if (any || !cell.empty()) end_row();
    return t;
}

std::optional<Table> read_json_table(std::string_view bytes, std::string& why) {
    const std::optional<json> j = read_json(bytes, why);
    if (!j) return std::nullopt;
    Table t;
    if (j->is_object() && j->contains("rows")) {
        const json& rows = (*j)["rows"];
        if (!j->contains("columns") || !(*j)["columns"].is_array() || !rows.is_array()) {
            why = "it needs \"columns\" and \"rows\"";
            return std::nullopt;
        }
        std::vector<std::string> names;
        for (const json& c : (*j)["columns"]) {
            if (names.size() > kColumnsMost) break;
            names.push_back(cell_text(c));
        }
        set_columns(t, std::move(names));
        for (const json& r : rows) {
            if (!r.is_array()) {
                why = "a row is no list";
                return std::nullopt;
            }
            std::vector<std::string> row;
            for (const json& c : r) {
                if (row.size() > t.columns.size()) break;
                row.push_back(cell_text(c));
            }
            add_row(t, std::move(row));
            if (t.rows.size() >= kRowsMost && t.cut) break;
        }
        return t;
    }
    if (!j->is_array() || !std::all_of(j->begin(), j->end(), [](const json& r) { return r.is_object(); })) {
        why = "it is no table: a list of objects, or \"columns\" and \"rows\"";
        return std::nullopt;
    }
    // The columns in the order they first come up.
    std::vector<std::string> names;
    for (const json& r : *j)
        for (const auto& [name, value] : r.items())
            if (names.size() <= kColumnsMost && std::find(names.begin(), names.end(), name) == names.end()) names.push_back(name);
    if (names.size() > kColumnsMost) t.cut = true, names.resize(kColumnsMost);
    const std::vector<std::string> keys = names;
    set_columns(t, std::move(names));
    for (const json& r : *j) {
        std::vector<std::string> row;
        for (const std::string& k : keys) row.push_back(r.contains(k) ? cell_text(r[k]) : std::string());
        add_row(t, std::move(row));
        if (t.rows.size() >= kRowsMost && t.cut) break;
    }
    return t;
}

std::optional<Picture> read_png(const std::vector<uint8_t>& bytes, std::string& why) {
    if (bytes.size() < 33 || std::memcmp(bytes.data(), "\x89PNG\r\n\x1a\n", 8) != 0) {
        why = "it is no PNG";
        return std::nullopt;
    }
    auto got = wic::decode(bytes.data(), bytes.size(), kPictureSideMost);
    if (!got) {
        const auto side = [&](size_t at) { return uint32_t(bytes[at]) << 24 | uint32_t(bytes[at + 1]) << 16 | uint32_t(bytes[at + 2]) << 8 | bytes[at + 3]; };
        const bool large = side(16) > kPictureSideMost || side(20) > kPictureSideMost;
        why = large ? "it is too large (" + std::to_string(kPictureSideMost) + " pixels a side at most)" : "it is damaged";
        return std::nullopt;
    }
    return Picture{got->width, got->height, std::move(got->rgba)};
}

Answer read_answer(const std::filesystem::path& folder) {
    Answer a;
    std::vector<std::filesystem::path> names;
    WIN32_FIND_DATAW d;
    const HANDLE find = FindFirstFileW((core::long_path(folder, true) / L"*").c_str(), &d);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (std::wcscmp(d.cFileName, L".") != 0 && std::wcscmp(d.cFileName, L"..") != 0) names.emplace_back(d.cFileName);
        } while (names.size() < 1000 && FindNextFileW(find, &d));
        FindClose(find);
    }
    std::sort(names.begin(), names.end());
    uint64_t pixels = 0;
    for (const std::filesystem::path& name : names) {
        std::wstring ending = name.extension().wstring();
        std::transform(ending.begin(), ending.end(), ending.begin(), [](wchar_t c) { return c >= L'A' && c <= L'Z' ? static_cast<wchar_t>(c + 32) : c; });
        Part p;
        uint64_t most = 0;
        if (ending == L".txt" || ending == L".md") p.kind = Part::Kind::Text, most = kTextMost;
        else if (ending == L".csv" || ending == L".json") p.kind = Part::Kind::Table, most = kTableMost;
        else if (ending == L".png") p.kind = Part::Kind::Picture, most = kPictureMost;
        else if (ending == L".glb") p.kind = Part::Kind::Model, most = kModelMost;
        p.name = utf8(name);
        if (!most) {
            if (a.notes.size() < kPartsMost) a.notes.push_back(p.name + " was left out: Castlemist does not show this kind of file.");
            continue;
        }
        if (a.parts.size() >= kPartsMost) {
            a.notes.push_back("Only the first " + std::to_string(kPartsMost) + " files are shown.");
            break;
        }
        std::vector<uint8_t> bytes;
        std::string why;
        bool ok = read_plain_file(folder, name, most, bytes, why);
        const std::string_view text(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        if (ok && p.kind == Part::Kind::Text) {
            p.text = clean_text(text);
        } else if (ok && ending == L".csv") {
            p.table = read_csv(text);
            if (p.table.columns.empty()) ok = false, why = "it is empty";
        } else if (ok && ending == L".json") {
            auto t = read_json_table(text, why);
            if (t) p.table = std::move(*t);
            else ok = false;
        } else if (ok && p.kind == Part::Kind::Picture) {
            auto picture = read_png(bytes, why);
            if (picture) p.picture = std::move(*picture);
            else ok = false;
            pixels += p.picture.rgba.size();
            if (pixels > (1ull << 30)) p.picture = {}, ok = false, why = "all pictures together are too large";
        } else if (ok) {
            auto model = read_glb(bytes, why);
            if (model) p.model = std::move(*model);
            else ok = false;
        }
        if (ok) a.parts.push_back(std::move(p));
        else if (a.notes.size() < kPartsMost) a.notes.push_back(p.name + " was left out: " + why + ".");
    }
    return a;
}

} // namespace castlemist::addon
