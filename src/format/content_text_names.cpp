/// @file
/// @brief Names from the game's own text (castlemist/format/content_text_names.h).

#include "castlemist/format/content_text_names.h"

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_type_names.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace castlemist::cmap {
namespace {

/// The first 19 are Ridwan Hidayatullah's (upstream tools/asset_names). Checked 2026-12-20
/// against the web API: every plain text at these offsets is the object's name there.
constexpr TextNameField kFields[] = {
    {0, 104},         // Achievement
    {1, 68},          // Achievement Category
    {9, 72},          // Color
    {14, 64},         // Currency
    {23, 44},         // Glider
    {27, 48},         // Guild Upgrade
    {30, 144},        // Homestead Decoration
    {35, 128},        // Item
    {44, 88},         // Mail Carrier
    {51, 60},         // Outfit
    {54, 64},         // PvP Amulet
    {64, 52},         // Skill
    {66, 104},        // Skin
    {75, 80},         // Mastery
    {77, 100},        // Trait
    {81, 56},         // WvW Ability
    {302, 76},        // Mount Skin
    {386, 44},        // Specialization
    {410, 44},        // Novelty
    // Found by us on 2026-12-22 (docs/research/asset-names.md). Type 43, mail, is left out:
    // one letter's subject would name 712 icons that are not its own.
    {199, 240, true}, // Gadget
    {67, 404, true},  // Creature
    {24, 48, true},   // Guild Mission Goal
    {411, 56, true},  // Mastery Level
    {353, 44, true},  // Reward Track
    {213, 80, true},  // Guild Mission
    {300, 64, true},  // Splash Screen
    {299, 80, true},  // Mount Action
    {42, 44, true},   // Magic Door Skin
    {38, 128, true},  // Jade Bot Skin
    {56, 56, true},   // Mist Champion Skin
    {328, 56, true},  // Mist Champion
    {340, 52, true},  // Match Role
    {368, 40, true},  // Wizard's Vault Season
    {389, 44, true},  // Story Season
    {74, 44, true},   // Mastery Region
    {59, 60, true},   // Game Edition
    {331, 48, true},  // PvP Event
    {330, 88, true},  // PvP Rank
    {39, 44, true},   // Match Notice
    {338, 48, true},  // Capture Notice
    {336, 40, true},  // PvP Stat
    {293, 112, true}, // Map Marker
    {29, 48, true},   // Hint
    // Ridwan Hidayatullah's again (upstream 072e3ef, 2026-12-29), each read here in the real file.
    {73, 44, true},   // Title
    {52, 64, true},   // Point of Interest
    {63, 48, true},   // Map Area
    {60, 96, true},   // Region
    {82, 64, true},   // WvW Objective
    {68, 44, true},   // Story
    {57, 44, true},   // Quest
    {62, 44, true},   // Wizard's Vault Objective
    {8, 80, true},    // Collection Category
    {11, 44, true},   // Continent
    {25, 56, true},   // Guild Permission
};

/// {type, first half of the GUID, text number, id} of five objects of each type (Gw2.dat of 2026-12-20).
constexpr TextNameAnchor kAnchors[] = {
#include "content_text_anchors.inc"
};

constexpr uint64_t kFileUse = 1ull << 63;  // above every type << 32
constexpr size_t kLongestName = 120;  // the longer ones are sentences
const std::string kNone;

uint32_t rd32(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

std::string utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

/// The records of one strs file, by place.
struct StrsRecords {
    std::span<const uint8_t> bytes;
    std::vector<uint32_t> at;

    explicit StrsRecords(std::span<const uint8_t> b) : bytes(b) {
        if (b.size() < 4 || std::memcmp(b.data(), "strs", 4) != 0) return;
        for (size_t off = 4; off + 6 <= b.size();) {
            const size_t len = b[off] | b[off + 1] << 8;
            if (len < 6 || off + len > b.size()) break;
            at.push_back(static_cast<uint32_t>(off));
            off += len;
        }
    }
    /// The text of a record stored in plain UTF-16. False when it is locked.
    bool plain(size_t i, std::wstring& out) const {
        const uint8_t* r = bytes.data() + at[i];
        const size_t len = (r[0] | r[1] << 8) - size_t{6};
        if (r[2] || r[3] || r[4] != 16 || len % 2) return false;
        out.resize(len / 2);
        std::memcpy(out.data(), r + 6, len);
        while (!out.empty() && out.back() == L'\0') out.pop_back();
        return true;
    }
};

template <class T> void put(std::string& out, const T& v) { out.append(reinterpret_cast<const char*>(&v), sizeof v); }
template <class T> bool take(std::span<const char>& in, T& v) {
    if (in.size() < sizeof v) return false;
    std::memcpy(&v, in.data(), sizeof v);
    in = in.subspan(sizeof v);
    return true;
}

} // namespace

std::span<const TextNameField> text_name_fields() { return kFields; }
std::span<const TextNameAnchor> text_name_anchors() { return kAnchors; }

const char* named_kind(uint32_t content_type) {
    const bool named = content_kind(content_type) ||
                       std::any_of(std::begin(kFields), std::end(kFields), [&](const TextNameField& f) { return f.type == content_type; });
    return named ? cschema::known_content_type_name(content_type) : nullptr;
}

bool minor_kind(uint32_t content_type) {
    for (const TextNameField& f : kFields)
        if (f.type == content_type) return f.minor;
    return false;
}

namespace {

/// What becomes of a text: a name for a list, a text to read in one run, or one with its lines.
enum class Clean { Name, Whole, Lines };

std::string clean_text(const std::string& stored, Clean how) {
    const bool whole = how != Clean::Name, lines = how == Clean::Lines;
    const std::string_view in = stored;
    std::string s;
    bool cut = false;
    for (size_t i = 0; i < in.size();) {
        const std::string_view rest = in.substr(i);
        if (rest[0] == '%') {
            size_t end = 1;
            while (end < rest.size() && ((rest[end] >= 'a' && rest[end] <= 'z') || (rest[end] >= '0' && rest[end] <= '9'))) ++end;
            if (end < rest.size() && rest[end] == '%') {
                if (end == 1) s += '%';   // "+3%% Damage"
                else if (whole) s += "…";
                else cut = true;          // "%str1%": the game fills it in
                i += end + 1;
                continue;
            }
        } else if (rest[0] == '[') {
            if (rest.starts_with("[lbracket]")) { s += '['; i += 10; continue; }
            if (rest.starts_with("[rbracket]")) { s += ']'; i += 10; continue; }
            if (rest.starts_with("[null]")) { i += 6; continue; }
            // "[s]", "[an]"; "[pl:"Trophies"]", "[f:"Goddess"]", "["s"]": other forms of the word.
            size_t end = 1;
            while (end < rest.size() && ((rest[end] >= 'a' && rest[end] <= 'z') || (rest[end] >= 'A' && rest[end] <= 'Z'))) ++end;
            const bool letters = end > 1 && end <= 4;
            if (letters && end < rest.size() && rest[end] == ']') { i += end + 1; continue; }
            if (end == 1 || (letters && rest.substr(end).starts_with(":")))
                if (const size_t open = end == 1 ? end : end + 1; rest.substr(open).starts_with("\""))
                    if (const size_t close = rest.find("\"]", open + 1); close != std::string_view::npos) { i += close + 2; continue; }
        } else if (rest[0] == '<') {
            if (const size_t end = rest.find('>'); end != std::string_view::npos) {
                const std::string_view tag = rest.substr(0, end + 1);
                if (whole && tag.starts_with("<br")) { s += lines ? "  \n" : " "; i += end + 1; continue; }
                if (!whole && (tag.starts_with("<br") || tag == "<c=@flavor>")) {   // what follows describes it
                    if (s.find_first_not_of(" \t\r\n") != std::string::npos) break;
                    i += end + 1;
                    continue;
                }
                if (tag.starts_with("<c=") || tag == "</c>") { i += end + 1; continue; }
            }
        }
        const char c = rest[0];
        if (lines && c == '\r') { ++i; continue; }
        if (lines && c == '\n') { s += c; ++i; continue; }
        s += c == '\t' || c == '\r' || c == '\n' ? ' ' : c;
        ++i;
    }
    if (cut)
        for (size_t at; (at = s.find("()")) != std::string::npos;) s.erase(at, 2);
    std::string out;
    if (lines) {
        const size_t from = s.find_first_not_of(" \n");
        if (from != std::string::npos) out = s.substr(from, s.find_last_not_of(" \n") + 1 - from);
        s.clear();
    }
    for (char c : s)
        if (c != ' ' || (!out.empty() && out.back() != ' ')) out += c;
    const auto edge = [cut](char c) { return c == ' ' || (cut && c == '-'); };
    while (!out.empty() && edge(out.back())) out.pop_back();
    while (!out.empty() && edge(out.front())) out.erase(0, 1);
    if (is_missing_text(out)) return {};
    return !whole && out.size() > kLongestName ? std::string() : out;
}

} // namespace

bool is_missing_text(std::string_view t) {
    return t.size() >= 4 && ((t.starts_with("((") && t.ends_with("))")) || (t.starts_with("[[") && t.ends_with("]]"))) &&
           std::all_of(t.begin() + 2, t.end() - 2, [](char c) { return c >= '0' && c <= '9'; });
}

std::string clean_text_name(const std::string& stored) { return clean_text(stored, Clean::Name); }
std::string clean_game_text(const std::string& stored) { return clean_text(stored, Clean::Whole); }
std::string clean_lines_text(const std::string& stored) { return clean_text(stored, Clean::Lines); }

struct GameTexts::File {
    std::vector<uint8_t> bytes;
    StrsRecords records{bytes};
};

GameTexts::GameTexts(TextSource source, size_t files_kept) : source_(std::move(source)), files_kept_(std::max<size_t>(files_kept, 1)) {}
GameTexts::~GameTexts() = default;

GameText GameTexts::read(uint32_t text) {
    GameText out = stored(text);
    out.text = clean_game_text(out.text);
    return out;
}

GameText GameTexts::read_lines(uint32_t text) {
    GameText out = stored(text);
    out.text = clean_lines_text(out.text);
    return out;
}

/// As the file has it, with all its marks.
GameText GameTexts::stored(uint32_t text) {
    const uint32_t per_file = source_.manifest.per_file;
    if (!text || !source_.read || !per_file) return {};
    const uint32_t first = text / per_file * per_file;
    auto it = files_.find(first);
    if (it == files_.end()) {
        if (files_.size() >= files_kept_) files_.clear();
        auto f = std::make_unique<File>();
        const uint32_t id = source_.manifest.file_of(first, source_.language);
        try {
            if (id) f->bytes = source_.read(id);
        } catch (const std::exception&) {
            return {};   // not kept: another try may read it
        }
        f->records = StrsRecords(f->bytes);
        it = files_.emplace(first, std::move(f)).first;
    }
    const File& f = *it->second;
    const uint32_t at = text - first;
    if (at >= f.records.at.size()) return {};
    std::wstring wide;
    GameText out;
    if (!f.records.plain(at, wide)) {   // locked: only with a key the user's game gave
        wide = castlemist::skeys::decode_record_text(castlemist::skeys::snapshot(), f.bytes.data(), f.bytes.size(), first, at);
        out.locked = wide.empty();
    }
    out.text = utf8(wide);
    return out;
}

TextSource text_source_of(Gw2Dat& dat, uint32_t language) {
    const auto entry_of = [&](uint32_t file) -> const MftData* {
        const uint32_t base = get_by_base_id(dat, file);
        return base && base - 1 < dat.mft_data_list.size() ? &dat.mft_data_list[base - 1] : nullptr;
    };
    const auto read = [path = dat.file_info.file_path](const MftData& e) {
        const std::vector<uint8_t> raw = read_entry_bytes(path, e);
        return raw.empty() ? raw : castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
    };
    TextSource out;
    out.language = language;
    const MftData* manifest = entry_of(castlemist::format::kTextManifestFile);
    if (!manifest) return out;
    try {
        out.manifest = castlemist::format::read_text_manifest(read(*manifest));
    } catch (const std::exception&) {
        return out;
    }
    if (out.language >= out.manifest.languages.size()) return out;
    std::unordered_map<uint32_t, MftData> entries;
    for (uint32_t f : out.manifest.languages[out.language])
        if (const MftData* e = entry_of(f)) entries.emplace(f, *e);
    out.read = [entries = std::move(entries), read](uint32_t f) {
        const auto e = entries.find(f);
        if (e == entries.end()) return std::vector<uint8_t>();
        std::vector<uint8_t> bytes = read(e->second);
        if (bytes.empty()) throw std::runtime_error("a text file could not be read");
        return bytes;
    };
    return out;
}

// ------------------------------------------------------------------ names --

const std::string& ContentTextNames::name(uint32_t type, uint32_t id) const {
    const uint64_t key = static_cast<uint64_t>(type) << 32 | id;
    const auto it = std::lower_bound(rows_.begin(), rows_.end(), key, [](const Row& r, uint64_t k) { return r.key < k; });
    return it == rows_.end() || it->key != key ? kNone : names_[it->name];
}

std::span<const ContentTextNames::FileName> ContentTextNames::of_file(uint32_t file_id) const {
    const auto from = std::lower_bound(files_.begin(), files_.end(), file_id, [](const FileName& f, uint32_t id) { return f.file < id; });
    auto to = from;
    while (to != files_.end() && to->file == file_id) ++to;
    return {from, to};
}

// u32 names, each {u8 length, bytes}; u32 objects, each {u64 key, u32 name}, by key;
// u32 files' names, each {u32 fileId, u16 type, u16 objects, u32 name}, by file.
void ContentTextNames::save(std::string& out) const {
    put(out, static_cast<uint32_t>(names_.size()));
    for (const std::string& n : names_) {
        put(out, static_cast<uint8_t>(n.size()));  // kLongestName at most
        out += n;
    }
    put(out, static_cast<uint32_t>(rows_.size()));
    for (const Row& r : rows_) {
        put(out, r.key);
        put(out, r.name);
    }
    put(out, static_cast<uint32_t>(files_.size()));
    for (const FileName& f : files_) {
        put(out, f.file);
        put(out, f.type);
        put(out, f.objects);
        put(out, f.name);
    }
}

bool ContentTextNames::load(std::span<const char>& in) {
    ContentTextNames got;
    uint32_t n = 0;
    if (!take(in, n) || n > in.size()) return false;
    got.names_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        uint8_t len = 0;
        if (!take(in, len) || len == 0 || len > kLongestName || len > in.size()) return false;
        got.names_.emplace_back(in.data(), len);
        in = in.subspan(len);
    }
    if (!take(in, n) || n > in.size() / 12) return false;
    got.rows_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        Row r{};
        if (!take(in, r.key) || !take(in, r.name) || r.name >= got.names_.size()) return false;
        if (!got.rows_.empty() && got.rows_.back().key >= r.key) return false;
        got.rows_.push_back(r);
    }
    if (!take(in, n) || n > in.size() / 12) return false;
    got.files_.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        FileName f{};
        if (!take(in, f.file) || !take(in, f.type) || !take(in, f.objects) || !take(in, f.name) || f.name >= got.names_.size()) return false;
        if (!got.files_.empty() && got.files_.back().file > f.file) return false;
        got.files_.push_back(f);
    }
    *this = std::move(got);
    return true;
}

