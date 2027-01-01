/// @file
/// @brief The object tree: every content object of the archive in its folders, as
///        ArenaNet's own Content Explorer shows them. Below the Slint surface.
/// @ingroup ui
///
/// Four parts:
///   - filter_content_tree(): which objects pass the type, name and file filters, and how
///     many each folder then holds. Pure; runs on the session's worker.
///   - ContentTreeRows: what is open, the rows on show and the arrow keys. Pure.
///   - content_tree_detail(): what the card says about the row picked. Pure.
///   - ContentTreeSession: reads the store (format/content_object_store.h) and filters it on
///     a worker. UI thread calls only; nothing waits.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_text_names.h"

namespace castlemist::ui::shell {

using castlemist::cschema::ContentObjectStore;

// -------------------------------------------------------------- filter --

enum class TreeShow {
    All,           ///< every object
    NamedFolders,  ///< objects in folders whose whole path is known
    NamedObjects,  ///< objects whose own name is known
};

struct TreeFilter {
    /// Part of a type's label ("skill"), or its number ("106", "type 106").
    std::string type;
    std::string name;                 ///< part of the name or code of the object or a folder above it, any case
    TreeShow show = TreeShow::All;
    std::vector<uint32_t> files;      ///< not empty: only objects that use one of these files
    /// Something was typed or a file was picked: the hits are opened (TreeShow alone is not).
    bool narrowed() const;
    bool operator==(const TreeFilter&) const = default;
};

/// The result of one filter over one store.
struct TreeView {
    TreeFilter filter;
    /// Per object: kHit when it passed, kShown when it is a top object with a row (it or one
    /// of its parts passed).
    static constexpr uint8_t kHit = 1, kShown = 2;
    std::vector<uint8_t> state;
    std::vector<uint32_t> folder_count;  ///< top objects with a row, in the folder and below it
    size_t hits = 0;                     ///< objects that passed, parts too
    size_t shown = 0;                    ///< top objects with a row
    size_t types = 0;                    ///< types the type filter names
    double ms = 0;
    /// Whether part @p part of a shown object has a row under it.
    bool part_shown(const ContentObjectStore& s, uint32_t part) const {
        return (state[part] & kHit) || (filter.show != TreeShow::NamedObjects && (state[s.top(part)] & kHit));
    }
};
/// Null when @p stop said to stop.
std::shared_ptr<const TreeView> filter_content_tree(const ContentObjectStore& store, const TreeFilter& filter,
                                                    const std::function<bool()>& stop = {});

// ---------------------------------------------------------------- rows --

struct TreeRow {
    enum Kind : uint8_t { Folder, Object, Part };
    uint32_t id = ContentObjectStore::kNone;  ///< a folder or an object of the store
    uint16_t depth = 0;
    Kind kind = Folder;
    bool operator==(const TreeRow&) const = default;
};

enum class TreeKey { Up, Down, PageUp, PageDown, Home, End, Left, Right };

class ContentTreeRows {
public:
    /// Shows @p view of @p store. What was open stays open while no filter is typed; a
    /// narrowed view opens the folders of its hits when there are not too many.
    void show(std::shared_ptr<const ContentObjectStore> store, std::shared_ptr<const TreeView> view);
    void clear();

    const std::vector<TreeRow>& rows() const { return rows_; }
    const ContentObjectStore* store() const { return store_.get(); }
    const TreeView* view() const { return view_.get(); }

    bool can_open(const TreeRow& r) const;
    bool is_open(const TreeRow& r) const;
    void toggle(size_t row);
    /// Opens what is above the object (or folder) and gives its row; -1 when the view leaves
    /// it out. For an object, Object and Part mean the same.
    int reveal(TreeRow::Kind kind, uint32_t id);
    int row_of(TreeRow::Kind kind, uint32_t id) const;
    /// The row a key goes to from @p row (-1: none yet). Right opens a closed row, then goes
    /// in; Left closes an open one, then goes out. @p page is the number of rows on show.
    int key(TreeKey k, int row, int page);

private:
    void rebuild();
    void add_folder(uint32_t folder, uint16_t depth);
    std::vector<uint8_t>& open_folders();
    /// An object that is only there for its parts starts open.
    bool open_by_default(uint32_t object) const { return !(view_->state[object] & TreeView::kHit); }
    bool has_shown_part(uint32_t object) const;

