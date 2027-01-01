/// @file
/// @brief What the game's data says of each NPC beside the catalogue: the texts of its name
///        and description, the lines its voice says and the scenes that cast it.
/// @ingroup ui
///
/// Read once per game version, from the content packs and the scene files, and kept beside the
/// catalogue's cache. Only numbers are kept: the words are read from the game's text files in
/// the language asked for (PackBrowser::texts).
///
/// Which field of a creature is its name, the names in every language and the scenes matched
/// by GUID are ideas of Ridwan Hidayatullah's NPC Browser (R-Hidayatullah/castlemist, commits
/// 6f7b3ca and 6f6b614, MIT). The lines of a creature come from its voice groups
/// (docs/research/gw2-voice-speakers.md).

#pragma once

#include "castlemist/extract/cinematic_view.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/npc/creature_book.h"
#include "castlemist/ui/shell_textpack.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

struct NpcFact {
    uint32_t id = 0;
    uint32_t name_text = 0;   ///< textId of its name; 0 = none
    uint32_t about_text = 0;  ///< textId of its description; 0 = none
    std::vector<uint32_t> lines;    ///< textIds its voice says, sorted
    std::vector<uint32_t> scenes;   ///< fileIds of the scenes (CINP) that cast it, sorted
    bool operator==(const NpcFact&) const = default;
};

struct NpcFacts {
    std::vector<NpcFact> npcs;   ///< by id, each once; an NPC with nothing to tell is left out
    std::string revision;        ///< the archive's (cmap::revision())
    /// A name field the known creatures no longer hold (a game patch moved it): no name_text then.
    bool names_moved = false;
    uint32_t unread = 0;         ///< packs and scenes that did not read
    const NpcFact* find(uint32_t id) const;
};

/// Gathers the facts pack by pack (every content pack, by its number from the root).
class NpcFactScan {
public:
    void add_pack(uint32_t ordinal, const cntc::Pack& pack);
    void add_scene(uint32_t file_id, const extract::CinematicView& scene);
    void failed() { ++unread_; }
    NpcFacts finish();

private:
    using Guid = std::array<uint8_t, 16>;
    SpeakerIndex speakers_{true};
    std::map<uint32_t, NpcFact> facts_;
    std::map<Guid, std::vector<uint32_t>> by_guid_;
    std::vector<std::pair<Guid, uint32_t>> cast_;
    uint32_t anchors_ = 0, anchors_kept_ = 0, unread_ = 0;
};

using NpcFileReader = std::function<std::vector<uint8_t>(uint32_t file_id)>;   ///< empty: not there
/// Reads the content packs and the scenes @p scene_files. Slow (seconds): off the UI thread.
/// @p progress(done, total) is told now and then. nullopt when cancelled. @p book gets every pack
/// too, so one reading serves both.
std::optional<NpcFacts> scan_npc_facts(const NpcFileReader& read, const std::vector<uint32_t>& scene_files,
                                       const PackCancel& cancel, const std::function<void(size_t, size_t)>& progress = {},
                                       npc::CreatureBookScan* book = nullptr);

bool save_npc_facts(const NpcFacts& facts, const std::filesystem::path& file);
/// nullopt for a missing or damaged file, or one of another game version.
std::optional<NpcFacts> load_npc_facts(const std::filesystem::path& file, const std::string& revision);

} // namespace castlemist::ui::shell
