#include "castlemist/format/content_objects.h"

#include <algorithm>
#include <cstring>

namespace castlemist::cschema {
namespace {

constexpr size_t kMaxObjectName = 96;
constexpr size_t kMaxTableNames = 2'000'000;
constexpr size_t kMaxRunNumbers = 100'000;
constexpr uint32_t kMaxPadWidth = 9;
constexpr size_t kMaxFolderDepth = 64;

// ---- the pack reader (bounds-checked; shares nothing with content_schema.cpp's) ----

struct Chunk {
    std::span<const uint8_t> d;
    size_t base = 0;  // the PackContent struct: flags, then eleven array descriptors

    uint32_t u32(size_t at) const {
        uint32_t v = 0;
        std::memcpy(&v, d.data() + at, 4);
        return v;
    }
    uint64_t u64(size_t at) const {
        uint64_t v = 0;
        std::memcpy(&v, d.data() + at, 8);
        return v;
    }
    /// A self-relative pointer's target, or nullopt when it is null or leaves the bytes.
    std::optional<size_t> target(size_t field) const {
        if (field > d.size() || d.size() - field < 8) return std::nullopt;
        const auto rel = static_cast<int64_t>(u64(field));
        if (rel == 0) return std::nullopt;
        if (rel < 0) {
            const uint64_t back = uint64_t{0} - static_cast<uint64_t>(rel);
            if (back > field) return std::nullopt;
            return field - static_cast<size_t>(back);
        }
        if (static_cast<uint64_t>(rel) > d.size() - field) return std::nullopt;
        return field + static_cast<size_t>(rel);
    }
};

struct Array {
    size_t at = 0;
    uint32_t count = 0;
};

std::optional<Chunk> open_main(std::span<const uint8_t> d) {
    if (d.size() < 16 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "cntc", 4) != 0)
        return std::nullopt;
    size_t pos = d[6] | (size_t{d[7]} << 8);
    while (true) {
        if (pos > d.size() || d.size() - pos < 16) return std::nullopt;
        if (std::memcmp(d.data() + pos, "Main", 4) == 0) break;
        uint32_t size = 0;
        std::memcpy(&size, d.data() + pos + 4, 4);
        pos += 8 + size_t{size};
    }
    Chunk chunk{d, pos + 16};
    if (d.size() - chunk.base < 4 + 11 * 12) return std::nullopt;
    return chunk;
}

/// Array @p index with records of @p stride bytes; an empty array has count 0.
std::optional<Array> array(const Chunk& c, int index, size_t stride) {
    const size_t field = c.base + 4 + static_cast<size_t>(index) * 12;
    const uint32_t count = c.u32(field);
    if (count == 0) return Array{};
    const auto at = c.target(field + 4);
    if (!at || (c.d.size() - *at) / stride < count) return std::nullopt;
    return Array{*at, count};
}

int base64_value(char16_t c) {
    if (c >= u'A' && c <= u'Z') return c - u'A';
    if (c >= u'a' && c <= u'z') return c - u'a' + 26;
    if (c >= u'0' && c <= u'9') return c - u'0' + 52;
    if (c == u'+') return 62;
    if (c == u'/') return 63;
    return -1;
}

/// Ten base64 characters as one number; nullopt when either code is not five of them.
template <class A, class B>
std::optional<uint64_t> pair_key(const A& folder_code, const B& object_code) {
    if (folder_code.size() != 5 || object_code.size() != 5) return std::nullopt;
    uint64_t key = 0;
    const auto take = [&key](auto c) {  // a char above 0x7f becomes a unit no code has
        const int v = base64_value(static_cast<char16_t>(c));
        if (v >= 0) key = key * 64 + static_cast<uint64_t>(v);
        return v >= 0;
    };
    for (const auto c : folder_code)
        if (!take(c)) return std::nullopt;
    for (const auto c : object_code)
        if (!take(c)) return std::nullopt;
    return key;
}

bool valid_object_name(std::string_view name) {
    return !name.empty() && name.size() <= kMaxObjectName && name.front() != ' ' && name.back() != ' ' &&
           std::all_of(name.begin(), name.end(), [](char c) { return c >= 0x20 && c <= 0x7e; });
}

std::optional<uint32_t> parse_number(std::string_view text, uint32_t limit) {
    if (text.empty() || text.size() > 9) return std::nullopt;
    uint32_t value = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return std::nullopt;
        value = value * 10 + static_cast<uint32_t>(c - '0');
    }
    return value <= limit ? std::optional<uint32_t>(value) : std::nullopt;
}

