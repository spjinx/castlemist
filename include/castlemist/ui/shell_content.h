/// @file
/// @brief The browser shell's Game Content viewer (cntc), below the Slint surface.
/// @ingroup ui
///
/// Four parts:
///   - ContentDb: the archive's content packs as far as they are read, and links between
///     their objects. An immutable snapshot: any thread may read one.
///   - Row builders: the types, the objects of a type (with search), and one object's
///     fields as label, value and meaning. Pure, tested headless
///     (tests/test_ui_shell_content.cpp).
///   - ContentHistory: the place in the viewer (type, search, object, scroll) for each
///     step of the window's Back and Forward, and for the links followed inside it.
///   - ContentSession: three workers. One reads the packs, one searches and lists, one reads
///     the game's texts.
///
/// A file slot holds an index into the one fileRefs table the root pack carries, never a
/// file id (format/content_map.cpp measured it), so nothing here shows a file before that
/// table is read.
///
/// Nothing here opens a file: the shell opens a file link as a click in the main list
/// does (App::open_base), so the file gets its normal viewer.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/content_schema.h"

namespace castlemist::ui::shell {

// -------------------------------------------------------------- database --

/// One object: its pack's place in ContentDb::packs and where it begins there. Stays
/// valid from one snapshot to the next of the same archive.
struct ContentKey {
    int pack = -1;
    uint32_t begin = 0;
    bool ok() const { return pack >= 0; }
    bool operator==(const ContentKey&) const = default;
};

/// The archive's content packs in file id order. A pack not read yet, or that did not
/// read, keeps its slot: links between packs count the slots.
struct ContentDb {
    enum class State : uint8_t { Waiting, Read, Failed };
    std::vector<std::shared_ptr<const castlemist::cntc::Pack>> packs;
    std::vector<State> states;                ///< one per pack
    size_t anchor = static_cast<size_t>(-1);  ///< the pack with the fileRefs table; -1 unknown
    std::vector<castlemist::cschema::ContentTypeInfo> types;       ///< the anchor's type table
    std::vector<castlemist::cschema::ContentNamespace> folders;    ///< the anchor's namespaces
    std::vector<std::string> folder_names;    ///< hash-verified full names, "" for none (may be empty)
    bool complete = false;                    ///< nothing is Waiting any more
    bool all_listed = false;                  ///< packs lists every pack (an index was open)

    int pack_of_base(uint32_t base_id) const; ///< -1 for none
    const castlemist::cntc::Pack* pack(int i) const;
    const castlemist::cntc::Object* object(const ContentKey& k) const;
    uint32_t file_of(uint32_t file_ref_index) const;   ///< 0 unknown or unset
    bool files_known() const { return anchor < packs.size(); }
};

/// Where a link of an object goes.
struct ContentTarget {
    enum class State { Object, Inside, Waiting, Missing } state = State::Missing;
    ContentKey key;          ///< Object and Inside: the object
    uint32_t inside = 0;     ///< Inside: how far into it the link points
};
ContentTarget content_target(const ContentDb& db, const ContentKey& from, const castlemist::cntc::Ref& r);

// ----------------------------------------------------------------- names --

/// A type's readable name, from the one list (format/content_type_names.h). @c proven
/// false: our best reading, not shown to be right.
struct ContentTypeName {
    std::string text;     ///< "Skin"; "Type 301" when not known
    bool known = false;
    bool proven = false;
};
ContentTypeName content_type_label(uint32_t type);

/// The game's name for (type, API id): nullopt not looked up yet, "" none.
/// Called from the list worker too: must be thread safe.
using ContentNames = std::function<std::optional<std::string>(uint32_t type, uint32_t id)>;

struct ContentTitle {
    enum class From { Game, Map, Code, Id } from = From::Id;
    std::string text;
    bool pending = false;   ///< the game's name is still being looked up
};
/// The object's name: the game's own, a map's name in the file, its internal code name,
/// or its type and number ("Effect #25327"), in that order.
ContentTitle content_title(const ContentDb& db, const ContentKey& k, const ContentNames& names);
/// "vl8Av.4gynM", or "".
std::string content_code_name(const castlemist::cntc::Object& o);
/// The number the object goes by: its API / data id (+40) when its type has one, else its uid.
struct ContentId {
    uint32_t value = 0;
    bool api = false;       ///< the web API and chat links use it
    bool data = false;      ///< the type table gives the type a data id
};
ContentId content_id(const ContentDb& db, const ContentKey& k);

// ----------------------------------------------------------------- lists --

struct ContentTypeRow {
    int type = -1;          ///< -1: all types
    ContentTypeName name;
    size_t count = 0;
};
/// All types, then the named ones A to Z, then the rest by number. @p pack -1: every pack.
std::vector<ContentTypeRow> content_type_rows(const ContentDb& db, int pack);

struct ContentQuery {
    int pack = -1;          ///< -1: every pack
    int type = -1;          ///< -1: every type
    std::string text;       ///< in the name, code name, text or ids; case ignored
    bool by_name = false;   ///< named first, A to Z; else by number
    bool operator==(const ContentQuery&) const = default;
};
/// The objects that match. A number matches its exact id first. @p stop ends it early
/// (the result is then of no use).
std::vector<ContentKey> content_objects(const ContentDb& db, const ContentQuery& q, const ContentNames& names,
                                        const std::function<bool()>& stop = {});
/// "ID 6506 · 2 files · 5 links"
std::string content_object_note(const ContentDb& db, const ContentKey& k);

// ---------------------------------------------------------------- fields --

struct ContentFieldRow {
    enum class Kind { Head, Fact, File, Object, Unknown } kind = Kind::Fact;
    std::string label;      ///< "Rarity", "Field +176"
    std::string value;      ///< File: the file id; Object: its number (the shell adds the names)
    std::string note;       ///< what the value means, or ""
    bool proven = true;     ///< false: the label was not checked against the game
    bool link = false;      ///< a click goes there
    uint32_t file_id = 0;   ///< File
    ContentKey target;      ///< Object
    uint32_t text = 0;      ///< the value is this text of the game (put_content_texts)
    uint32_t label_text = 0;   ///< so is the label
};
/// One object as rows: what it is, its known fields (format/content_fields.h), its files, its links to other objects, its text, and
/// last every part of it nothing is known about. Runs of zeros are one row. Never more
/// than @p max_unknown unknown rows; a last row then says how many are left out.
std::vector<ContentFieldRow> content_field_rows(const ContentDb& db, const ContentKey& k, size_t max_unknown = 4000);

/// Texts of the game by number, as far as they were read.
using ContentTexts = std::unordered_map<uint32_t, castlemist::cmap::GameText>;
/// Puts @p texts in the rows that wait for one, and returns the numbers still missing.
std::vector<uint32_t> put_content_texts(std::vector<ContentFieldRow>& rows, const ContentTexts& texts);

// --------------------------------------------------------------- history --

/// A place in the viewer: all it takes to show the same view again.
struct ContentPlace {
    ContentQuery query;
    ContentKey object;
    float type_y = 0, list_y = 0, field_y = 0;  ///< the lists' scroll offsets
    int field = -1;                             ///< the picked field row
    int step = 0;                               ///< narrow window: 0 types, 1 objects, 2 object
    bool operator==(const ContentPlace&) const = default;
};

/// The places of every visit to the viewer. A visit is one step of the window's own
/// history (App::history_at); inside it, each followed object link is a step of its own.
class ContentHistory {
public:
    /// The window's history drops its steps from @p at on (a new entry was opened there).
    void cut(size_t at);
    /// The entry @p base at step @p at is on show. True: the viewer was there before and
    /// place() is where it was left. False: a new visit, place() is empty.
    bool enter(size_t at, uint32_t base);
    void leave() { on_ = false; }
    bool on() const { return on_; }

