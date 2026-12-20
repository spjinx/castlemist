/// @file
/// @brief The browser shell's Game Content Portal viewer (prlt) and the content
///        database's XML view (cntc), below the Slint surface.
/// @ingroup ui
///
/// Three parts:
///   - Row builders: what the portal viewer's lists draw (maps, start points, the
///     models a start point loads). Pure, tested headless (tests/test_ui_shell_portal.cpp).
///   - content_xml(): a cntc pack written out as XML, the tables Castlemist reads and
///     every content object with its assets, for the shell's text viewer and Save XML.
///   - PortalSession: reads a prlt on its worker, and finds which map file a map GUID
///     names (format/content_map_guids.h: every cntc pack is read once per archive, on
///     the worker, then kept).

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/content_types.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/portal_manifest.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "12,810"; "-19,599".
std::string portal_number(int64_t v);
/// "-12,810, -19,599, -910": each coordinate rounded to a whole unit.
std::string portal_position(const float p[3]);
/// "0xd2fa8d3f".
std::string portal_token(uint32_t token);

// ------------------------------------------------------------------ rows --

struct PortalMapRow {
    int map = -1;               ///< index into PortalManifest::maps
    std::string label;          ///< the GUID, or "map 50"
    std::string sub;            ///< "1 start · 670 models"
    std::string codename;       ///< the content database's codename, once known
};
/// The maps whose label or codename contains @p filter (case ignored), in file order.
std::vector<PortalMapRow> portal_map_rows(const castlemist::format::PortalManifest& m, const std::string& filter,
                                          const std::function<std::string(int map)>& codename = {});
/// "23 maps · 26 start points · 17,859 models"; "3 of 23 maps".
std::string portal_summary(const castlemist::format::PortalManifest& m, size_t shown);

/// What a model file is, from the file itself (the catalogue's classification):
/// "static", "animated", "skeleton", or another word ("materials only", "empty",
/// "animation", "not in archive"); "" when not known. The prlt stores no kind: its
/// `type` is 0 for every model (portal_manifest.h).
using PortalKindOf = std::function<std::string(uint32_t file_id)>;

/// How many models of a start point are of each kind.
struct PortalTypeCounts {
    size_t total = 0, statics = 0, animated = 0, skeleton = 0, other = 0;
};
PortalTypeCounts portal_type_counts(const castlemist::format::PortalStart& s, const PortalKindOf& kind_of);

struct PortalStartRow {
    int start = -1;
    std::string token;          ///< "0xd2fa8d3f"
    std::string position;       ///< "-12,810, -19,599, -910"
    std::string radius;         ///< "150"
    std::string total;          ///< "668"
    std::string statics, animated, skeleton, other;   ///< "567 static"; "" for none
};
/// Without @p kind_of the kind chips stay empty (only the total).
std::vector<PortalStartRow> portal_start_rows(const castlemist::format::PortalMap& map, const PortalKindOf& kind_of = {});

struct PortalRedirectorRow {
    std::string target;         ///< the map it names: GUID or "map 51"
    std::string token, position, radius;
};
std::vector<PortalRedirectorRow> portal_redirector_rows(const castlemist::format::PortalManifest& m,
                                                        const castlemist::format::PortalMap& map);

struct PortalModelRow {
    int model = -1;             ///< index into PortalStart::models
    uint32_t file_id = 0;
    std::string id;             ///< "1200313"; "none" for a null file name
    std::string kind;           ///< PortalKindOf's word; "" when not known
    std::string name;           ///< the archive's name for the file; "" for none
    std::string flags;          ///< "1"; "" for 0 (meaning UNPROVEN)
    std::string type;           ///< the stored type; "" for 0 (always 0 in 2026-12)
    std::string permutation;    ///< "0x1122334455667788"; "" for 0
    bool link = false;          ///< the archive has the file: a click opens it
};
struct PortalModelOptions {
    std::string filter;         ///< id, kind or name contains (case ignored)
    std::string kind;           ///< "" every model; else only this PortalKindOf word ("other": the rest)
    PortalKindOf kind_of;       ///< null: kinds not known
    /// The archive's name for a file ("" none); null: ids only.
    std::function<std::string(uint32_t)> name;
    /// Whether the archive has a file; null: every file counts as there.
    std::function<bool(uint32_t)> present;
};
std::vector<PortalModelRow> portal_model_rows(const castlemist::format::PortalStart& s, const PortalModelOptions& o);

// ------------------------------------------------------------------- XML --

