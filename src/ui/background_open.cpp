/// @file
/// @brief Opening Gw2.dat and its index without holding the window still (detail/background_open.h).

#include "detail/background_open.h"

#include "detail/app_state.h"
#include "detail/index_side.h"

#include "castlemist/core/text.h"
#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <memory>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace castlemist::ui {
namespace {

struct Read {
    WPARAM id = 0;
    std::atomic<bool> stop{false};
    std::thread thread;
    std::function<void()> finish;
};

std::vector<std::unique_ptr<Read>> g_reads;
WPARAM g_last_id = 0;
int g_index_reads = 0;   // start_open_index() reads whose columns are not in place yet

void finish(std::unique_ptr<Read> r) {
    if (r->thread.joinable()) r->thread.join();
    r->finish();
}

} // namespace

void read_in_background(HWND hwnd, std::function<void(const std::atomic<bool>&)> read, std::function<void()> done) {
    auto r = std::make_unique<Read>();
    r->id = ++g_last_id;
    r->finish = std::move(done);
    Read* const p = r.get();
    g_reads.push_back(std::move(r));
    const auto run = [read = std::move(read), p] {
        const castlemist::db::StopReads until(p->stop);
        try {
            read(p->stop);
        } catch (...) {
        }
    };
    try {
        p->thread = std::thread([run, p, hwnd] {
            run();
            // A full message queue refuses the post: the window catches up, or closes.
            while (!PostMessageW(hwnd, WM_APP_BACKGROUND_READ, p->id, 0) && !p->stop) Sleep(20);
        });
    } catch (const std::system_error&) {   // no thread to be had: here, then
        run();
        on_background_read(p->id);
    }
}

void on_background_read(WPARAM id) {
    const auto it = std::find_if(g_reads.begin(), g_reads.end(), [&](const auto& r) { return r->id == id; });
    if (it == g_reads.end()) return;   // settled already
    std::unique_ptr<Read> r = std::move(*it);
    g_reads.erase(it);
    finish(std::move(r));
    // The start is over and builds no content map: who waited for one hears it now.
    if (g_reads.empty() && g_app) release_content_map_waiters();
}

void settle_background_reads() {
    while (!g_reads.empty()) on_background_read(g_reads.front()->id);   // one may start the next
}

void stop_background_reads() {
    for (const auto& r : g_reads) r->stop = true;
    // A read ends at its next step, which can take seconds: the window goes first.
    if (!g_reads.empty() && g_app && g_app->embedded) ShowWindow(GetAncestor(g_app->hwnd_main, GA_ROOT), SW_HIDE);
    for (const auto& r : g_reads)
        if (r->thread.joinable()) r->thread.join();
    g_reads.clear();
    g_index_reads = 0;
}

void start_load_dat(HWND hwnd, std::wstring path, std::function<void(bool)> then) {
    if (!g_app->embedded) {
        then(load_dat_path(hwnd, path.c_str()));
        return;
    }
    struct Loaded {
        Gw2Dat dat;
        std::string revision, error;
        bool ok = false;
    };
    auto loaded = std::make_shared<Loaded>();
    SetWindowTextW(g_app->hwnd_status_label, L"Opening Gw2.dat...");
    // The names go with it when no archive's are in use: nothing reads the content map meanwhile.
    const bool names = begin_content_map_load();
    read_in_background(
        hwnd,
        [loaded, names, path](const std::atomic<bool>& stop) {
            try {
                load_dat_file(loaded->dat, castlemist::core::to_ansi(path));
                loaded->revision = castlemist::db::archive_identity_of(loaded->dat).to_string();
                loaded->ok = true;
            } catch (const std::exception& e) {
                loaded->error = e.what();
            }
            if (!names) return;
            try {
                if (loaded->ok && !stop) load_names_ahead(loaded->dat, loaded->revision);
            } catch (...) {   // the list reads them itself, then
            }
            end_content_map_load();
        },
        [loaded, hwnd, path, then = std::move(then), generation = archive_generation()] {
            if (archive_generation() != generation) {   // the user opened another, which said so
                then(false);
                return;
            }
            SetWindowTextW(g_app->hwnd_status_label, L"Ready");
            if (loaded->ok) install_loaded_dat(hwnd, std::move(loaded->dat), path.c_str(), loaded->revision);
            else MessageBoxA(hwnd, loaded->error.c_str(), "Failed to load .dat", MB_ICONERROR);
            then(loaded->ok);
        });
}

namespace {

void read_index(HWND hwnd, bool silent, std::function<void()> then) {
    namespace db = castlemist::db;
    const db::ConnectionState before = db::connection_state();
    if (!before.connection || g_app->index_loaded) {   // closed, or put in place, while Gw2.dat was read
        then();
        return;
    }
    ++g_index_reads;
    SetWindowTextW(g_app->hwnd_status_label, L"Reading the index...");
    auto side = std::make_shared<IndexSide>();
    read_in_background(
        hwnd, [side](const std::atomic<bool>& stop) {
            const db::OwnConnection own;   // the category tree is read at the same time
            *side = read_index_side(&stop);
        },
        [side, hwnd, silent, before, then = std::move(then)] {
            --g_index_reads;
            const db::ConnectionState now = db::connection_state();
            if (now.connection != before.connection) {   // another index took its place
                then();
            } else if (now.bound != before.bound) {   // another Gw2.dat: it may answer now, or no longer
                read_index(hwnd, silent, then);
            } else {
                apply_index(hwnd, silent, std::move(*side));
                then();
            }
        });
    // The shell's tree reads the same index on a thread of its own: it need not wait.
    if (before.usable && g_app->dat_loaded) shell::notify(shell::Event{shell::EventKind::IndexOpening});
}

} // namespace

void start_open_index(HWND hwnd, bool silent, std::function<void()> then) {
    if (!g_app->embedded) {
        finish_open_index(hwnd, silent);
        then();
        return;
    }
    const std::wstring dat = g_app->dat_loaded ? std::wstring() : dat_of_index(hwnd, silent);
    if (dat.empty()) read_index(hwnd, silent, std::move(then));
    else start_load_dat(hwnd, dat, [hwnd, silent, then = std::move(then)](bool) { read_index(hwnd, silent, then); });
}

bool index_opening() { return g_index_reads > 0 && castlemist::db::usable_for_archive(); }

} // namespace castlemist::ui
