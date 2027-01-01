/// @file
/// @brief The maps' names: read, kept and worded (castlemist/ui/shell_map_names.h).

#include "castlemist/ui/shell_map_names.h"

#include "detail/app_state.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#include "castlemist/core/write_atomic.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/strs_keys.h"
#include "castlemist/ui/shell_portal.h"   // portal_dat_source: the content packs, in order

namespace castlemist::ui {
namespace {

namespace fmt = castlemist::format;

/// One background read. The worker fills it and wakes who waits; the UI thread takes the
/// names in on_map_names_done(). Another archive gets a job of its own at once: the old
/// one is told to stop and nobody looks at it again.
struct Job {
    std::string revision;
    std::atomic<bool> stop{false};
    std::mutex mutex;
    std::condition_variable ended;
    bool done = false;
    std::string error;
    std::shared_ptr<const fmt::MapNames> names;   // null: they did not read
};

std::shared_ptr<const fmt::MapNames> g_map_names = std::make_shared<const fmt::MapNames>();   // never null
std::shared_ptr<Job> g_job;     // the read on its way, of the archive that is open
std::unordered_map<uint32_t, std::wstring> g_codename_rows;   // base id -> codename, for files without a name
std::string g_error;            // why the last read gave nothing
std::string g_failed_for;       // the archive it failed for: not tried again
uint64_t g_serial = 0;
std::atomic<int> g_workers{0};  // threads that still run, an old archive's too

std::filesystem::path cache_path() { return std::filesystem::path(cmap_cache_path()).replace_filename(L"map_names.tsv"); }

void set_names(std::shared_ptr<const fmt::MapNames> names) {
    g_map_names = std::move(names);
    ++g_serial;
    g_codename_rows.clear();
    const fmt::MapNames& n = *g_map_names;
    for (uint32_t f : n.files())
        if (n.file_label(f).empty() && !n.file_codename(f).empty())
            if (const uint32_t base = get_by_base_id(g_app->data_gw2, f)) g_codename_rows[base] = utf8_to_wide(n.file_codename(f));
    adopt_map_names(n);
}

} // namespace

void load_map_names_cache() {
    if (g_job) g_job->stop = true;   // another archive's: its result is dropped
    g_job.reset();
    g_error.clear();
    std::string text;
    {
        std::ifstream in(cache_path(), std::ios::binary);
        text.assign(std::istreambuf_iterator<char>(in), {});
    }
    set_names(std::make_shared<const fmt::MapNames>(fmt::parse_map_names(text, castlemist::db::bound_archive())));
}

void read_map_names() {
    if (!g_app || !g_app->dat_loaded || g_job) return;
    // Read, unless string keys came since: a few names are locked without them.
    if (!g_map_names->empty() && g_map_names->string_keys >= castlemist::skeys::key_count()) return;
    const std::string revision = castlemist::db::bound_archive();
    if (!revision.empty() && g_failed_for == revision) return;
    std::shared_ptr<shell::PortalSource> packs = revision.empty() ? nullptr : shell::portal_dat_source();
    if (!packs) {
        g_error = "Map names need the index. Build it with File > Build Index DB.";
        return;
    }
    // The text files' entries are copied here: the archive's tables belong to this thread.
    const std::string dat = g_app->data_gw2.file_info.file_path;
    const auto entry_of = [](uint32_t file) -> const MftData* {
        const uint32_t base = get_by_base_id(g_app->data_gw2, file);
        return base && base - 1 < g_app->data_gw2.mft_data_list.size() ? &g_app->data_gw2.mft_data_list[base - 1] : nullptr;
    };
    fmt::TextManifest texts;
    std::unordered_map<uint32_t, MftData> entries;
    if (const MftData* e = entry_of(fmt::kTextManifestFile)) texts = fmt::read_text_manifest(read_entry(dat, *e));
    if (!texts.languages.empty())
        for (uint32_t f : texts.languages[0])
            if (const MftData* e = entry_of(f)) entries.emplace(f, *e);
    g_error.clear();
    const auto job = std::make_shared<Job>();
    job->revision = revision;
    g_job = job;
    ++g_workers;
    const HWND notify = g_app->hwnd_main;
    std::thread([=, texts = std::move(texts), entries = std::move(entries)] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::string error;
        std::shared_ptr<const fmt::MapNames> names;
        try {
            fmt::ContentMapDirectory maps;
            const bool ok = packs->content_packs([&](const std::vector<uint8_t>& b) { maps.add_pack(b); }, {}, [&] { return job->stop.load(); });
            maps.finish();
            if (ok && !job->stop) {
                auto read = fmt::name_maps(maps, texts, 0, [&](uint32_t f) {
                    const auto e = entries.find(f);
                    return job->stop || e == entries.end() ? std::vector<uint8_t>() : read_entry(dat, e->second);
                }, &error);
                if (!read.empty() && !job->stop) names = std::make_shared<const fmt::MapNames>(std::move(read));
            } else {
                error = "the content database did not read";
            }
        } catch (const std::exception& e) {
            error = e.what();
        }
        std::string why;   // not kept: read again next time
        if (names) castlemist::core::write_atomic(cache_path(), fmt::map_names_text(*names, revision), why);
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            job->names = std::move(names);
            job->error = std::move(error);
            job->done = true;
        }
        job->ended.notify_all();
        PostMessageW(notify, WM_APP_MAP_NAMES_DONE, 0, 0);
        --g_workers;
    }).detach();
}

