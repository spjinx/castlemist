/// @file
/// @brief The NPC catalogue: one record per character object, joined with the content map, plus a JSON cache.
/// @ingroup npc

#pragma once

#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2dat.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace castlemist::npc {

/// A weapon an NPC carries: the character's slot field, the item dataId, the item's skin and the skin's model fileId.
struct Weapon {
    uint32_t slot = 0, item = 0, skin = 0, model = 0;
};

/// A look record of a character: the race token it names and the packed look-preset name (decode with decode_token).
struct NpcLook {
    std::string race;
    uint64_t look_token = 0;
};

/// One character (cntc type 67) of the datastore.
struct NpcRecord {
    uint32_t id = 0;                  ///< Object dataId.
    std::string codename;             ///< Content slug.
    uint32_t model = 0;               ///< First MODL fileId of the content map entry, 0 if none.
    uint32_t sound_script = 0;        ///< First AMSP fileId of the content map entry, 0 if none.
    std::string race, modifier;       ///< Race token; "undead"/"ghost"/"".
    std::vector<Weapon> weapons;
    std::vector<uint32_t> skills;     ///< Skill dataIds.
    std::vector<NpcLook> looks;       ///< Look records, field order, duplicates kept.
    uint32_t minipet = 0;             ///< dataId of a minipet (type 48) referencing this character; lowest if several; 0 if none.
    std::string name;                 ///< Display name from the public API; empty until fetched.
};

/// The race and the looks that the bytes of a character object (type 67) name: what a character
/// without a body model of its own is dressed from. Only `race` and `looks` are set.
NpcRecord character_looks(std::span<const uint8_t> object);

/// Counts of how many records carry each kind of data.
struct Coverage {
    size_t npcs = 0, with_model = 0, with_race = 0, with_weapons = 0, with_skills = 0;
};

struct Catalogue {
    std::vector<NpcRecord> npcs;          ///< Sorted by id.
    std::vector<std::string> warnings;
    std::string revision;                 ///< The archive it was built from (cmap::revision()); "" when unknown.
    Coverage coverage() const;
    const NpcRecord* find(uint32_t id) const;
    std::vector<const NpcRecord*> by_model(uint32_t model) const;
};

/// Index-DB container of a fileId ("MODL", "AMSP", ...); "" when the file has none, nullopt when it is not
/// known. The two differ: a weapon's file that is known not to be a model is dropped, an unknown one is kept.
using ContainerOf = std::function<std::optional<std::string>(uint32_t file_id)>;

/// `container_of` for every file build_catalogue asks about (the bodies and the weapon skins of the content
/// map), looked up now, so the build can run on a thread that may not touch the archive or the index.
/// Every caller passes this one: a table of its own could miss files. The content map must be loaded.
ContainerOf catalogue_containers(const ContainerOf& container_of);

/// Builds the catalogue from already-decompressed cntc packs. The content map must be built or loaded
/// (cmap::built()); otherwise the result is empty with the warning "content map not loaded".
Catalogue build_catalogue(const std::vector<castlemist::cmap::PackBytes>& packs, const ContainerOf& container_of);

/// As above, decompressing each cntc entry of `dat_path` first. `file_ids[i]` is entry i's fileId.
/// `progress(done, total)` is called after each entry when non-null.
Catalogue build_catalogue(const std::string& dat_path, const std::vector<MftData>& entries,
                          const std::vector<uint32_t>& file_ids, const ContainerOf& container_of,
                          const std::function<void(size_t, size_t)>& progress);

/// What to call an NPC: its name, else its codename, else "NPC <id>".
std::string title_of(const NpcRecord&);
/// What its dressed race body is: "NPC 1202, asuramale body, look 1 of 3".
std::string made_note(const NpcRecord&);

/// Sorted unique non-zero minipet dataIds of the catalogue.
std::vector<uint32_t> minipet_ids(const Catalogue&);

/// Sets `name` on every NPC whose `minipet` is a key of `minipet_names`; returns how many were set.
size_t apply_names(Catalogue&, const std::map<uint32_t, std::string>& minipet_names);

/// Writes the catalogue as JSON ("version": 4), replacing the file whole. False on I/O failure.
bool save(const Catalogue&, const std::filesystem::path&);

/// Reads a catalogue; nullopt for a missing file, bad JSON or any "version" other than 4. Never throws.
/// A non-empty `expected_revision` also refuses a file built from another archive, or one that does not
/// say (as cmap::load does): the game was updated since, so ids and models may have moved.
std::optional<Catalogue> load(const std::filesystem::path&, const std::string& expected_revision = {});

/// Copies the names of the catalogue saved at `old_file` (any revision, version 3 or 4) to the NPCs of `c` that have none.
/// They came from the online API, so a rebuild must not lose them. Returns how many were set.
size_t keep_names(Catalogue& c, const std::filesystem::path& old_file);

}  // namespace castlemist::npc
