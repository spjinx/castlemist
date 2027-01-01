/// @file
/// @brief What the paged pictures are: read, kept and worded (castlemist/ui/shell_map_pictures.h).

#include "castlemist/ui/shell_map_pictures.h"

#include "detail/app_state.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <thread>

#include "castlemist/core/write_atomic.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/world/map_pictures.h"

namespace castlemist::ui {
namespace {

namespace fmt = castlemist::format;

/// One background read, as shell_map_names.cpp's: another archive gets a job of its own.
struct Job {
    std::string revision;
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable ended;
    bool done = false;
    std::shared_ptr<const fmt::MapPictures> pictures;   // empty, with its error: they did not read
};

std::shared_ptr<Job> g_job;     // the read on its way, of the archive that is open
std::string g_error;            // why the last read gave nothing
std::string g_failed_for;       // the archive it failed for: not tried again
uint64_t g_serial = 0;
std::atomic<int> g_workers{0};
std::atomic<bool> g_game_water{true};

std::filesystem::path cache_path() { return std::filesystem::path(cmap_cache_path()).replace_filename(L"map_pictures.tsv"); }

void set_pictures(std::shared_ptr<const fmt::MapPictures> pictures) {
    fmt::set_loaded_map_pictures(std::move(pictures));
    ++g_serial;
}

} // namespace

void load_map_pictures_cache() {
    if (g_job) g_job->stop = true;   // another archive's: its result is dropped
    g_job.reset();
    g_error.clear();
    std::string text;
    {
        std::ifstream in(cache_path(), std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    set_pictures(std::make_shared<const fmt::MapPictures>(fmt::parse_map_pictures(text, castlemist::db::bound_archive())));
}

void on_map_pictures_done() {
    const std::shared_ptr<Job> job = g_job;
    if (!job || !g_app) return;
    std::shared_ptr<const fmt::MapPictures> pictures;
    {
        std::lock_guard<std::mutex> lock(job->mutex);
        if (!job->done) return;
        pictures = job->pictures;
    }
    g_job.reset();
    if (pictures && !pictures->empty()) return set_pictures(std::move(pictures));
    g_failed_for = job->revision;
    g_error = "What this picture is could not be read" + (pictures && !pictures->error.empty() ? ": " + pictures->error : std::string()) + ".";
    ++g_serial;
}

void stop_map_pictures() {
    if (g_job) g_job->stop = true;
}
bool map_pictures_worker_running() { return g_workers > 0; }

std::function<std::shared_ptr<const fmt::MapPictures>()> map_pictures_waiter(std::function<bool()> quit) {
    shell::want_map_pictures();
    if (!g_job) return [have = fmt::loaded_map_pictures()] { return have; };
    return [job = g_job, have = fmt::loaded_map_pictures(), quit = std::move(quit)] {
        std::unique_lock<std::mutex> lock(job->mutex);
        while (!job->ended.wait_for(lock, std::chrono::milliseconds(50), [&] { return job->done; }))
            if (quit && quit()) return have;
        return job->pictures ? job->pictures : have;
    };
}

bool map_picture_outdated(const ExtractedEntry& entry, const std::vector<uint32_t>& file_ids) {
    return entry.is_image && !entry.map_pictures_known && shell::map_picture_water(*fmt::loaded_map_pictures(), file_ids);
}

void ask_map_pictures_for(const ExtractedEntry& e) {
    if (!e.is_image || e.map_pictures_known) return;
    // A page is a square texture of 512 or 1,024 pixels.
    const bool page = e.preview_width == e.preview_height && (e.preview_width == 512 || e.preview_width == 1024) &&
                      e.decompressed.size() > 4 && (e.decompressed[0] == 'A' || e.decompressed[0] == 'C');
    if (e.is_pimg_atlas || page) shell::want_map_pictures();
}

std::wstring map_pictures_text_for(uint32_t mft_index) {
    if (!g_app) return {};
    const auto pictures = fmt::loaded_map_pictures();
    const std::vector<uint32_t> files = get_by_file_id(g_app->data_gw2, mft_index + 1);
    std::string note = shell::map_picture_note(*pictures, files);
    if (note.empty()) return {};
    if (note[0] == 'a') note[0] = 'A';
    std::wstring s = L"\r\n--- What this picture is ---\r\n  " + utf8_to_wide(note) + L"\r\n";
    for (const uint32_t f : files)
        if (const fmt::MapPicture* p = pictures->find(f); p && p->uses > 1) s += L"  Used " + std::to_wstring(p->uses) + L" times\r\n";
    if (shell::map_picture_water(*pictures, files))
        s += L"  Its alpha is the depth of the water (0 is land), not see-through\r\n";
    return s;
}

namespace shell {

void want_map_pictures() {
    if (!g_app || !g_app->dat_loaded || g_job || !fmt::loaded_map_pictures()->empty()) return;
    const std::string revision = castlemist::db::bound_archive();
    if (revision.empty() || g_failed_for == revision) return;
    // The worker opens the archive for itself: the tables here belong to this thread.
    g_error.clear();
    const auto job = std::make_shared<Job>();
    job->revision = revision;
    g_job = job;
    ++g_workers;
    const HWND notify = g_app->hwnd_main;
    std::thread([job, notify, path = g_app->data_gw2.file_info.file_path] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        auto pictures = std::make_shared<fmt::MapPictures>();
        try {
            Gw2Dat dat;
            load_dat_file(dat, path);
            *pictures = castlemist::world::read_map_pictures(dat, 3, [&] { return job->stop.load(); });
        } catch (const std::exception& e) {
            pictures->error = e.what();
        }
        std::string why;   // not kept: read again next time
        // Without the struct file the terrain is missing: another run may have it.
        if (!pictures->empty() && pictures->error.empty() && !job->stop)
            castlemist::core::write_atomic(cache_path(), fmt::map_pictures_text(*pictures, job->revision), why);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->pictures = std::move(pictures);
            job->done = true;
        }
        job->ended.notify_all();
        PostMessageW(notify, WM_APP_MAP_PICTURES_DONE, 0, 0);
        --g_workers;
    }).detach();
}

uint64_t map_pictures_serial() { return g_serial; }

std::string map_pictures_status() {
    if (!fmt::loaded_map_pictures()->empty()) return {};
    return g_job ? "Reading what this picture is..." : g_error;
}

bool map_game_water() { return g_game_water; }
void set_map_game_water(bool on) { g_game_water = on; }

// ------------------------------------------------------------------ words --

std::string map_picture_row_name(const fmt::MapPictures& pictures, const std::vector<uint32_t>& file_ids) {
    for (const uint32_t f : file_ids)
        if (const fmt::MapPicture* p = pictures.find(f)) return fmt::map_picture_label(*p);
    return {};
}

std::string map_picture_note(const fmt::MapPictures& pictures, const std::vector<uint32_t>& file_ids) {
    for (const uint32_t f : file_ids)
        if (const fmt::MapPicture* p = pictures.find(f)) return p->name;
    for (const uint32_t f : file_ids)
        if (const fmt::MapPicture* p = pictures.of_page(f)) return "a page of " + p->name;
    return {};
}

bool map_picture_water(const fmt::MapPictures& pictures, const std::vector<uint32_t>& file_ids) {
    return std::any_of(file_ids.begin(), file_ids.end(), [&](uint32_t f) {
        const fmt::MapPicture* p = pictures.find(f);
        if (!p) p = pictures.of_page(f);
        return p && p->water();
    });
}

std::vector<uint32_t> map_pictures_matching(const fmt::MapPictures& pictures, const std::function<bool(const std::string&)>& matches) {
    std::vector<uint32_t> out;
    for (const fmt::MapPicture& p : pictures.all())
        if (matches(p.name)) out.push_back(p.file);
    return out;
}

} // namespace shell
} // namespace castlemist::ui
