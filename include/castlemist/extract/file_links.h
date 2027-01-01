/// @file
/// @brief Every link from one file of the archive to another: the reader of one file, the pass
///        over the whole archive, and the cache that keeps its result.
/// @ingroup extract
///
/// A packfile names another file with a pointer to six bytes: two halves of the file id and a
/// zero (core::decode_fileref). Every chunk of a packfile ends with a table of the places of
/// all its pointers, which the game needs to make them real addresses. So the links of a file
/// are found without knowing what its chunks mean: follow every pointer of that table and keep
/// the ones that lead to such six bytes. No struct template is needed, and a chunk of a
/// version nobody has read yet gives its links too (docs/research/gw2-file-links.md).
///
/// What this cannot see: a file asked for by number in the game's program, a number worked out
/// from a text's or a sound's number, and what a locked text says.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/native/gw2dat.h"

namespace castlemist::extract {

/// What came of one file of the archive.
enum class LinkRead : uint8_t {
    NotOpened,   ///< of a kind that holds no links (pictures, sounds), so left closed
    NoPackfile,  ///< opened, and not of the build that names other files
    Read,
    Damaged,     ///< a packfile with a chunk or a pointer table that does not fit
    Unreadable,  ///< the archive did not give its bytes
};

/// The links of one file.
struct FileLinks {
    LinkRead status = LinkRead::NoPackfile;
    std::vector<uint32_t> files;   ///< the file ids it names, each once, by number
    /// A list that only says which file belongs to which (the collision list: model, then its
    /// collision file). Those are links of the first file, not of the list.
    std::vector<std::pair<uint32_t, uint32_t>> pairs;
};

/// @p bytes: a whole file, unpacked. A chunk that does not fit ends the reading; the links
/// found before it are kept. Never reads outside @p bytes.
FileLinks read_file_links(std::span<const uint8_t> bytes);

/// All links of an archive, by base id.
struct LinkGraph {
    std::string archive;             ///< the archive's revision (db::ArchiveIdentity::to_string)
    std::vector<LinkRead> state;     ///< per entry; entry i has base id i + 1
    std::vector<uint32_t> first;     ///< entries + 1: where an entry's links start in @ref to
    std::vector<uint32_t> to;        ///< base ids, each once per entry, never the entry itself
    uint64_t gone = 0;               ///< links to files the archive does not have
    double seconds = 0;              ///< how long the pass took

    size_t entries() const { return state.size(); }
    std::span<const uint32_t> links(uint32_t base_id) const {
        if (!base_id || base_id > state.size()) return {};
        return std::span(to).subspan(first[base_id - 1], first[base_id] - first[base_id - 1]);
    }
    LinkRead read_of(uint32_t base_id) const { return base_id && base_id <= state.size() ? state[base_id - 1] : LinkRead::NotOpened; }
};

/// A graph of @p entries entries from links (from, to) in any order.
LinkGraph make_link_graph(size_t entries, std::vector<std::pair<uint32_t, uint32_t>> links);

struct LinkScanInput {
    std::string dat_path;
    std::string archive;                 ///< its revision
    SharedList<MftData> entries;
    SharedList<MftFileIdData> ids;       ///< sorted by file id, as load_dat_file leaves them
    std::vector<uint8_t> closed;         ///< per entry, 1: its kind holds no links. Empty: open each one
};
/// Whether files the index types so (entries.type, entries.container) hold no links.
bool kind_holds_no_links(const std::string& type, const std::string& container);

/// The pass over the archive, on @p threads threads of the lowest priority (0: a third of the
/// processor, at most 8). @p progress is told the files done and all, from any of them.
/// False when @p stop was set or the archive could not be opened (then @p error says why).
bool scan_links(const LinkScanInput& in, LinkGraph& out, const std::atomic<bool>& stop, std::string& error,
                const std::function<void(size_t done, size_t all)>& progress = {}, int threads = 0);

/// Raised when the reader can answer differently for the same bytes: older files then do not load.
inline constexpr uint32_t kLinkCacheVersion = 1;
bool save_links(const LinkGraph& g, const std::filesystem::path& file, std::string& error);
/// False when there is no such file, or it is damaged, of another version or of another archive.
bool load_links(LinkGraph& g, const std::filesystem::path& file, const std::string& archive);

} // namespace castlemist::extract
