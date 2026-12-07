/// @file
/// @brief Names a skill set's skills, merges in log pairings, and writes the export folder.
///
/// Layout (docs/superpowers/specs/2026-10-22-skill-effects-design.md):
///   skill_set.json                     namespaces, skills {id, label, folder}
///   skills/<id>-<slug>/skill.json      one skill: effects, related skills, applied boons
///   models/<model>/                    each effect model once, laid out as a world export's model:
///                                      <model>.glb, materials.json, <model>_particles.json (+ .fbx)
///   unlinked/unlinked.json             effects no skill reached
/// Every effect carries `source` and `provenance` (["native"], ["arcdps"], ["native", "arcdps"],
/// ["pairings-file"], ...). skillfx-export --pairings validate also writes pairings_report.json.
/// Output identity (G1-T1): `--pairings off` (and validate) export the same bytes as a run without logs
/// in the same build. Against the writer before G1-T1 they differ only by the added `provenance` field
/// of each effect row (tests/test_skillfx.cpp pins both).
/// skill.json effects name their model folder ("folder", "" when it failed) and .glb.

#pragma once

#include "castlemist/skillfx/pairing.h"
#include "castlemist/skillfx/skill_set.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace castlemist::skillfx {

/// @brief Adds each pairing's effect (source "arcdps", provenance `origin`) to the skill it names and
/// drops it from `unlinked` (an effect the skill links natively gains `origin` in its provenance); then
/// labels every skill: `api_names`, else the logs' skill name, else
/// "<bundle item> slot <k+1>" for bundle slots, else the codename. Effects get `ei` names.
void apply_pairings(SkillSet& set, const std::vector<Pairing>& pairs,
                    const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                    const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                    const std::map<Guid, std::string>& ei, const std::string& origin = "arcdps");

/// @brief Writes one model's folder (`folder/<model>.glb`, materials.json, sidecar): "" on success,
/// else the error text (it lands in skill.json).
using ModelExporter = std::function<std::string(uint32_t model, const std::filesystem::path& folder)>;

/// @brief Writes one AMSP sound script's folder (sidecar + audio files): "" on success, else the error.
using SoundExporter = std::function<std::string(uint32_t script, const std::filesystem::path& folder)>;

struct ExportReport {
    size_t skills = 0, models = 0, sounds = 0, failed = 0;
    std::vector<std::string> notes;
};

/// @brief Writes the layout above under `out`, exporting each model (and with `sounds`, each sound
/// script, to sounds/<id>/) once.
ExportReport export_skill_set(const SkillSet& set, const std::filesystem::path& out, const ModelExporter& exporter,
                              const SoundExporter& sounds = {}, const std::map<uint32_t, nlohmann::json>* api = nullptr);

/// @brief The same pairing for a whole profession: each set's skills, then the profession's bin.
void apply_pairings(ProfessionSet& prof, const std::vector<Pairing>& pairs,
                    const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index, const cntc::PackSet& s,
                    const ContainerOf& container, const std::map<uint32_t, std::string>& api_names,
                    const std::map<Guid, std::string>& ei, const std::string& origin = "arcdps");

/// @brief A profession: `profession.json` {name, effect_namespaces, specs [{id, name, elite,
/// skill_namespace, skills [{id, label, folder}]}], unlinked}; `<spec slug>/skills/<id>-<slug>/skill.json`
/// (with `assets` and, from `api`, the API's skill object); `models/<id>/` and `sounds/<id>/` shared by
/// every spec; `unlinked/unlinked.json`.
ExportReport export_profession(const ProfessionSet& prof, const std::filesystem::path& out, const ModelExporter& exporter,
                               const SoundExporter& sounds, const std::map<uint32_t, nlohmann::json>& api);

/// @brief What skillfx-export does with log pairings (G1-T1, 2026-12-04). The native links of the
/// content datastore are always the export; arcdps pairings are optional.
///   Off       native only: pairings and log skill names are ignored (a run with logs exports exactly
///             what a run without them does).
///   Validate  as Off, plus a report (validate_pairings) of how the pairings agree with the native links.
///   Apply     merges the pairings (apply_pairings), from logs or a stored pairing table.
enum class PairingsMode { Off, Validate, Apply };

/// @brief "off" / "validate" / "apply"; anything else throws std::invalid_argument.
PairingsMode parse_pairings_mode(const std::string& s);

/// @brief Where the pairings came from: provenance tag "arcdps" (raw logs) or "pairings-file" (a stored,
/// reviewed evtc-pairs table). Either way a paired effect keeps source "arcdps".
inline constexpr const char* kProvenanceArcdps = "arcdps";
inline constexpr const char* kProvenancePairingsFile = "pairings-file";