    std::shared_ptr<const ContentObjectStore> store_;
    std::shared_ptr<const TreeView> view_;
    std::vector<uint8_t> open_, filter_open_;    ///< by folder: while browsing, and in a narrowed view
    std::unordered_set<uint32_t> turned_;        ///< objects not in their default state
    std::vector<TreeRow> rows_;
};

/// What a row says.
struct TreeRowText {
    std::string type;       ///< "Skill", "Type 106"; "" for a folder
    std::string name;       ///< the name, the code ("~d2k9M"), "#123" or "no name"
    bool proven = false;    ///< the name is known, not a code
    std::string count;      ///< a folder's objects: "1,234"
    bool dim = false;       ///< shown only because one of its parts passed the filter
};
TreeRowText content_tree_row_text(const ContentObjectStore& store, const TreeView& view, const TreeRow& row);

/// "990,226 objects · 378,328 of them parts of another"; "12 of 990,226 objects".
std::string content_tree_summary(const ContentObjectStore& store, const TreeView& view);
/// Why a view has no rows: "No type is called \"foo\".", "Nothing matches."; "" with rows.
std::string content_tree_empty_note(const TreeView& view);

// -------------------------------------------------------------- detail --

struct TreeLink {
    enum Kind { None, File, Object, Folder } kind = None;
    uint32_t id = 0;
};
struct TreeField {
    std::string label, value;
    TreeLink link;
};
struct TreeFile {
    uint32_t file_id = 0;
    std::string note;       ///< "in its part Type 176 #42"; "" for the object's own
};
struct TreeDetail {
    std::string type, name;
    bool proven = false;
    std::vector<TreeField> fields;
    std::vector<TreeFile> files;
};
/// @p game_name: the public name for a type and its data id, "" for none; null: not asked.
TreeDetail content_tree_detail(const ContentObjectStore& store, const TreeRow& row,
                               const std::function<std::string(uint32_t type, uint32_t data_id)>& game_name = {});
/// A pack of the store's archive by file id, parsed; null when it does not read.
using TreePacks = std::function<std::shared_ptr<const castlemist::cntc::Pack>(uint32_t file_id)>;
/// The object's known fields (format/content_fields.h) as the card shows them, at most
/// kTreeFieldsShown. Reads its pack, and the texts.
std::vector<TreeField> content_tree_fields(const ContentObjectStore& store, uint32_t object, const TreePacks& packs,
                                           castlemist::cmap::GameTexts& texts);
constexpr size_t kTreeFieldsShown = 200;

/// "1282831:0x1f3a0".
std::string content_object_id_text(const castlemist::cschema::ContentObjectId& id);

// ------------------------------------------------------------- session --

/// How the session reads the archive, on its worker.
struct ContentTreeSource {
    virtual ~ContentTreeSource() = default;
    virtual std::vector<uint8_t> read_pack(uint32_t file_id) = 0;
    virtual size_t packs() const { return 0; }  ///< how many there are; 0 not known
    castlemist::cmap::TextSource texts;         ///< the game's texts; its read is empty when there are none
};
/// The open archive's content packs, gathered now (UI thread), read later. Null when no
/// archive is open.
std::unique_ptr<ContentTreeSource> content_tree_dat_source();

struct TreeFields {
    uint32_t object = ContentObjectStore::kNone;
    std::vector<TreeField> fields;
};

struct ContentTreeState {
    uint64_t serial = 0;
    bool loading = false;
    size_t packs_done = 0, packs_total = 0;
    double load_ms = 0;
    std::string error;
    std::shared_ptr<const ContentObjectStore> store;
    bool filtering = false;
    std::shared_ptr<const TreeView> view;  ///< of the last filter that finished
    std::shared_ptr<const TreeFields> fields;  ///< of the last object read_fields() finished
};

class ContentTreeSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;  ///< to the UI thread
        std::function<void()> changed;
    };
    explicit ContentTreeSession(Env env);
    /// cancel(), then waits for the worker: at most the pack it is reading.
    ~ContentTreeSession();
    ContentTreeSession(const ContentTreeSession&) = delete;
    ContentTreeSession& operator=(const ContentTreeSession&) = delete;

    const ContentTreeState& state() const;
    /// Reads the store once; a later call does nothing unless the last one failed. A null
    /// source sets the error.
    void load(std::unique_ptr<ContentTreeSource> source);
    /// The newest filter wins: one still running stops. Kept until the store is there.
    void set_filter(const TreeFilter& filter);
    /// Reads the object's fields into state().fields. A later call replaces it.
    void read_fields(uint32_t object);
    /// Stops without waiting and lets go of the store; nothing is posted after. finished()
    /// says when the worker ended.
    void cancel();
    bool finished() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// -------------------------------------------------------------- bridge --

/// The object tree in place of the content browser (the header's button).
bool content_tree_view();
void set_content_tree_view(bool on);
/// The classic pane holds a content pack.
bool content_entry_open();
/// The base id of the root content pack in the open archive; 0 for none.
uint32_t content_root_base();
/// The public (web API) name of a content object, when it was downloaded; "" otherwise.
std::string content_object_game_name(uint32_t type, uint32_t data_id);

} // namespace castlemist::ui::shell
