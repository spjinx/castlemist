/// @file
/// @brief The names the game itself gives its content (items, skills, traits, ...), read
///        from the archive alone. No web API and no string keys are needed.
/// @ingroup format
///
/// A content object holds the number of its name's text at an offset that depends on its
/// type; the texts lie in the strs files the text manifest lists (map_names.h). About a
/// third of the names are stored as plain text; the rest are locked and stay unknown here.
///
/// The offsets of the first 19 types (and the idea) are Ridwan Hidayatullah's work, from
/// Castlemist's upstream (R-Hidayatullah/castlemist, tools/asset_names and
/// docs/research/asset-names.md, MIT). docs/research/asset-names.md says how each was checked.
///
/// A game patch can move a field. So each type is checked every time it is read: some of
/// its objects, known by GUID, must still hold the text numbers and ids they had
/// (text_name_anchors()). A type that fails has no names; it never has wrong ones.
///
/// The minor types (gadgets, map markers, creatures, ...) are ours. Many of their objects
/// share one file and some share one id, so their names are kept by file too.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "castlemist/format/map_names.h"
#include "castlemist/native/gw2dat.h"

namespace castlemist::cmap {

struct TextNameField {
    uint32_t type;     ///< content type
    uint32_t offset;   ///< of the text number, from the object's first byte
    bool minor = false;  ///< its name shows only when nothing better uses the file
};
/// The types with a name of their own, the better ones first. Maps are not here: map_names.h reads them.
std::span<const TextNameField> text_name_fields();

struct TextNameAnchor {
    uint32_t type;
    uint64_t guid;  ///< the first 8 bytes of the object's GUID, little endian
    uint32_t text;
    uint32_t id;    ///< at +40, what the names are filed under
};
std::span<const TextNameAnchor> text_name_anchors();

/// What a list can call an object of @p content_type (content_type_names.h). nullptr when
/// its objects have no name in the web API or the game's text.
const char* named_kind(uint32_t content_type);
/// Whether TextNameField::minor holds for the type.
bool minor_kind(uint32_t content_type);

/// "((1203710))", "[[968934]]", "(())": what stands where a text is missing. The web API gives it too.
bool is_missing_text(std::string_view text);

/// A stored text as a list can show it: without the parts the game fills in, the plural
/// and gender marks and the colours; its first line only. "" for the marks that stand for
/// "no text yet" ("((1203710))") and for a text too long to be a name.
std::string clean_text_name(const std::string& stored);

/// A stored text to read in full: as clean_text_name, but every line, a space for a line
/// break and "…" for a part the game fills in.
std::string clean_game_text(const std::string& stored);

/// A stored text whose lines matter: as clean_game_text, but every line break and space stays, and
/// "<br>" is two spaces and a line break, as in Markdown. For the books, which are Markdown.
std::string clean_lines_text(const std::string& stored);

/// Where the texts are.
struct TextSource {
    castlemist::format::TextManifest manifest;
    uint32_t language = 0;  ///< English
    std::function<std::vector<uint8_t>(uint32_t file_id)> read;  ///< a strs file's bytes; empty when the archive has none; throws when it cannot be read
};
/// The source for an open archive. What it needs is copied, so it can go to another thread.
TextSource text_source_of(Gw2Dat& dat, uint32_t language = 0);

struct GameText {
    std::string text;      ///< clean_game_text; "" when there is none
    bool locked = false;   ///< it is there, but the game has not given its key
};
/// Single texts by number. Keeps the last text files it read. One thread at a time.
class GameTexts {
public:
    /// @p files_kept: so many text files stay read. All of them are about 1,100, 53 MB; who asks for texts all over
    /// the place keeps more, else each is read again and again.
    explicit GameTexts(TextSource source, size_t files_kept = kFilesKept);
    static constexpr size_t kFilesKept = 64, kKeepAll = 4096;
    ~GameTexts();
    GameText read(uint32_t text);
    /// As read(), but cleaned with clean_lines_text.
    GameText read_lines(uint32_t text);
    /// The text as it is stored, with its holes ("%str1%") and marks ("[s]", "<c=...>").
    GameText stored(uint32_t text);

private:
    struct File;
    TextSource source_;
    size_t files_kept_;
    std::map<uint32_t, std::unique_ptr<File>> files_;   ///< by first text
};

/// The names, by (type, API id). Never changes once built.
class ContentTextNames {
public:
    /// "" when the object has none.
    const std::string& name(uint32_t type, uint32_t id) const;
    bool empty() const { return rows_.empty(); }
    size_t size() const { return rows_.size(); }
    /// fn(type, id, name), by type, then id.
    template <class Fn> void each(Fn&& fn) const {
        for (const Row& r : rows_)
            fn(static_cast<uint32_t>(r.key >> 32), static_cast<uint32_t>(r.key), names_[r.name]);
    }

    struct FileName {
        uint32_t file;
        uint16_t type;     ///< a minor type
        uint16_t objects;  ///< how many of that type use the file and have the name
        uint32_t name;
    };
    /// What the minor types that use a file are called: the better type first, then the
    /// name most of its objects have.
    std::span<const FileName> of_file(uint32_t file_id) const;
    const std::string& text(const FileName& f) const { return names_[f.name]; }
    /// All of them, by file.
    std::span<const FileName> file_names() const { return files_; }

    /// The content map cache's section: appended to @p out, and read back from @p in,
    /// which moves past it. False (and nothing kept) when it is damaged.
    void save(std::string& out) const;
    bool load(std::span<const char>& in);

private:
    friend class TextNameScan;
    struct Row {
        uint64_t key;  ///< type << 32 | id
        uint32_t name;
    };
    std::vector<Row> rows_;           // by key
    std::vector<FileName> files_;     // by file, in of_file()'s order
    std::vector<std::string> names_;  // each once
};

/// Gathers the text numbers while the content packs are read, then reads the texts.
class TextNameScan {
public:
    TextNameScan() : TextNameScan(text_name_fields(), text_name_anchors()) {}
    TextNameScan(std::span<const TextNameField> fields, std::span<const TextNameAnchor> anchors);

    /// Whether it gathers the names of this type.
    bool wants(uint32_t index_type) const { return types_.contains(index_type); }
    /// One object: @p bytes from its first byte to the next object's. @p files: the places
    /// of its files in the fileRefs table.
    void add(uint32_t index_type, std::span<const uint8_t> bytes, std::span<const uint32_t> files = {});
    /// Reads the texts. @p refused gets the types whose field moved.
    ContentTextNames finish(const TextSource& source, std::span<const uint32_t> file_refs = {}, std::vector<uint32_t>* refused = nullptr);
    /// Whether finish() got no text manifest or could not read a text file (the game or its
    /// launcher had Gw2.dat locked, perhaps): names are missing that another try may find.
    bool failed() const { return failed_; }

private:
    struct Type {
        uint32_t offset = 0, rank = 0;
        bool minor = false;
        uint32_t known = 0, kept = 0;  ///< anchors met; those that hold their text and id
    };
    struct Object {
        uint64_t key;
        uint32_t text;
    };
    std::map<uint32_t, Type> types_;
    std::map<uint64_t, TextNameAnchor> anchors_;
    struct FileUse {
        uint32_t type, file_ref;
    };
    std::vector<Object> objects_;
    bool failed_ = false;
    std::vector<FileUse> uses_;  ///< of minor types: an Object whose key is kFileUse | its place here
};

/// The loaded content map's names; never null. Safe from any thread.
std::shared_ptr<const ContentTextNames> text_names();

} // namespace castlemist::cmap