/// @brief The logs' input to resolve_pairings.
struct PairingsInput {
    std::vector<Pairing> pairs;
    std::map<uint32_t, std::string> log_names;  ///< The logs' skill tables (labels when the API lacks a name).
    std::set<Guid> log_effects;                 ///< Every effect GUID the logs saw (IDTOGUID), paired or not.
    std::string origin = kProvenanceArcdps;     ///< Provenance tag of applied pairings.
    /// False when `log_effects` is not the logs' whole observed set: a stored table without
    /// "observed_effects" (evtc-pairs before R1, or a bare array of pairs). Validate then reports
    /// incomplete coverage instead of silently missing the unpaired GUIDs.
    bool log_effects_complete = true;
};

/// @brief Skills that natively reach each effect GUID (a root, a nested compound or a leaf of
/// find_effects' walk over direct, buff and asset effects: SkillLinks::reached), the whole dat's.
using NativeOwners = std::map<Guid, std::set<uint32_t>>;

/// @brief One skill set's (or a profession's) labels and pairings per `mode`. Off and Validate apply no
/// pairing and use no log name; Apply applies `in.pairs` tagged `in.origin`, with `in.log_names` below
/// `api_names`. Validate returns the report (validate_pairings), the others null.
nlohmann::json resolve_pairings(SkillSet& set, PairingsMode mode, const PairingsInput& in,
                                const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index,
                                const cntc::PackSet& s, const ContainerOf& container,
                                const std::map<uint32_t, std::string>& api_names, const std::map<Guid, std::string>& ei,
                                const NativeOwners* dat_owners = nullptr);
nlohmann::json resolve_pairings(ProfessionSet& prof, PairingsMode mode, const PairingsInput& in,
                                const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index,
                                const cntc::PackSet& s, const ContainerOf& container,
                                const std::map<uint32_t, std::string>& api_names, const std::map<Guid, std::string>& ei,
                                const NativeOwners* dat_owners = nullptr);

/// @brief How each pairing compares with the native links (before any pairing is applied).
/// A skill "links" a logged GUID when its native effect graph reaches that GUID itself (SkillLinks::reached:
/// a root it links, a compound nested under one, or a leaf; R3, 2026-12-04). Ownership is never inferred
/// from leaves: a compound I = {L, M} no skill reaches is log-only even when skill A links L and M on
/// their own, and a nested I that only B reaches is B's.
///   agrees        its skill links the effect;
///   conflicts     it does not, but another skill of `sets` (the export) does ("native_skills");
///   out-of-scope  no skill of the export links it, but a skill of the dat outside the export does
///                 ("native_skills"; needs `dat_owners`, the whole dat's native_owners());
///   log-only      no skill links it natively ("in_dat": the GUID is a type-183 object of the dat at all).
///                 Without `dat_owners` only the export's skills are known (summary.scope.owners "export",
///                 and "warnings" says log-only may hold out-of-scope links).
/// Summary: counts per class; native_links (distinct export skill, effect GUID: the coverage denominator,
/// always the export's) and how many an agreeing pairing of that skill confirms (the effect itself, or a
/// leaf of the agreeing compound), overall and over the skills the pairings name (confirmed_share:
/// confirmed / native_links, 0 when none); missing_from_dat: the effect GUIDs the logs (`log_effects`) or
/// the pairings carry that the dat has no type-183 object for; unpaired_log_effects: the logs' GUIDs no
/// pairing names; log_effects_complete (false for a pairs-only table: "warnings" says the two lists miss
/// the unpaired GUIDs). Sorted, so reruns are identical. Schema 2 (R1, 2026-12-04): adds out-of-scope,
/// scope, unpaired_log_effects, log_effects_complete and warnings.
nlohmann::json validate_pairings(const std::vector<const SkillSet*>& sets, const PairingsInput& in,
                                 const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index,
                                 const cntc::PackSet& s, const ContainerOf& container,
                                 const std::map<Guid, std::string>& ei, const NativeOwners* dat_owners = nullptr);

/// @brief A pairing table entry as evtc-pairs prints it: {skill, name, count, guid (32 hex), on_other,
/// ground?: {uses, scale, duration_ms, offset [right, forward, up]}}. pairings_from_json takes an array
/// of those (log_effects_complete false), or evtc-pairs' whole output ({pairs: [...], log_names?:
/// {"<decimal id>": name}, observed_effects?: [32 hex]}; without observed_effects log_effects_complete is
/// false). Every value is checked before it is converted, never narrowed: ids and counts are integers in
/// 0..2^32-1, 1 <= count, on_other <= count, 1 <= ground.uses <= count, on_other + ground.uses <= count
/// (one use is on another agent or on the ground, not both; summed in 64 bits), scale and the three
/// offsets finite as float, log_names keys complete decimal ids; with observed_effects, every pair's guid
/// is in it (R3). An entry without "guid" (an evtc-pairs file from before 2026-12-04) or any bad value
/// throws std::runtime_error naming the row and the field.
/// Round trip: from_json(to_json(p)) == p.
nlohmann::json pairing_to_json(const Pairing& p);
PairingsInput pairings_from_json(const nlohmann::json& j);