void on_map_names_done() {
    // The message may be an old archive's: the job of this one says whether it is done.
    const std::shared_ptr<Job> job = g_job;
    if (!job || !g_app) return;
    std::shared_ptr<const fmt::MapNames> names;
    std::string error;
    {
        std::lock_guard<std::mutex> lock(job->mutex);
        if (!job->done) return;
        names = job->names;
        error = job->error;
    }
    g_job.reset();
    if (names) return set_names(std::move(names));
    g_failed_for = job->revision;
    if (!g_map_names->empty()) return;   // the ones already here stay
    g_error = "The map names did not read: " + error + ".";
    ++g_serial;
}

bool map_names_reading() { return g_job != nullptr; }

std::function<std::shared_ptr<const fmt::MapNames>()> map_names_waiter(std::function<bool()> quit) {
    read_map_names();
    if (!g_job) return [names = g_map_names] { return names; };
    return [job = g_job, have = g_map_names, quit = std::move(quit)] {
        std::unique_lock<std::mutex> lock(job->mutex);
        while (!job->ended.wait_for(lock, std::chrono::milliseconds(50), [&] { return job->done; }))
            if (quit && quit()) return have;
        return job->names ? job->names : have;
    };
}

void stop_map_names() {
    if (g_job) g_job->stop = true;
}
bool map_names_worker_running() { return g_workers > 0; }

const std::wstring* map_codename_for_row(uint32_t base_id) {
    const auto it = g_codename_rows.find(base_id);
    return it == g_codename_rows.end() ? nullptr : &it->second;
}

std::wstring map_names_text_for(uint32_t mft_index) {
    if (!g_app || g_map_names->empty()) return {};
    for (uint32_t f : get_by_file_id(g_app->data_gw2, mft_index + 1))
        if (const std::string s = shell::map_file_details(*g_map_names, f); !s.empty())
            return L"\r\n--- Maps on this file ---\r\n" + utf8_to_wide(s);
    return {};
}