    ContentPlace& place();
    /// A link was followed: @p next is a new step, and the steps after this one go.
    void follow(ContentPlace next);
    bool can_step(int by) const;
    bool step(int by);

private:
    struct Visit {
        uint32_t base = 0;
        std::vector<ContentPlace> places;
        size_t at = 0;
    };
    std::map<size_t, Visit> visits_;
    size_t now_ = 0;
    bool on_ = false;
    ContentPlace none_;
};

// --------------------------------------------------------------- session --

/// How the session reads the archive (on its worker).
struct ContentSource {
    virtual ~ContentSource() = default;
    struct Slot {
        uint32_t base_id = 0, file_id = 0;
    };
    /// Every content pack in file id order.
    std::vector<Slot> slots;
    bool all_listed = false;    ///< slots came from the index, so none is missing
    castlemist::cmap::TextSource texts;   ///< the game's texts; its read is empty when there are none
    /// The decompressed pack, empty when it did not read. Worker thread.
    virtual std::vector<uint8_t> read(size_t slot) = 0;
};
/// The open archive's content packs as the index lists them; without an index only the
/// root pack and @p base. Null without an archive. UI thread.
std::unique_ptr<ContentSource> content_dat_source(uint32_t base);

struct ContentState {
    std::shared_ptr<const ContentDb> db;    ///< null until the first pack is read
    std::string progress;                   ///< "Reading the content files: 12 of 32", ""
    std::string error;
    uint64_t db_serial = 0;                 ///< moves on with db
    // The last finished list.
    std::shared_ptr<const std::vector<ContentKey>> objects;
    uint64_t list_serial = 0;               ///< moves on with objects
    bool listing = false;                   ///< a list is being made
    std::shared_ptr<const ContentTexts> texts;   ///< all that were asked for; null before the first
    uint64_t text_serial = 0;               ///< moves on with texts
};

class ContentSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;   ///< to the UI thread
        std::function<void()> changed;
        ContentNames names;                                ///< thread safe
    };
    explicit ContentSession(Env env);
    ~ContentSession();   ///< cancel(), then waits: at most the pack being read
    ContentSession(const ContentSession&) = delete;
    ContentSession& operator=(const ContentSession&) = delete;

    const ContentState& state() const;
    /// Reads @p source's packs once, @p first_base's before all others, then the root.
    void load(std::unique_ptr<ContentSource> source, uint32_t first_base);
    bool started() const;
    /// Lists the objects of @p q in the snapshot now held. A later call replaces it: the
    /// earlier one stops and its result is dropped.
    void list(const ContentQuery& q);

    /// Reads the texts @p ids into state().texts. A later call replaces one not begun yet.
    void texts(std::vector<uint32_t> ids);

    void cancel();          ///< stops the workers without waiting; nothing is posted after
    bool finished() const;  ///< the workers ended (after cancel())
    void drain();           ///< waits until all are idle (tests)
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// ---------------------------------------------------------------- bridge --

/// content_name_copy(), and with @p fetch a request for a name not looked up yet.
std::optional<std::string> content_game_name(uint32_t type, uint32_t id, bool fetch);
/// Tells the classic side which object of the pack on show is picked: the Details
/// panel's "Game content" follows it. {0, 0} for none.
void content_pick_for_info(uint32_t type, uint32_t uid);

} // namespace castlemist::ui::shell