/// Where every type with a name field keeps it in the game's archive.
constexpr uint32_t kUsualNameOffset = 24;
constexpr uint32_t kNoRoot = 0xFFFFFFFF;

std::vector<uint32_t> sorted_words(const Chunk& c, const Array& a) {
    std::vector<uint32_t> out(a.count);
    for (uint32_t i = 0; i < a.count; ++i) out[i] = c.u32(a.at + size_t{i} * 4);
    std::sort(out.begin(), out.end());
    return out;
}

/// The one reader of object names. With @p types the name field comes from the type table
/// and the folder half is checked against @p namespaces; without, see
/// read_content_objects_untyped.
std::optional<std::vector<ContentObjectRow>> read_rows(
    std::span<const uint8_t> decompressed, const std::span<const ContentTypeInfo>* types,
    const std::span<const ContentNamespace>* namespaces) {
    const auto chunk = open_main(decompressed);
    if (!chunk) return std::nullopt;
    const auto index = array(*chunk, 3, 16);
    const auto local = array(*chunk, 4, 4);
    const auto fixups = array(*chunk, 7, 4);
    const auto strings = array(*chunk, 9, 8);
    const auto content = array(*chunk, 10, 1);
    if (!index || !local || !fixups || !strings || !content) return std::nullopt;

    const std::vector<uint32_t> string_slots = sorted_words(*chunk, *fixups);
    const std::vector<uint32_t> pointers = types ? std::vector<uint32_t>() : sorted_words(*chunk, *local);

    const auto field = [&](uint32_t object, std::optional<uint32_t> offset, size_t size)
        -> std::optional<size_t> {
        if (!offset || object > content->count || content->count - object < size ||
            *offset > content->count - object - size)
            return std::nullopt;
        return content->at + object + *offset;
    };

    std::vector<ContentObjectRow> rows;
    rows.reserve(index->count);
    for (uint32_t i = 0; i < index->count; ++i) {
        const size_t entry = index->at + size_t{i} * 16;
        ContentObjectRow row;
        row.type = chunk->u32(entry);
        row.offset = chunk->u32(entry + 4);
        row.namespace_index = chunk->u32(entry + 8);
        if (const uint32_t root = chunk->u32(entry + 12); root != kNoRoot) row.root_index = root;

        std::optional<uint32_t> name_offset;
        if (types) {
            if (row.type < types->size()) {
                const ContentTypeInfo& info = (*types)[row.type];
                if (const auto at = field(row.offset, info.uid_offset, 4)) row.uid = chunk->u32(*at);
                if (const auto at = field(row.offset, info.data_id_offset, 4)) row.data_id = chunk->u32(*at);
                name_offset = info.name_offset;
            }
        } else if (row.offset <= UINT32_MAX - kUsualNameOffset &&
                   std::binary_search(pointers.begin(), pointers.end(), row.offset + kUsualNameOffset)) {
            name_offset = kUsualNameOffset;
        }
        // name field -> slot (a string fixup) -> string index -> "<folder>.<object>"
        if (const auto at = field(row.offset, name_offset, 8)) {
            const uint64_t slot_at = chunk->u64(*at);
            if (slot_at <= content->count && content->count - slot_at >= 4 &&
                std::binary_search(string_slots.begin(), string_slots.end(),
                                   static_cast<uint32_t>(slot_at))) {
                const uint32_t slot = chunk->u32(content->at + static_cast<size_t>(slot_at));
                const auto text = slot < strings->count
                    ? chunk->target(strings->at + size_t{slot} * 8) : std::nullopt;
                // Eleven UTF-16 units and a terminator.
                if (text && decompressed.size() - *text >= 24) {
                    char16_t units[12];
                    std::memcpy(units, decompressed.data() + *text, sizeof units);
                    const std::u16string_view folder(units, 5);
                    const auto code = [](char16_t c) { return base64_value(c) >= 0; };
                    const bool shaped = units[5] == u'.' && units[11] == 0 &&
                        std::all_of(units, units + 5, code) && std::all_of(units + 6, units + 11, code);
                    const bool own_folder = !namespaces ||
                        (row.namespace_index < namespaces->size() &&
                         (*namespaces)[row.namespace_index].name_code == folder);
                    if (shaped && own_folder) {
                        row.folder_code.assign(units, units + 5);
                        row.name_code.assign(units + 6, units + 11);
                    }
                }
            }
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

} // namespace

std::optional<std::vector<ContentObjectRow>> read_content_objects(
    std::span<const uint8_t> decompressed, std::span<const ContentTypeInfo> types,
    std::span<const ContentNamespace> namespaces) {
    return read_rows(decompressed, &types, &namespaces);
}

std::optional<std::vector<ContentObjectRow>> read_content_objects_untyped(
    std::span<const uint8_t> decompressed) {
    return read_rows(decompressed, nullptr, nullptr);
}

ContentCodeName content_code_name(std::span<const ContentObjectRow> rows, size_t index) {
    ContentCodeName out;
    if (index >= rows.size()) return out;
    const ContentObjectRow* row = &rows[index];
    if (row->name_code.empty() && row->root_index && *row->root_index < rows.size() &&
        *row->root_index != index) {
        row = &rows[*row->root_index];
        out.from_root = true;
    }
    if (row->name_code.empty()) return {};
    out.text = row->folder_code + '.' + row->name_code;
    return out;
}

std::vector<uint32_t> read_content_file_refs(std::span<const uint8_t> decompressed) {
    const auto chunk = open_main(decompressed);
    if (!chunk) return {};
    const auto refs = array(*chunk, 2, 8);
    if (!refs) return {};
    std::vector<uint32_t> out(refs->count);
    for (uint32_t i = 0; i < refs->count; ++i)
        if (const auto at = chunk->target(refs->at + size_t{i} * 8)) out[i] = decode_fileref_pair(decompressed, *at);
    return out;
}

std::optional<std::vector<ContentObjectFile>> read_content_object_files(
    std::span<const uint8_t> decompressed, std::span<const uint32_t> file_refs, bool every) {
    const auto chunk = open_main(decompressed);
    if (!chunk) return std::nullopt;
    const auto index = array(*chunk, 3, 16);
    const auto fixups = array(*chunk, 6, 4);
    const auto content = array(*chunk, 10, 1);
    if (!index || !fixups || !content) return std::nullopt;

    const std::vector<uint32_t> relocs = sorted_words(*chunk, *fixups);
    std::vector<uint32_t> starts(index->count);
    for (uint32_t i = 0; i < index->count; ++i) starts[i] = chunk->u32(index->at + size_t{i} * 16 + 4);
    std::vector<uint32_t> sorted = starts;
    std::sort(sorted.begin(), sorted.end());

    std::vector<ContentObjectFile> out;
    for (uint32_t i = 0; i < index->count; ++i) {
        const auto after = std::upper_bound(sorted.begin(), sorted.end(), starts[i]);
        const uint32_t end = after == sorted.end() ? content->count : std::min(*after, content->count);
        const size_t first = out.size();
        for (auto r = std::lower_bound(relocs.begin(), relocs.end(), starts[i]);
             r != relocs.end() && *r < end && content->count - *r >= 4; ++r) {
            const uint32_t slot = chunk->u32(content->at + *r);
            const uint32_t file = slot < file_refs.size() ? file_refs[slot] : 0;
            if (file != 0 && (every || std::none_of(out.begin() + static_cast<std::ptrdiff_t>(first), out.end(),
                                                    [file](const ContentObjectFile& f) { return f.file_id == file; })))
                out.push_back({i, file, *r - starts[i]});
        }
    }
    return out;
}

std::span<const uint8_t> content_bytes(std::span<const uint8_t> decompressed) {
    const auto chunk = open_main(decompressed);
    const auto content = chunk ? array(*chunk, 10, 1) : std::nullopt;
    return content ? decompressed.subspan(content->at, content->count) : std::span<const uint8_t>();
}

std::vector<std::pair<uint32_t, std::string>> read_content_folder_codes(std::span<const uint8_t> decompressed) {
    std::vector<std::pair<uint32_t, std::string>> out;
    const auto chunk = open_main(decompressed);
    const auto fixups = chunk ? array(*chunk, 7, 4) : std::nullopt;
    const auto strings = chunk ? array(*chunk, 9, 8) : std::nullopt;
    const auto content = chunk ? array(*chunk, 10, 1) : std::nullopt;
    if (!fixups || !strings || !content) return out;
    for (const uint32_t place : sorted_words(*chunk, *fixups)) {
        if (place > content->count || content->count - place < 4) continue;
        const uint32_t slot = chunk->u32(content->at + place);
        const auto text = slot < strings->count ? chunk->target(strings->at + size_t{slot} * 8) : std::nullopt;
        char16_t units[6];   // five characters and the end
        if (!text || decompressed.size() - *text < sizeof units) continue;
        std::memcpy(units, decompressed.data() + *text, sizeof units);
        if (units[5] == 0 && std::all_of(units, units + 5, [](char16_t c) { return base64_value(c) >= 0; }))
            out.emplace_back(place, std::string(units, units + 5));
    }
    return out;
}

std::optional<std::vector<ContentObjectLink>> read_content_object_links(
    std::span<const uint8_t> decompressed, uint32_t pack) {
    const auto chunk = open_main(decompressed);
    if (!chunk) return std::nullopt;
    const auto index = array(*chunk, 3, 16);
    const auto local = array(*chunk, 4, 4);
    const auto external = array(*chunk, 5, 8);
    const auto tracked = array(*chunk, 8, 12);
    const auto content = array(*chunk, 10, 1);
    if (!index || !local || !external || !tracked || !content) return std::nullopt;

    std::vector<ContentObjectLink> out;
    out.reserve(size_t{local->count} + external->count);
    const auto pointer = [&](uint32_t at, uint32_t to) {  // the row comes later
        if (at <= content->count && content->count - at >= 4) out.push_back({0, at, to, chunk->u32(content->at + at)});
    };
    for (uint32_t i = 0; i < local->count; ++i) pointer(chunk->u32(local->at + size_t{i} * 4), pack);
    for (uint32_t i = 0; i < external->count; ++i) {
        const size_t e = external->at + size_t{i} * 8;
        pointer(chunk->u32(e), chunk->u32(e + 4));
    }
    for (uint32_t i = 0; i < tracked->count; ++i) {
        const size_t e = tracked->at + size_t{i} * 12;
        out.push_back({0, chunk->u32(e), chunk->u32(e + 4), chunk->u32(e + 8)});
    }

    std::vector<std::pair<uint32_t, uint32_t>> starts(index->count);  // first byte, row
    for (uint32_t i = 0; i < index->count; ++i) starts[i] = {chunk->u32(index->at + size_t{i} * 16 + 4), i};
    std::sort(starts.begin(), starts.end());
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
    size_t object = 0, kept = 0;
    for (ContentObjectLink l : out) {
        while (object < starts.size() && starts[object].first <= l.at) ++object;
        if (object == 0) continue;  // before the first object
        l.row = starts[object - 1].second;
        l.at -= starts[object - 1].first;
        out[kept++] = l;
    }
    out.resize(kept);
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.row != b.row ? a.row < b.row : a.at < b.at; });
    return out;
}