/// A cntc pack as XML: its type table, namespaces, file references, index entries,
/// fixups, strings, and every object @p objects lists (extract's parse_cntc_objects)
/// with its strings and assets. The pack's local offsets, string indices and tracked
/// references are not read (content_schema.h) and so not written. At most
/// @p max_chars characters (the text viewer's cap by default); a note ends a text
/// that was cut. An empty string when @p bytes is not a cntc pack.
inline constexpr size_t kContentXmlPreviewChars = size_t{16} << 20;
std::wstring content_xml(const std::vector<uint8_t>& bytes, const std::vector<::ContentObject>& objects, uint32_t file_id,
                         size_t max_chars = kContentXmlPreviewChars);

/// The same XML as UTF-8, for a file: built straight as UTF-8 so it is never held twice.
struct ContentXmlFile {
    bool ok = false;        ///< false: @p bytes is not a cntc pack
    bool cut = false;       ///< it passed max_bytes: utf8 is empty, nothing to write
    bool stopped = false;   ///< @p stop was set: utf8 is empty
    std::string utf8;       ///< the whole file when ok and neither cut nor stopped
};
/// The largest XML file Save XML writes: past it, it refuses rather than hold more.
inline constexpr size_t kContentXmlFileBytes = size_t{1} << 30;
ContentXmlFile content_xml_utf8(const std::vector<uint8_t>& bytes, const std::vector<::ContentObject>& objects,
                                uint32_t file_id, size_t max_bytes = kContentXmlFileBytes,
                                const std::atomic<bool>* stop = nullptr);

// --------------------------------------------------------------- session --

/// How the session reads the archive (on its worker).
struct PortalSource {
    virtual ~PortalSource() = default;
    /// The decompressed cntc packs in file id order, each passed to @p take; false when
    /// the archive could not be read or @p stop said to stop (asked before each pack).
    /// @p progress(done, total) after each.
    virtual bool content_packs(const std::function<void(const std::vector<uint8_t>&)>& take,
                               const std::function<void(size_t, size_t)>& progress,
                               const std::function<bool()>& stop) = 0;
};
/// The open archive's cntc packs, as the index lists them, gathered now (UI thread);
/// the packs themselves are read later, on the session's worker. Null when no archive
/// or no index is open.
std::unique_ptr<PortalSource> portal_dat_source();

struct PortalState {
    uint64_t serial = 0;
    uint32_t base = 0;
    bool loading = false;
    std::shared_ptr<const castlemist::format::PortalManifest> manifest;
    /// The map directory: null until it was asked for and read.
    std::shared_ptr<const castlemist::format::ContentMapDirectory> maps;
    bool maps_loading = false;
    std::string maps_progress;  ///< "reading the content database: 12 of 32"
    std::string maps_error;
};

/// Reads the portal viewer's data, one worker thread behind the UI thread. Every call
/// is made on the UI thread; results arrive through `post`, then `changed`.
class PortalSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;        ///< to the UI thread
        std::function<void()> changed;
    };
    explicit PortalSession(Env env);
    /// cancel(), then waits for the worker: at most the pack it is reading.
    ~PortalSession();
    PortalSession(const PortalSession&) = delete;
    PortalSession& operator=(const PortalSession&) = delete;

    const PortalState& state() const;
    /// Reads the prlt @p bytes on the worker.
    void open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    void close();
    /// Reads the content database's map objects from @p source once (kept for the
    /// session's life; a later call does nothing). A null source sets maps_error.
    void load_maps(std::unique_ptr<PortalSource> source);
    /// The map file @p guid names, when the directory is read; 0 otherwise.
    uint32_t map_file(const castlemist::format::ContentGuid& guid) const;

    void drain();
    bool idle() const;
    /// Stops the session without waiting: the job running stops at its next pack, the
    /// rest are dropped, and nothing more is posted. Destroying it later does not block
    /// once finished() says so.
    void cancel();
    /// The worker has ended (after cancel()).
    bool finished() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// ---------------------------------------------------------------- bridge --

/// The entry the classic pane holds, when it is a prlt.
struct PortalEntry {
    bool ok = false;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string dat_path;
};
bool portal_entry_kind();
PortalEntry portal_entry();

/// The cntc pack the classic pane holds, for the XML view: its bytes and objects.
struct ContentEntry {
    bool ok = false;
    uint32_t base = 0, file_id = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::shared_ptr<const std::vector<::ContentObject>> objects;
};
ContentEntry content_entry();

/// The cntc XML view instead of the content browser (the header's "XML" button).
bool content_xml_view();
void set_content_xml_view(bool on);

} // namespace castlemist::ui::shell