namespace shell {

const fmt::MapNames& map_names() { return *g_map_names; }
void want_map_names() { read_map_names(); }
uint64_t map_names_serial() { return g_serial; }

std::string map_names_status() {
    if (!g_map_names->empty()) return {};
    return g_job ? "Reading the map names..." : g_error;
}

// ------------------------------------------------------------------ words --

std::string map_file_title(const fmt::MapNames& names, uint32_t file_id) {
    const std::string id = std::to_string(file_id);
    if (const std::string& n = names.file_name(file_id); !n.empty()) return n + " (" + id + ")";
    if (const std::string n = names.file_label(file_id); !n.empty()) {   // the stand-in: many maps, one file
        const size_t more = names.by_file(file_id).size() - 1;
        return (more ? n + " and " + std::to_string(more) + (more == 1 ? " more map" : " more maps") : n) + " (" + id + ")";
    }
    if (const std::string& c = names.file_codename(file_id); !c.empty()) return "\xE2\x97\x87 " + c + " (" + id + ")";
    return id;
}

std::string map_file_note(const fmt::MapNames& names, uint32_t file_id) {
    const auto& maps = names.by_file(file_id);
    if (maps.empty()) return {};
    std::string s = fmt::map_id_and_type(*maps.front());
    s[0] = 'M';
    if (!maps.front()->codename.empty()) s += " (" + maps.front()->codename + ")";
    if (maps.size() > 1) s += ", and " + std::to_string(maps.size() - 1) + " more";
    return s;
}

std::string map_file_details(const fmt::MapNames& names, uint32_t file_id, size_t limit) {
    const auto& maps = names.by_file(file_id);
    std::string s;
    for (size_t i = 0; i < maps.size() && i < limit; ++i) {
        std::string line = fmt::map_id_and_type(*maps[i]);
        line[0] = 'M';
        line += ": " + (maps[i]->name.empty() ? std::string("no name") : maps[i]->name);
        if (!maps[i]->codename.empty()) line += "  (" + maps[i]->codename + ")";
        s += "  " + line + "\r\n";
    }
    if (maps.size() > limit) s += "  ... and " + std::to_string(maps.size() - limit) + " more\r\n";
    return s;
}

std::vector<MapChoice> map_choices(const fmt::MapNames& names, const std::string& filter) {
    const auto lower = [](std::string s) {
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return s;
    };
    const size_t from = filter.find_first_not_of(' '), to = filter.find_last_not_of(' ');
    const std::string needle = from == std::string::npos ? std::string() : lower(filter.substr(from, to - from + 1));
    struct Row {
        bool open_world;
        std::string key;
        MapChoice choice;
    };
    std::vector<Row> rows;
    std::set<std::pair<uint32_t, std::string>> seen;
    // By file, so the map a file is called after is the one kept of a repeated name.
    for (uint32_t file : names.files()) {
        if (file == fmt::kContentPlaceholderMapFile) continue;
        const bool named = !names.file_name(file).empty();
        for (const fmt::MapName* m : names.by_file(file)) {
            if (named && m->name.empty()) continue;
            const std::string& name = m->name.empty() ? m->codename : m->name;
            if (name.empty()) continue;
            if (!needle.empty() && lower(name).find(needle) == std::string::npos && lower(m->codename).find(needle) == std::string::npos &&
                std::to_string(m->map_id).find(needle) == std::string::npos && std::to_string(file).find(needle) == std::string::npos)
                continue;
            if (!seen.emplace(file, name).second) continue;
            rows.push_back({(m->type == 5 || m->type == 16) && named, lower(name),
                            {name, fmt::map_id_and_type(*m), file, m->name.empty()}});
        }
    }
    std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.open_world != b.open_world ? a.open_world : a.key < b.key;
    });
    std::vector<MapChoice> out;
    out.reserve(rows.size());
    for (Row& r : rows) out.push_back(std::move(r.choice));
    return out;
}

std::string map_row_name(const fmt::MapNames& names, const std::vector<uint32_t>& file_ids) {
    for (uint32_t f : file_ids)
        if (std::string label = names.file_label(f); !label.empty()) {
            if (const size_t n = names.by_file(f).size(); n > 1) label += "  (+" + std::to_string(n - 1) + ")";
            return label;
        }
    return {};
}

bool map_stand_in(const std::vector<uint32_t>& file_ids) {
    return std::find(file_ids.begin(), file_ids.end(), fmt::kContentPlaceholderMapFile) != file_ids.end();
}

std::vector<uint32_t> map_files_matching(const fmt::MapNames& names, const std::function<bool(const std::string&)>& matches) {
    std::vector<uint32_t> out;
    for (uint32_t file : names.files()) {
        const auto& maps = names.by_file(file);
        if (file == fmt::kContentPlaceholderMapFile) {   // found by the name it is listed under, not by its other 300
            if (matches(names.file_label(file))) out.push_back(file);
            continue;
        }
        if (std::any_of(maps.begin(), maps.end(), [&](const fmt::MapName* m) { return matches(m->name) || matches(m->codename); }))
            out.push_back(file);
    }
    return out;
}

int map_choice_of(const fmt::MapNames& names, const std::vector<MapChoice>& choices, uint32_t number, bool is_file) {
    const auto at = [&](uint32_t file, const std::string& name) {
        for (size_t i = 0; i < choices.size(); ++i)
            if (choices[i].file_id == file && (name.empty() || choices[i].name == name)) return static_cast<int>(i);
        return -1;
    };
    if (const int file = at(number, names.file_name(number)); file >= 0) return file;
    const fmt::MapName* m = is_file ? nullptr : names.by_id(number);
    return m && m->file_id ? at(m->file_id, m->name) : -1;
}

} // namespace shell
} // namespace castlemist::ui
