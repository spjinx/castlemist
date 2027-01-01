/// @file
/// @brief Synthetic content packs (cntc) for tests, and one small content database.

#pragma once

#include "castlemist/format/content_map.h"
#include "castlemist/format/content_object_store.h"

#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace castlemist::test {

struct PackPointer {
    uint32_t at = 0;     ///< where in the object
    uint32_t pack = 0;   ///< the target's pack, counted from the root pack
    uint32_t row = 0;    ///< the target, a row of that pack
    uint32_t into = 0;   ///< how far into it
};

struct PackObject {
    uint32_t type = 0;
    uint32_t folder = 0;               ///< namespace row
    std::u16string name;               ///< stored as its hash; empty: no name
    uint32_t uid = 0, data_id = 0;
    std::optional<uint32_t> part_of = {};   ///< a row of the same pack
    std::vector<uint32_t> file_slots = {};  ///< rows of the root pack's file table, up to 4
    std::vector<PackPointer> pointers = {}; ///< they and the words win over what lies at their place
    std::vector<std::pair<uint32_t, uint32_t>> words = {};   ///< place, value
    std::vector<std::pair<uint32_t, uint32_t>> files_at = {};   ///< place, row of the file table
    std::vector<std::pair<uint32_t, std::u16string>> texts_at = {};   ///< place, a string as it is stored
    /// Where it lies when it has no place of its own: a row and how far into it.
    std::optional<std::pair<uint32_t, uint32_t>> within = {};
};

struct PackFolder {
    std::u16string path;  ///< the whole dotted path, or the stored code itself (is_code)
    std::optional<uint32_t> parent;
    bool is_code = false;
    std::u16string code() const {
        if (is_code) return path;
        const auto c = cschema::mangle_name(path);
        return {c.begin(), c.end()};
    }
};

/// The bytes of one pack. The type, folder and file tables belong in the root pack.
class PackWriter {
public:
    static constexpr uint32_t kObjectBytes = 72;
    uint32_t object_bytes = kObjectBytes;   ///< the same in every pack that points at another
    uint32_t pack = 0;                      ///< this one's place, for its pointers

    /// @p types: how many types the type table lists; 0 writes no tables (not the root pack).
    std::vector<uint8_t> write(const std::vector<PackObject>& objects, const std::vector<PackFolder>& folders, uint32_t types = 0,
                               const std::vector<uint32_t>& files = {}) {
        d_.assign(28 + 4 + 11 * 12, 0);
        std::memcpy(d_.data(), "PF", 2);
        d_[2] = 4;  // 64-bit pointers
        d_[6] = 12;
        std::memcpy(d_.data() + 8, "cntc", 4);
        std::memcpy(d_.data() + 12, "Main", 4);
        if (types) write_types(types);
        if (types) write_folders(folders);
        if (!files.empty()) write_files(files);

        std::vector<uint8_t> index, content(objects.size() * object_bytes, 0);
        std::vector<uint32_t> pointers, others, name_slots, file_slots;
        std::vector<std::u16string> names;
        for (uint32_t i = 0; i < objects.size(); ++i) {
            const PackObject& o = objects[i];
            const uint32_t at = o.within ? o.within->first * object_bytes + o.within->second : i * object_bytes;
            for (const uint32_t v : {o.type, at, o.folder, o.part_of.value_or(0xFFFFFFFFu)}) add32(index, v);
            put32(content, at + 20, o.uid);
            put32(content, at + 40, o.data_id);
            if (!o.name.empty()) {
                put32(content, at + 24, at + 48);  // the name field points at the slot
                pointers.push_back(at + 24);
                put32(content, at + 48, static_cast<uint32_t>(names.size()));
                name_slots.push_back(at + 48);
                const auto code = cschema::mangle_name(o.name);
                const std::u16string folder = o.folder < folders.size() ? folders[o.folder].code() : std::u16string(u"AAAAA");
                names.push_back(folder + u"." + std::u16string(code.begin(), code.end()));
            }
            for (uint32_t k = 0; k < o.file_slots.size(); ++k) {
                put32(content, at + 52 + 4 * k, o.file_slots[k]);
                file_slots.push_back(at + 52 + 4 * k);
            }
            for (const PackPointer& p : o.pointers) {
                put32(content, at + p.at, p.row * object_bytes + p.into);
                if (p.pack == pack) {
                    pointers.push_back(at + p.at);
                } else {
                    others.push_back(at + p.at);
                    others.push_back(p.pack);
                }
            }
            for (const auto& [place, value] : o.words) put32(content, at + place, value);
            for (const auto& [place, slot] : o.files_at) {
                put32(content, at + place, slot);
                file_slots.push_back(at + place);
            }
            for (const auto& [place, text] : o.texts_at) {
                put32(content, at + place, static_cast<uint32_t>(names.size()));
                name_slots.push_back(at + place);
                names.push_back(text);
            }
        }
        add_array(3, static_cast<uint32_t>(objects.size()), index);
        add_words(4, pointers);
        if (!others.empty()) {
            std::vector<uint8_t> v;
            for (const uint32_t w : others) add32(v, w);
            add_array(5, static_cast<uint32_t>(others.size() / 2), v);
        }
        add_words(6, file_slots);
        add_words(7, name_slots);
        if (!names.empty()) add_array(9, static_cast<uint32_t>(names.size()), texts(names, 8));
        add_array(10, static_cast<uint32_t>(content.size()), content);
        put32(d_, 16, static_cast<uint32_t>(d_.size() - 20));  // the chunk's size, after this field
        return d_;
    }

private:
    std::vector<uint8_t> d_;