// ------------------------------------------------------------------- scan --

TextNameScan::TextNameScan(std::span<const TextNameField> fields, std::span<const TextNameAnchor> anchors) {
    uint32_t rank = 0;
    for (const TextNameField& f : fields) types_[f.type] = {f.offset, rank++, f.minor};
    for (const TextNameAnchor& a : anchors) anchors_[a.guid] = a;
}

void TextNameScan::add(uint32_t index_type, std::span<const uint8_t> bytes, std::span<const uint32_t> files) {
    const auto it = types_.find(index_type);
    if (it == types_.end()) return;
    Type& t = it->second;
    // The object's own header must agree with the pack's index, and hold the field.
    if (bytes.size() < 44 || rd32(bytes.data() + 16) != index_type || bytes.size() < t.offset + size_t{4}) return;
    const uint32_t text = rd32(bytes.data() + t.offset);
    uint64_t guid;
    std::memcpy(&guid, bytes.data(), 8);
    if (const auto a = anchors_.find(guid); a != anchors_.end() && a->second.type == index_type) {
        ++t.known;
        t.kept += a->second.text == text && a->second.id == rd32(bytes.data() + 40);
    }
    if (!text) return;
    objects_.push_back({static_cast<uint64_t>(index_type) << 32 | rd32(bytes.data() + 40), text});
    if (!t.minor) return;
    for (size_t i = 0; i < files.size(); ++i) {
        if (std::find(files.begin(), files.begin() + i, files[i]) != files.begin() + i) continue;
        objects_.push_back({kFileUse | uses_.size(), text});
        uses_.push_back({index_type, files[i]});
    }
}