ContentObjectNames::ContentObjectNames(std::string_view table) {
    std::u16string folder;
    std::u16string wide;
    bool ok = true;
    const auto add = [&](std::string_view name) {
        if (!valid_object_name(name) || names_.size() == kMaxTableNames) return false;
        wide.assign(name.begin(), name.end());
        const auto key = pair_key(folder, mangle_name(wide));
        if (!key) return false;
        // The same name twice is harmless; two names with one hash keep the first.
        if (by_key_.emplace(*key, static_cast<uint32_t>(names_.size())).second) names_.emplace_back(name);
        return true;
    };
    while (ok && !table.empty()) {
        const size_t end = table.find('\n');
        std::string_view line = table.substr(0, end);
        table.remove_prefix(end == std::string_view::npos ? table.size() : end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty()) continue;
        if (line.front() == '@') {
            folder.assign(line.begin() + 1, line.end());
            ok = pair_key(folder, std::string_view("AAAAA")).has_value();
            continue;
        }
        if (folder.empty()) {
            ok = false;
            break;
        }
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) {
            ok = add(line);
            continue;
        }
        // base <TAB> width <TAB> a-b,c,...
        const std::string_view base = line.substr(0, tab);
        const size_t tab2 = line.find('\t', tab + 1);
        const auto width = tab2 == std::string_view::npos
            ? std::nullopt : parse_number(line.substr(tab + 1, tab2 - tab - 1), kMaxPadWidth);
        if (base.empty() || !width || *width == 0) {
            ok = false;
            break;
        }
        std::string_view ranges = line.substr(tab2 + 1);
        size_t numbers = 0;
        std::string name;
        while (ok && !ranges.empty()) {
            const size_t comma = ranges.find(',');
            const std::string_view range = ranges.substr(0, comma);
            ranges.remove_prefix(comma == std::string_view::npos ? ranges.size() : comma + 1);
            const size_t dash = range.find('-');
            const auto first = parse_number(range.substr(0, dash), 999'999);
            const auto last = dash == std::string_view::npos ? first : parse_number(range.substr(dash + 1), 999'999);
            if (!first || !last || *last < *first || *last - *first >= kMaxRunNumbers - numbers) {
                ok = false;
                break;
            }
            numbers += *last - *first + 1;
            for (uint32_t n = *first; ok && n <= *last; ++n) {
                const std::string digits = std::to_string(n);
                name.assign(base);
                if (digits.size() < *width) name.append(*width - digits.size(), '0');
                name += digits;
                ok = add(name);
            }
        }
        ok = ok && numbers > 0;
    }
    if (!ok) {
        refused_ = true;
        by_key_.clear();
        names_.clear();
    }
}

std::string_view ContentObjectNames::find(std::u16string_view folder_code,
                                          std::string_view object_code) const {
    const auto key = pair_key(folder_code, object_code);
    if (!key) return {};
    const auto it = by_key_.find(*key);
    return it == by_key_.end() ? std::string_view{} : std::string_view(names_[it->second]);
}

ContentObjectIndex::ContentObjectIndex(std::span<const ContentNamespace> namespaces,
                                       std::string_view object_table,
                                       std::string_view namespace_table)
    : names_(object_table) {
    const auto verified = verify_namespace_names(namespaces, u"Gw2", {}, 0, namespace_table);
    folders_.resize(namespaces.size());
    folder_proven_.resize(namespaces.size());
    codes_.reserve(namespaces.size());
    for (const auto& row : namespaces) codes_.push_back(row.name_code);

    // A row's path is its parent's path and its own segment. Parents can come after their
    // children and a damaged table can loop, so each chain is walked up with a bound.
    // Rows deeper than kMaxFolderDepth start a new, unproven path: a damaged table could
    // otherwise make each path one segment longer than the last.
    std::vector<uint32_t> chain;
    std::vector<uint8_t> depth(namespaces.size());
    for (size_t i = 0; i < namespaces.size(); ++i) {
        if (!folders_[i].empty()) continue;
        chain.clear();
        size_t at = i;
        while (folders_[at].empty() && chain.size() < kMaxFolderDepth) {
            chain.push_back(static_cast<uint32_t>(at));
            const auto parent = namespaces[at].parent_index;
            if (!parent || *parent >= namespaces.size() ||
                std::find(chain.begin(), chain.end(), *parent) != chain.end())
                break;
            at = *parent;
        }
        for (size_t k = chain.size(); k-- > 0;) {
            const uint32_t row = chain[k];
            const auto parent = namespaces[row].parent_index;
            const bool linked = parent && *parent < namespaces.size() && !folders_[*parent].empty();
            const bool has_parent = linked && depth[*parent] + 1u < kMaxFolderDepth;
            depth[row] = has_parent ? static_cast<uint8_t>(depth[*parent] + 1) : uint8_t{0};
            const bool cut = linked && !has_parent;
            const auto& full = verified.names[row];
            std::string path = has_parent ? folders_[*parent] + '.' : std::string();
            if (!full.empty() && !cut) {
                const size_t dot = full.rfind(u'.');
                const auto segment = full.substr(dot == std::u16string::npos ? 0 : dot + 1);
                path.append(segment.begin(), segment.end());  // table names are ASCII
                folder_proven_[row] = !has_parent || folder_proven_[*parent];  // a cut path stays unproven
                proven_folders_ += folder_proven_[row];
            } else {
                path += '~';
                for (const char16_t c : namespaces[row].name_code)
                    path += c >= 0x21 && c <= 0x7e && c != u'.' ? static_cast<char>(c) : '?';
            }
            folders_[row] = std::move(path);
        }
    }
}

std::string_view ContentObjectIndex::folder(uint32_t namespace_index) const {
    return namespace_index < folders_.size() ? std::string_view(folders_[namespace_index])
                                              : std::string_view{};
}

bool ContentObjectIndex::folder_proven(uint32_t namespace_index) const {
    return namespace_index < folder_proven_.size() && folder_proven_[namespace_index];
}

ContentObjectLabel ContentObjectIndex::label(const ContentObjectRow& object) const {
    ContentObjectLabel out;
    out.type = object.type;
    out.folder = folder(object.namespace_index);
    out.folder_proven = folder_proven(object.namespace_index);
    if (!object.name_code.empty()) {
        const std::string_view known = object.namespace_index < codes_.size()
            ? names_.find(codes_[object.namespace_index], object.name_code) : std::string_view{};
        if (!known.empty()) {
            out.name = known;
            out.name_proven = true;
        } else {
            out.name = '~' + object.name_code;
        }
    } else if (object.uid) {
        out.name = '#' + std::to_string(*object.uid);
    }
    return out;
}

} // namespace castlemist::cschema
