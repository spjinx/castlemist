/// @file
/// @brief The notes about the maps, in the background (detail/map_notes_job.h).

#include "detail/map_notes_job.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/map_note_store.h"
#include "castlemist/extract/old_file.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/map_notes.h"
#include "castlemist/world/props.h"
#include "detail/tool_worker.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <atomic>
#include <exception>
#include <thread>
#include <utility>

namespace castlemist::ui {
namespace {

namespace cw = castlemist::world;
using castlemist::db::MapNoteStore;

struct Job {
    std::atomic<bool> stop{false};
    std::atomic<size_t> done{0}, all{0};
};

// UI thread only.
std::shared_ptr<Job> g_job;       // the one that runs
std::thread g_worker;
bool g_first = false;             // it wrote them down for the first time, in this run of the program
std::unique_ptr<ToolWorker> g_post;   // brings its result to the UI thread

} // namespace

std::shared_ptr<const cw::MapsToNote> maps_to_write_down(const std::filesystem::path& index_db, const std::string& revision) {
    try {
        std::string error;
        if (const auto notes = MapNoteStore::open_to_read(MapNoteStore::default_path(index_db), error)) {
            const auto versions = notes->versions(error);
            const auto at = std::ranges::find(versions, revision, &MapNoteStore::Version::revision);
            if (at != versions.end() && at->complete &&
                (at + 1 != versions.end() || notes->newest(cw::kNoteWithShapes, error).size() == notes->newest(cw::kNoteWithoutShapes, error).size()))
                return nullptr;
        }
        auto out = std::make_shared<cw::MapsToNote>(cw::maps_to_note(index_db, revision, error));
        return out->maps.empty() ? nullptr : out;
    } catch (const std::exception&) {
        return nullptr;   // the index matters more: tried again at the next start
    }
}

void write_maps_down(const std::filesystem::path& index_db, std::shared_ptr<const cw::MapsToNote> maps, const std::string& dat_path,
                     const std::string& revision, int64_t seen_utc, std::function<void()> done) {
    stop_map_notes();
    if (!maps || dat_path.empty()) return;
    if (!g_post) g_post = std::make_unique<ToolWorker>();
    auto job = g_job = std::make_shared<Job>();
    job->all = maps->maps.size();
    try {
        // The one before ends with the map it is at: this one waits for that, not the window.
        g_worker = std::thread([job, before = std::move(g_worker), index_db, maps = std::move(maps), dat_path, revision, seen_utc, done = std::move(done),
                                post = g_post->poster()]() mutable {
            if (before.joinable()) before.join();
            cw::NoteMapsResult r;
            try {
                std::string error;
                const auto tpl = castlemist::tpl::get_or_auto_load();
                const auto store = tpl && !job->stop ? MapNoteStore::open(MapNoteStore::default_path(index_db), error) : nullptr;
                if (store) {
                    Gw2Dat dat;
                    load_dat_file(dat, dat_path);
                    cw::NoteMapsOptions o;
                    o.threads = 2;
                    o.quiet = true;
                    o.stop = &job->stop;
                    o.seen_utc = seen_utc;
                    o.progress = [&](size_t n, size_t all) { job->done = n, job->all = all; };
                    r = cw::note_maps(dat, *tpl, *store, *maps, revision, o);
                }
            } catch (const std::exception&) {
                // No notes this time. Nothing else needs them.
            }
            post([job, first = r.done && r.first, ok = r.done, done = std::move(done)] {
                if (g_job != job) return;
                g_job.reset();
                g_first = g_first || first;
                if (ok && done) done();
            });
        });
    } catch (const std::exception&) {
        g_job.reset();
    }
}

void stop_map_notes() {
    if (g_job) g_job->stop = true;
    g_job.reset();
}

void finish_map_notes() {
    stop_map_notes();
    if (g_worker.joinable()) g_worker.join();
    g_post.reset();
}

std::string map_notes_line() {
    if (g_job) {
        const size_t done = g_job->done, all = g_job->all;
        return "Writing down what the maps are like now" + (done ? " (" + std::to_string(done) + " of " + std::to_string(all) + ")." : ".");
    }
    return g_first ? "The maps are written down for the first time. What changes on them shows after the next game update." : "";
}

MapNews map_news(Gw2Dat& dat, const std::filesystem::path& notes, const db::NewsEntry& n, const std::string& before, const std::string& now) {
    static const nlohmann::json none;
    const auto found = castlemist::tpl::get_or_auto_load();
    const nlohmann::json& tpl = found ? *found : none;   // two notes can do without
    std::string error;
    const auto store = notes.empty() ? nullptr : MapNoteStore::open_to_read(notes, error);
    const uint32_t key = cw::lowest_file_id(dat, n.file_id);
    auto was = store ? cw::noted_map(*store, before, key) : std::nullopt;
    const bool noted = was.has_value();
    if (!was) {
        // Its old file, as long as nothing was written over it.
        const uint32_t base = get_by_base_id(dat, n.file_id);
        const auto old = base ? extract::find_old_file(dat, n.old_offset, n.old_stored, n.old_crc, n.old_flag) : std::nullopt;
        if (!old) return {"What this map was like before was not written down. Castlemist does that from now on.", false};
        Gw2Dat then = dat;   // the same rows but for this one; `dat` keeps today's
        then.mft_data_list.edit()[base - 1] = *old;
        was = cw::map_as_it_is(then, tpl, n.file_id, {}, false);
    }
    auto is = store ? cw::noted_map(*store, now, key) : std::nullopt;
    if (!is) {
        if (db::archive_identity_of(dat).to_string() != now) return {"What this map was like then was not written down.", false};
        is = cw::map_as_it_is(dat, tpl, n.file_id, {}, false);
    }
    const cw::MapChanges c = cw::compare_with_models(*was, nullptr, *is, dat, tpl);
    return {cw::changes_summary(c) + ".", noted && !c.all.empty()};
}

} // namespace castlemist::ui
