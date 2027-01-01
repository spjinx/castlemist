/// @file
/// @brief Content objects (the leaf entries of the content tree): their stored name codes,
/// the recovered names that ship with the program, and one lookup that labels an object.
///
/// docs/research/gw2-content-objects.md says how the names were found and how sure they are.
#pragma once

#include "castlemist/format/content_names.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/content_type_names.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace castlemist::cschema {

/// One object of a content pack, as the pack's index (array 3) lists it.
struct ContentObjectRow {
    uint32_t type = 0;             ///< Row of the type table (array 0 of the root pack).
    uint32_t namespace_index = 0;  ///< Row of the namespace table: the object's folder.
    uint32_t offset = 0;           ///< The object's first byte in the pack's content.
    std::optional<uint32_t> uid;      ///< Absent when the type has no uid field.
    std::optional<uint32_t> data_id;  ///< Absent when the type has no data id field.
    /// The five-character hash of the object's own name. Empty when the type has no name
    /// field or the object's name is null.
    std::string name_code;
    /// The first half of the stored name: the code of the object's folder. Empty exactly
    /// when name_code is.
    std::string folder_code;
    /// The index row of the top object this one is a part of; absent for a top object.
    std::optional<uint32_t> root_index;
};

/// Every object of one decompressed pack, in index order. The type's name field (array 0,
/// nameOffset) holds a pointer to a slot that the pack's string fixups (array 7) mark; that
/// slot's string is "<folder code>.<object code>". The slot can lie after another object,
/// so the object's own byte range must not be searched for it.
///
/// @p types and @p namespaces come from the root pack (parse_content_metadata). A name
/// whose first half is not the code of the object's own namespace row is left empty.
/// Nullopt when the bytes are not a cntc pack or an array runs outside the chunk.
std::optional<std::vector<ContentObjectRow>> read_content_objects(
    std::span<const uint8_t> decompressed, std::span<const ContentTypeInfo> types,
    std::span<const ContentNamespace> namespaces);

/// The same rows for a caller that holds one pack and not the root pack's tables. Every
/// type with a name keeps it 24 bytes in, as a pointer the pack's local fixups (array 4)
/// mark, so the field is read there when such a fixup sits on it. In the game's archive
/// this finds the same name as the type table for every object (990,226 of 990,226). The
/// folder half is not checked, and uid and data id are left out.
std::optional<std::vector<ContentObjectRow>> read_content_objects_untyped(
    std::span<const uint8_t> decompressed);

/// The code name a browser shows for row @p index of @p rows.
struct ContentCodeName {
    std::string text;        ///< "<folder code>.<object code>", or empty.
    bool from_root = false;  ///< The object stores no name; this is its top object's.
};

/// The object's own stored name. An object without one (its type has no name field, or the
/// name is null) is a part of another object: it gets the name of that top object, which
/// is also where its files belong. Empty when neither has a name.
ContentCodeName content_code_name(std::span<const ContentObjectRow> rows, size_t index);

/// The file ids of a pack's file reference table (array 2). The root pack holds the one table
/// that every pack's objects point into; 0 stands for an unset slot. Empty when the pack has
/// no such table or it does not read.
std::vector<uint32_t> read_content_file_refs(std::span<const uint8_t> decompressed);

/// A file that the object at index row @c row uses.
struct ContentObjectFile {
    uint32_t row = 0;
    uint32_t file_id = 0;
    uint32_t at = 0;      ///< where in the object its (first) reference lies
};

/// The files each object of a pack uses, by row, each file once per object in the order the
/// object holds them. A reference (array 6) belongs to the object whose bytes it lies in: a
/// file used by a part is the part's. @p every: every reference, so a file the object names
/// twice is there twice. Nullopt when an array runs outside the chunk.
std::optional<std::vector<ContentObjectFile>> read_content_object_files(
    std::span<const uint8_t> decompressed, std::span<const uint32_t> file_refs, bool every = false);