ContentTextNames TextNameScan::finish(const TextSource& source, std::span<const uint32_t> file_refs, std::vector<uint32_t>* refused) {
    ContentTextNames out;
    std::vector<Object> objects = std::move(objects_);
    objects_.clear();
    const std::vector<FileUse> uses = std::move(uses_);
    uses_.clear();
    const auto type_of = [&](const Object& o) {
        return o.key & kFileUse ? uses[o.key & ~kFileUse].type : static_cast<uint32_t>(o.key >> 32);
    };
    const auto trusted = [&](uint32_t type) {
        const Type& t = types_[type];
        return t.kept >= 2 && t.kept * 2 >= t.known;   // a patch can change a name or two, not most
    };
    for (const auto& [type, t] : types_)
        if (!trusted(type) && refused) refused->push_back(type);
    std::erase_if(objects, [&](const Object& o) { return !trusted(type_of(o)); });
    failed_ = !source.read || !source.manifest.per_file;
    if (failed_) return out;

    // By text, so each strs file is read once and each text is kept once.
    std::sort(objects.begin(), objects.end(), [](const Object& a, const Object& b) {
        return a.text != b.text ? a.text < b.text : a.key < b.key;
    });
    const uint32_t per_file = source.manifest.per_file;
    const castlemist::skeys::Snapshot keys = castlemist::skeys::snapshot();
    std::unordered_map<std::string, uint32_t> seen;
    std::wstring wide;
    for (size_t i = 0; i < objects.size();) {
        const uint32_t first = objects[i].text / per_file * per_file;
        size_t end = i;
        while (end < objects.size() && objects[end].text - first < per_file) ++end;
        const uint32_t file = source.manifest.file_of(first, source.language);
        std::vector<uint8_t> bytes;
        try {
            if (file) bytes = source.read(file);
        } catch (const std::exception&) {
            failed_ = true;
        }
        const StrsRecords records(bytes);
        while (i < end) {
            const uint32_t text = objects[i].text, at = text - first;
            std::string name;
            if (at < records.at.size()) {
                if (!records.plain(at, wide))   // locked: only with a key the user's game gave
                    wide = castlemist::skeys::decode_record_text(keys, bytes.data(), bytes.size(), first, at);
                name = clean_text_name(utf8(wide));
            }
            uint32_t slot = 0;
            if (!name.empty()) {
                const auto [it, fresh] = seen.try_emplace(name, static_cast<uint32_t>(out.names_.size()));
                if (fresh) out.names_.push_back(name);
                slot = it->second;
            }
            for (; i < end && objects[i].text == text; ++i) {
                if (name.empty()) continue;
                if (!(objects[i].key & kFileUse)) {
                    out.rows_.push_back({objects[i].key, slot});
                    continue;
                }
                const FileUse& u = uses[objects[i].key & ~kFileUse];
                if (u.file_ref < file_refs.size() && file_refs[u.file_ref])
                    out.files_.push_back({file_refs[u.file_ref], static_cast<uint16_t>(u.type), 1, slot});
            }
        }
    }
    std::sort(out.rows_.begin(), out.rows_.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
    // Two objects of a minor type can share an id: that id then says nothing.
    size_t kept = 0;
    for (size_t i = 0; i < out.rows_.size();) {
        size_t end = i + 1;
        while (end < out.rows_.size() && out.rows_[end].key == out.rows_[i].key) ++end;
        if (end == i + 1 || !types_[static_cast<uint32_t>(out.rows_[i].key >> 32)].minor) out.rows_[kept++] = out.rows_[i];
        i = end;
    }
    out.rows_.resize(kept);

    // A file's names: each once, with how many objects have it.
    const auto same = [](const auto& a, const auto& b) { return a.file == b.file && a.type == b.type && a.name == b.name; };
    std::sort(out.files_.begin(), out.files_.end(), [](const auto& a, const auto& b) {
        return a.file != b.file ? a.file < b.file : a.type != b.type ? a.type < b.type : a.name < b.name;
    });
    kept = 0;
    for (size_t i = 0; i < out.files_.size(); ++i) {
        if (kept && same(out.files_[kept - 1], out.files_[i])) out.files_[kept - 1].objects += out.files_[kept - 1].objects < 0xFFFF;
        else out.files_[kept++] = out.files_[i];
    }
    out.files_.resize(kept);
    std::sort(out.files_.begin(), out.files_.end(), [&](const auto& a, const auto& b) {
        if (a.file != b.file) return a.file < b.file;
        if (a.type != b.type) return types_[a.type].rank < types_[b.type].rank;
        return a.objects != b.objects ? a.objects > b.objects : out.names_[a.name] < out.names_[b.name];
    });
    out.files_.shrink_to_fit();
    out.rows_.shrink_to_fit();
    out.names_.shrink_to_fit();
    return out;
}

} // namespace castlemist::cmap