    static void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) { std::memcpy(v.data() + at, &x, 4); }
    static void add32(std::vector<uint8_t>& v, uint32_t x) {
        v.resize(v.size() + 4);
        put32(v, v.size() - 4, x);
    }
    void add_array(int index, uint32_t count, const std::vector<uint8_t>& bytes) {
        const size_t field = 28 + 4 + static_cast<size_t>(index) * 12;
        const uint64_t rel = d_.size() - (field + 4);
        d_.insert(d_.end(), bytes.begin(), bytes.end());
        put32(d_, field, count);
        std::memcpy(d_.data() + field + 4, &rel, 8);
    }
    void add_words(int index, const std::vector<uint32_t>& words) {
        if (words.empty()) return;
        std::vector<uint8_t> v;
        for (const uint32_t w : words) add32(v, w);
        add_array(index, static_cast<uint32_t>(words.size()), v);
    }
    /// Rows of @p stride bytes that start with a self-relative pointer; the texts after them.
    static std::vector<uint8_t> texts(const std::vector<std::u16string>& t, size_t stride) {
        std::vector<uint8_t> v(t.size() * stride, 0);
        for (size_t i = 0; i < t.size(); ++i) {
            const uint64_t rel = v.size() - i * stride;
            std::memcpy(v.data() + i * stride, &rel, 8);
            for (const char16_t c : t[i] + std::u16string(1, u'\0')) {
                v.push_back(static_cast<uint8_t>(c));
                v.push_back(static_cast<uint8_t>(c >> 8));
            }
        }
        return v;
    }
    void write_types(uint32_t count) {
        std::vector<uint8_t> v;
        for (uint32_t t = 0; t < count; ++t) {
            const bool bare = t == 88;  // a type with no fields, for objects without anything
            for (const uint32_t at : {0u, 20u, 40u, 24u}) add32(v, bare && at ? 0xFFFFFFFFu : at);
            v.push_back(0);
        }
        add_array(0, count, v);
    }
    void write_folders(const std::vector<PackFolder>& folders) {
        std::vector<std::u16string> codes;
        for (const PackFolder& f : folders) codes.push_back(f.code());
        std::vector<uint8_t> v = texts(codes, 16);
        for (size_t i = 0; i < folders.size(); ++i) {
            put32(v, i * 16 + 8, 1);
            put32(v, i * 16 + 12, folders[i].parent.value_or(0xFFFFFFFFu));
        }
        add_array(1, static_cast<uint32_t>(folders.size()), v);
    }
    void write_files(const std::vector<uint32_t>& files) {
        std::vector<uint8_t> v(files.size() * 8, 0);
        for (size_t i = 0; i < files.size(); ++i) {
            if (!files[i]) continue;  // an unset slot is a null pointer
            const uint64_t rel = v.size() - i * 8;
            std::memcpy(v.data() + i * 8, &rel, 8);
            const uint32_t low = (files[i] - 1) % 0xFF00 + 0x100, high = (files[i] - 1) / 0xFF00 + 0x100;
            for (const uint32_t w : {low, high, 0u}) {
                v.push_back(static_cast<uint8_t>(w));
                v.push_back(static_cast<uint8_t>(w >> 8));
            }
        }
        add_array(2, static_cast<uint32_t>(files.size()), v);
    }
};

