/// @file
/// @brief Every content object of an archive in one compact store: the one loader for all
///        content packs, and the folder tree the objects sit in.
///
/// The packs have contiguous file ids from the root pack (CONTENT_ROOT_FILE_ID), whose type,
/// namespace and file tables serve them all. load_content_objects() reads them one at a time
/// through a callback, so it needs no archive type and can run on any thread; the store it
/// makes never changes, so any number of threads may read it.
///
/// An object is a row number (0 .. size()-1) while the store lives. Its lasting name is its
/// ContentObjectId: the pack's file id and the object's offset in it.
#pragma once

#include "castlemist/format/content_objects.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::cschema {

/// One pack as walk_content_packs hands it on.
struct ContentPackRows {
    uint32_t file_id = 0;
    std::span<const uint8_t> bytes;      ///< the decompressed pack; gone after the call
    std::vector<ContentObjectRow> rows;  ///< its objects, in index order
};

/// Reads a pack's decompressed bytes by file id; empty when the archive has none.
using ReadContentPack = std::function<std::vector<uint8_t>(uint32_t file_id)>;

/// Hands every content pack to @p take, in file id order, from the root pack @p root on. It
/// ends at the first file id that is not a content pack. @p stop is asked before each pack;
/// false when it said to stop.
bool walk_content_packs(std::span<const uint8_t> root, const ContentMetadata& metadata, const ReadContentPack& read_pack,
                        const std::function<void(ContentPackRows&&)>& take, const std::function<bool()>& stop = {});

/// An object's lasting id.
struct ContentObjectId {
    uint32_t pack_file_id = 0;
    uint32_t offset = 0;
    bool operator==(const ContentObjectId&) const = default;
};

class ContentObjectStore {
public:
    static constexpr uint32_t kNone = 0xFFFFFFFF;

    /// A folder of the tree. Its folders and objects are ranges of the store's own arrays.
    struct Folder {
        std::string_view name;        ///< its own segment; "~" and the code when not proven
        uint32_t parent = kNone;      ///< a folder number
        bool name_proven = false;     ///< of this segment
        bool path_proven = false;     ///< of every segment
        uint32_t first_child = 0, child_count = 0;
        uint32_t first_object = 0, object_count = 0;
    };

    size_t size() const { return objects_.size(); }

    uint32_t type(uint32_t object) const { return objects_[object].type; }
    /// The folder the object is shown in: its top object's for a part.
    uint32_t folder_of(uint32_t object) const {
        const uint32_t top = objects_[object].top;
        return objects_[top == kNone ? object : top].folder;
    }
    /// The object this one is a part of; kNone for a top object. A top object is never a part.
    uint32_t top(uint32_t object) const { return objects_[object].top; }
    bool name_proven(uint32_t object) const { return objects_[object].proven; }
    std::optional<uint32_t> uid(uint32_t object) const;
    std::optional<uint32_t> data_id(uint32_t object) const;
    /// The stored five-character code; empty when the object stores no name.
    std::string name_code(uint32_t object) const;
    /// Type, folder and name (content_objects.h). The folder is a view into this store.
    ContentObjectLabel label(uint32_t object) const;

    ContentObjectId id(uint32_t object) const;
    /// The object with @p id, or kNone.
    uint32_t find(const ContentObjectId& id) const;

    /// The parts of a top object, in the pack's order.
    std::span<const uint32_t> parts(uint32_t top) const;

    size_t folder_count() const { return folders_.size(); }
    const Folder& folder(uint32_t folder) const { return folders_[folder]; }
    /// The dotted path of a folder.
    std::string_view folder_path(uint32_t folder) const;
    std::span<const uint32_t> root_folders() const { return roots_; }
    /// A folder's folders: readable names first, A to Z, then the codes.
    std::span<const uint32_t> child_folders(uint32_t folder) const;
    /// A folder's top objects: readable names first, A to Z, then codes and numbers by type.
    std::span<const uint32_t> folder_objects(uint32_t folder) const;
    /// Every folder, parents before their children.
    std::span<const uint32_t> folders_top_down() const { return top_down_; }

    /// The files an object uses itself (not those of its parts).
    std::vector<uint32_t> files(uint32_t object) const;
    /// The objects that use a file themselves, in store order.
    std::vector<uint32_t> users_of(uint32_t file_id) const;

    /// Every object's name (label().name) in lower case, each with a '\n' after it. Object
    /// n's starts at name_start(n). A search runs over this one text.
    std::string_view lower_names() const { return names_; }
    size_t name_start(uint32_t object) const { return name_at_[object]; }
    /// The object whose name holds position @p at of lower_names().
    uint32_t object_at(size_t at) const;

    /// The types that objects have, ascending.
    std::span<const uint32_t> types() const { return types_; }
    std::span<const uint32_t> pack_file_ids() const { return packs_; }
    size_t part_count() const { return parts_.size(); }
    size_t file_use_count() const { return uses_.size(); }
    /// About how many bytes the store holds.
    size_t memory_bytes() const;

private:
    friend struct ContentStoreBuilder;
    ContentObjectStore() = default;

    struct Object {
        uint32_t type = 0;
        uint32_t offset = 0;
        uint32_t folder = 0;
        uint32_t top = kNone;
        uint32_t uid = 0;
        uint32_t data_id = 0;
        uint32_t code = 0;        ///< the name code's five characters as a number
        uint8_t pack = 0;
        bool has_code = false, proven = false;
        uint8_t has_ids = 0;      ///< 1: uid, 2: data id
    };
    struct Use {
        uint32_t object = 0;
        uint32_t file_id = 0;
    };

    std::vector<Object> objects_;
    std::vector<uint32_t> packs_;       ///< file id by pack number
    std::vector<uint32_t> pack_first_;  ///< first object by pack number, and the end
    std::unique_ptr<ContentObjectIndex> index_;
    std::vector<Folder> folders_;
    std::vector<uint32_t> roots_, children_, top_down_;
    std::vector<uint32_t> order_;       ///< top objects by folder, sorted for display
    std::vector<uint32_t> parts_;       ///< parts, by their top object
    std::vector<Use> uses_;             ///< by object
    std::vector<uint32_t> uses_by_file_;  ///< numbers of uses_, by file id
    std::string names_;
    std::vector<uint32_t> name_at_;     ///< by object, and the end
    std::vector<uint32_t> types_;
};

struct ContentStoreLoad {
    std::shared_ptr<const ContentObjectStore> store;  ///< null when it failed or was stopped
    std::string error;
    bool stopped = false;
};

/// Reads every content pack into a store. @p progress(done) runs after each pack. @p stop is
/// asked before each pack and between the steps after the last one. The name tables are the
/// shipped ones unless given (tests).
ContentStoreLoad load_content_objects(const ReadContentPack& read_pack, const std::function<void(size_t done)>& progress = {},
                                      const std::function<bool()>& stop = {},
                                      std::string_view object_table = known_object_table(),
                                      std::string_view namespace_table = known_namespace_table());

/// A before B as a person sorts them: "cave 9" before "cave 10". Both in lower case.
bool natural_less(std::string_view a, std::string_view b);

} // namespace castlemist::cschema
