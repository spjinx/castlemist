/// @file
/// @brief The Particle Browser's testable model: model rows and their cache file, filters, and
///        the emitter describer (docs/superpowers/specs/2026-10-29-particle-browser-design.md).

#pragma once

#include <cstdint>
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/fxsim/stats.h"
#include "castlemist/skillfx/effects.h"

namespace castlemist::ui::particles {

/// @brief One MODL that carries effects, as the Models tab lists it.
struct ModelRow {
    uint32_t fileId = 0;
    uint16_t clouds = 0, emitters = 0, streaks = 0, lightning = 0, lights = 0, meshEmitters = 0, bursts = 0,
             clipTracks = 0;
    uint8_t alignMask = 0;   ///< bit k: some emitter takes sprite case k (fx::plane_alignment_case)
};

/// @brief Writes the model index (dumps/index/gw2_fx_index.bin): the rows found so far and how
///        far through the MODL list the scan got, tied to the dat's fingerprint.
bool save_index(const std::filesystem::path& path, const std::string& fingerprint, uint32_t scannedUpTo,
                const std::vector<ModelRow>& rows);
/// @brief Reads it back; false (outputs untouched) for another dat, another version or a
///        truncated file.
bool load_index(const std::filesystem::path& path, const std::string& fingerprint, uint32_t& scannedUpTo,
                std::vector<ModelRow>& rows);

/// @brief Where the scan reads entries: entry i of @p count, a row when it carries effects.
///        The window's source reads MODL entries from the dat (Extractor::extractEffects).
struct ScanSource {
    size_t count = 0;
    std::function<std::optional<ModelRow>(size_t)> read;
};

/// @brief The Models tab's background scan: walks the source from @p startAt on a worker,
///        appending rows; saves the index every 2,000 entries, when it finishes and on stop().
class ModelScan {
public:
    ~ModelScan();
    void start(ScanSource src, std::filesystem::path cache, std::string fingerprint, uint32_t startAt,
               std::vector<ModelRow> rows);
    void stop();                       ///< asks the worker to stop, waits, saves
    void wait();                       ///< waits for the worker to finish on its own
    bool running() const { return running_; }
    size_t done() const { return done_; }    ///< entries walked so far (including startAt)
    size_t total() const { return total_; }
    std::vector<ModelRow> snapshot() const;  ///< the rows so far (copied under the lock)

private:
    void run(ScanSource src);
    void save();
    std::filesystem::path cache_;
    std::string fingerprint_;
    std::vector<ModelRow> rows_;
    mutable std::mutex mu_;
    std::thread worker_;
    std::atomic<bool> stop_{false}, running_{false};
    std::atomic<size_t> done_{0}, total_{0};
};

/// @brief The Models tab's filter bar. Feature boxes require the feature; alignCase -1 = any.
struct ModelFilter {
    bool streak = false, lightning = false, mesh = false, burst = false, tracks = false;
    int alignCase = -1;
    std::string search;   ///< an id, a range or a list (gallery::parse_id_query); other text matches nothing
};
/// @brief Indices of the rows that pass, in row order.
std::vector<size_t> filter_rows(const std::vector<ModelRow>& rows, const ModelFilter& f);

/// @brief The Effects tab's filter: @p cls is a skillfx::EffectClass value (-1 any); @p search
///        is an id query matched on the uid or the model fileId, else a case-insensitive
///        codename substring.
std::vector<size_t> filter_effects(const std::vector<castlemist::skillfx::EffectRow>& rows, int cls,
                                   const std::string& search);

/// @brief One line of the inspector: a decoded field, its value, what it means.
struct FieldLine {
    std::string group, label, value, meaning;
};
/// @brief Every field of an emitter, grouped (spawn, motion, colour, size, sprite, flipbook,
///        wind, flags), with the meanings the research note proves.
std::vector<FieldLine> describe_emitter(const ParticleEmitterCPU& e);

// ---- the window's parts the shell's Particle viewer shares (particle_browser.cpp) ----

/// @brief The classic window's control ids. castlemist/ui/shell_particles.h maps each to the
///        shell control that stands for it.
namespace ids {
inline constexpr unsigned ID_PB_TAB = 100, ID_PB_LIST = 101, ID_PB_SEARCH = 102, ID_PB_TREE = 103, ID_PB_INFO = 104,
                          ID_PB_STREAK = 110, ID_PB_LIGHTNING = 111, ID_PB_MESH = 112, ID_PB_BURST = 113,
                          ID_PB_TRACKS = 114, ID_PB_ALIGN = 115, ID_PB_CLASS = 116, ID_PB_PLAY = 120,
                          ID_PB_RESTART = 121, ID_PB_TIME = 122, ID_PB_SEED = 123, ID_PB_SPEED = 124,
                          ID_PB_EXPORT = 130, ID_PB_COPY = 131, ID_PB_STATS = 132;
}  // namespace ids

/// @brief The open dat's MODL entries as a scan source (UI thread: it reads the index and the
///        MFT). count 0 without a dat or an index.
ScanSource dat_model_source();
/// @brief dumps/index/gw2_fx_index.bin, beside the index DB.
std::filesystem::path fx_index_file();
/// @brief The Effects tab's read, as a job for a worker: every content pack of the open dat,
///        parsed (it throws when one cannot be read). Empty without a dat or an index. Made on
///        the UI thread.
std::function<std::shared_ptr<castlemist::cntc::PackSet>()> effect_packs_job();
/// @brief The effect rows of @p set, their files classified through the index DB (UI thread:
///        the DB is its own).
std::vector<castlemist::skillfx::EffectRow> classified_effect_rows(const castlemist::cntc::PackSet& set);
/// @brief Shows the model @p fileId in the main preview, as selecting its row does.
void show_model_in_preview(uint32_t fileId);
/// @brief The inspector's text for a 4 s statistics run: the approximations, then one line per
///        emitter.
std::wstring stats_text(const std::vector<std::string>& approximations, uint32_t seed,
                        const castlemist::fxsim::Stats& stats);
/// @brief Save stats...: the run as JSON, with its seed and approximations.
void write_stats_json(const std::filesystem::path& file, const castlemist::fxsim::Stats& stats, uint32_t seed,
                      const std::vector<std::string>& approximations);

/// @brief What shows instead of the classic window when the browser shell hosts the Particle
///        viewer (castlemist/ui/shell_particles.h). Empty: the classic window.
struct HostHooks {
    std::function<void()> open;    ///< View > Particle Browser..., once the archive, index and template are in
    std::function<void()> close;   ///< the application is closing
};
HostHooks& host_hooks();

}  // namespace castlemist::ui::particles