/// The stored code of an object name.
inline std::string code_text(std::u16string_view name) {
    const auto c = cschema::mangle_name(name);
    return {c.begin(), c.end()};
}

/// A content database of two packs, nine objects:
///
///   Gw2
///     Empty
///     Skills          3 Skill Fireball (file 300), 4 Skill ~code of "Secret"
///     World
///       Tyria         0 Type 87 Cave 10 (files 100, 70000), its part 2 (Skill #3: 300, 100),
///                     1 Type 87 Cave 9
///       ~Zz9+/        5 Skill ~code of "Hidden", 6 Map Harbor, 7 Type 88 with no name
///   (no folder)       8 Skill #9
struct SmallContent {
    std::vector<PackFolder> folders{
        {u"Gw2", std::nullopt},   {u"Gw2.World", 0u},  {u"Gw2.World.Tyria", 1u},
        {u"Zz9+/", 1u, true},     {u"Gw2.Skills", 0u}, {u"Gw2.Empty", 0u},
    };
    std::vector<uint32_t> files{0, 100, 70000, 300};
    std::vector<uint8_t> root = PackWriter().write(
        {
            {87, 2, u"Cave 10", 1, 0, std::nullopt, {1, 2}},
            {87, 2, u"Cave 9", 2, 0, std::nullopt, {0}},
            {64, 2, u"", 3, 0, 0u, {3, 1}},
            {64, 4, u"Fireball", 4, 5501, std::nullopt, {3, 3}},
            {64, 4, u"Secret", 5, 0, std::nullopt, {}},
        },
        folders, 110, files);
    std::vector<uint8_t> second = PackWriter().write(
        {
            {64, 3, u"Hidden", 6, 0, std::nullopt, {}},
            {45, 3, u"Harbor", 7, 50, std::nullopt, {}},
            {88, 3, u"", 0, 0, std::nullopt, {}},
            {64, 99, u"", 9, 0, std::nullopt, {}},
        },
        folders);

    std::vector<uint8_t> read(uint32_t file_id) const {
        if (file_id == cschema::CONTENT_ROOT_FILE_ID) return root;
        if (file_id == cschema::CONTENT_ROOT_FILE_ID + 1) return second;
        return {};
    }
    static std::string object_names() {
        return "@" + code_text(u"Gw2.World.Tyria") + "\nCave 9\nCave 10\n@" + code_text(u"Gw2.Skills") + "\nFireball\n@Zz9+/\nHarbor\n";
    }
    static constexpr char kFolderNames[] = "Gw2\nGw2.World\nGw2.World.Tyria\nGw2.Skills\nGw2.Empty\n";

    cschema::ContentStoreLoad load() const {
        return cschema::load_content_objects([this](uint32_t id) { return read(id); }, {}, {}, object_names(), kFolderNames);
    }
};

} // namespace castlemist::test