/// Fields that hold a folder's code and nothing else, such as a map's to the folder with its
/// world: the place in the pack's content and the code, by place. Empty when it does not read.
std::vector<std::pair<uint32_t, std::string>> read_content_folder_codes(std::span<const uint8_t> decompressed);

/// The pack's content (array 10), which the objects' offsets count into. A view of
/// @p decompressed; empty when it is no pack.
std::span<const uint8_t> content_bytes(std::span<const uint8_t> decompressed);

/// A pointer in the object at index row @c row to a place in a content pack.
struct ContentObjectLink {
    uint32_t row = 0;
    uint32_t at = 0;      ///< where in the object the pointer lies
    uint32_t pack = 0;    ///< the target's pack, counted from the root pack
    uint32_t offset = 0;  ///< the target's place in that pack's content
};

/// Every pointer of a pack's objects, by row and place: those inside the pack (array 4), to
/// other packs (array 5) and to objects the game keeps track of (array 8). The pack itself is
/// @p pack. The pointers inside an object, to its own parts, are among them. Nullopt when an
/// array runs outside the chunk.
std::optional<std::vector<ContentObjectLink>> read_content_object_links(
    std::span<const uint8_t> decompressed, uint32_t pack);

/// The recovered object names that ship with the program (tools/object_names/recover.py).
/// Lines: "@code" starts the folder whose namespace row carries that code; a plain line is
/// one name; "base<TAB>width<TAB>ranges" is a numbered run (base, then each number of
/// "2-9,12" padded with zeros to width).
std::string_view known_object_table();

/// The names of a table, keyed by what an object stores: its folder's code and the hash of
/// the name. A name therefore only ever labels an object whose stored code is its hash.
class ContentObjectNames {
public:
    /// A table with a bad line is refused whole: a name before the first "@code", a code
    /// that is not five base64 characters, a name that is empty, padded with spaces, over
    /// 96 characters or not printable ASCII, a run that does not parse or has over 100,000
    /// numbers, or more than 2,000,000 names in all.
    explicit ContentObjectNames(std::string_view table = known_object_table());

    bool refused() const { return refused_; }
    size_t size() const { return names_.size(); }

    /// The name of the object with @p object_code in the folder with @p folder_code; empty
    /// when the table has none.
    std::string_view find(std::u16string_view folder_code, std::string_view object_code) const;

private:
    std::unordered_map<uint64_t, uint32_t> by_key_;
    std::vector<std::string> names_;
    bool refused_ = false;
};

/// How one object is shown.
struct ContentObjectLabel {
    uint32_t type = 0;
    /// The dotted folder path. A segment whose name is not proven is "~" and its stored code.
    std::string_view folder;
    bool folder_proven = false;  ///< Every segment of the path is a hash-proven name.
    /// The proven name. Otherwise a stable stand-in: "~" and the stored code; without a
    /// stored name "#" and the uid; without a uid empty.
    std::string name;
    bool name_proven = false;
};

/// The one lookup for content objects: build it once from the root pack's namespace rows,
/// then label any object. No UI types, no I/O. Thread-safe once built.
class ContentObjectIndex {
public:
    explicit ContentObjectIndex(std::span<const ContentNamespace> namespaces,
                                std::string_view object_table = known_object_table(),
                                std::string_view namespace_table = known_namespace_table());

    ContentObjectLabel label(const ContentObjectRow& object) const;

    /// The folder path of a namespace row (see ContentObjectLabel::folder); empty when the
    /// row is outside the table.
    std::string_view folder(uint32_t namespace_index) const;
    bool folder_proven(uint32_t namespace_index) const;

    const ContentObjectNames& names() const { return names_; }
    size_t proven_folders() const { return proven_folders_; }

private:
    std::vector<std::string> folders_;
    std::vector<bool> folder_proven_;
    std::vector<std::u16string> codes_;
    ContentObjectNames names_;
    size_t proven_folders_ = 0;
};

} // namespace castlemist::cschema