/// @brief evtc-pairs' output for `in`, what skillfx-export --pairings-file reads back: {ok, pairs
/// [pairing_to_json + codename/model from the dat, ei_name], log_names (the logs' names of the skills of
/// `sets`), observed_effects (every GUID of in.log_effects, hex, sorted)}.
nlohmann::json pairings_table(const PairingsInput& in, const std::vector<const SkillSet*>& sets,
                              const std::map<Guid, std::pair<size_t, const cntc::Object*>>& index,
                              const cntc::PackSet& s, const ContainerOf& container,
                              const std::map<Guid, std::string>& ei);

/// @brief Reads a stored table file (UTF-8 JSON; a UTF-16 file, e.g. from a PowerShell > redirect, is
/// refused with a hint) through pairings_from_json. Throws std::runtime_error.
PairingsInput read_pairings_file(const std::filesystem::path& p);

/// @brief How skillfx-export routes its pairing flags.
struct PairingsPlan {
    PairingsMode mode = PairingsMode::Off;
    bool read_logs = false;  ///< --logs is read
    bool read_file = false;  ///< --pairings-file is read
    bool ignored = false;    ///< off with --logs / --pairings-file given: they are not read
};

/// @brief skillfx-export's rules: `pairings` (the --pairings value, nullopt when absent) off / validate /
/// apply; without it, --logs or --pairings-file means apply (as before G1-T1) and neither means off.
/// Throws std::invalid_argument for both sources at once, a bad mode, or validate / apply without one.
PairingsPlan plan_pairings(const std::optional<std::string>& pairings, bool logs, bool file);

/// @brief 32 lowercase hex digits, GUID bytes in order; parse_guid_hex is its inverse (nullopt if malformed).
std::string guid_hex(const Guid& g);
std::optional<Guid> parse_guid_hex(const std::string& s);

/// @brief Writes `j` (dump(2)) to `p` atomically through the shared writer (core/write_atomic.h, C2
/// item 3): a temp file beside `p`, created exclusively and held open (no other opener) until it is
/// renamed over `p` through that handle, every step checked. A reader of `p` sees the old complete file
/// or the new one, never a mix. While a reader holds `p` open without FILE_SHARE_DELETE (the CRT's fopen,
/// std::ifstream) the rename is refused, so it is retried for up to ~5 s, and a reader should retry a
/// failed open. A destination that is read-only, a directory or whose permissions deny the replace fails
/// at once, saying which. The last writer to replace wins. Throws std::runtime_error on failure (`p` then
/// stays as it was); the temp file is removed, and if that fails too the error names it.
void write_json_atomic(const std::filesystem::path& p, const nlohmann::json& j);
/// @brief write_json_atomic's publication for any bytes (same temp file, checks and replace).
void write_bytes_atomic(const std::filesystem::path& p, std::string_view data);

/// @brief One content pack as cntc-dump writes it: `cntc_<base_id>.bin` holding `bytes`.
struct CntcDumpPack {
    uint32_t base_id = 0;
    uint32_t file_id = 0;  ///< 0: none
    std::vector<uint8_t> bytes;
};

/// @brief cntc-dump's output in `dir` (R6 SFX1): each pack `next` yields is published with
/// write_bytes_atomic (created, written, flushed and closed with every step checked, then renamed over
/// `cntc_<baseId>.bin`), and `cntc_manifest.json` (`{"ok":true,"packs":[{baseId,fileId,bytes}...]}`, the
/// returned JSON) is published last, after every pack. An existing cntc_manifest.json is removed before
/// the first pack is touched, so a dump that fails part way leaves no manifest and --packs-dir refuses
/// the folder instead of pairing an old manifest with a mix of old and new packs. `next` returns false
/// when there are no more packs. Throws std::runtime_error naming the file on the first failure.
nlohmann::json write_cntc_dump(const std::filesystem::path& dir, const std::function<bool(CntcDumpPack&)>& next);

namespace detail {
/// @brief write_json_atomic's wait and a test hook (R3): `staged` runs with the temp file's path once it
/// is written and flushed, before the replace (core::WriteAtomicOptions::before_replace). The temp file is
/// held exclusively then, so no other handle can open it. `cleanup_budget` is no longer used: the temp
/// file is removed through the writer's own handle, which no other opener can block.
struct AtomicWriteOptions {
    std::chrono::milliseconds replace_budget{5000};  ///< How long a busy replace is retried.
    std::chrono::milliseconds cleanup_budget{2000};  ///< How long deleting the temp file after a failure is retried.
    std::function<void(const std::filesystem::path& tmp)> staged;
};
void write_json_atomic(const std::filesystem::path& p, const nlohmann::json& j, const AtomicWriteOptions& o);
void write_bytes_atomic(const std::filesystem::path& p, std::string_view data, const AtomicWriteOptions& o);
nlohmann::json write_cntc_dump(const std::filesystem::path& dir, const std::function<bool(CntcDumpPack&)>& next,
                               const AtomicWriteOptions& o);
}  // namespace detail

/// @brief Lowercase; each run of characters outside [a-z0-9] becomes one '-'; "skill" if empty.
std::string slug(const std::string& label);

}  // namespace castlemist::skillfx
