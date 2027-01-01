/// @file
/// @brief Guessed names for models the game's API cannot name (name_guess.h):
///        the main list's "~" Name cells and the info panel's "Name guess" section.
///
/// Guesses live only here, in memory, for this session, this archive and this
/// struct template. They are never written to content_names.tsv and never exported: a
/// guess must not be mistaken for a name later. Only the words an artist left in a model
/// are in the index (db::load_model_words), so the search finds them without reading
/// every model: base_ids_matching_guess() keeps those hits apart from the real names.
///
/// One producer makes every guess: the bounded MODL reader (read_guess_clues, via
/// guess::guess_from_bytes). Two callers use it:
///   - a background worker (guess::GuessWorker) for list rows the index says are
///     models, asked for by the list as rows are drawn: it reads each entry off the
///     archive with its own file handle, most recently drawn rows first, and posts
///     WM_APP_NAME_GUESSES_DONE to the main window;
///   - the selected model, from the bytes the preview already holds.
/// So selecting a row never changes its guess. A worn piece's rig trait has one
/// producer as well: a second, rare worker read of its rig (never the preview's
/// joints). Only the pieces waiting for that rig are redone when it lands
/// (guess::GuessStore), the selected one included.
///
/// Lifetime: the worker is owned here and joined by stop_name_guesses() (WM_DESTROY,
/// and again after the message loop), never left running into static teardown.
/// Archive and template changes start a new generation: queued and pending work of
/// the old one is dropped, and a result is accepted only for the current one.
///
/// Index clues (the sibling and map tiers). The worker asks the index which rare
/// textures the model shares with other models and which maps place it
/// (guess::lookup_index_clues: index_db queries, off this thread); this thread names
/// those models and maps from the content map and the API name cache
/// (resolve_clues) and ranks them against the file's own guess. A clue whose name is
/// still being fetched is kept with its row, registered once with the names it waits
/// for (guess::ClueWaiters, review R25 M1): a timer on the main window requests each
/// such name once (again only after a backoff), and when names or the content map
/// arrive it resolves the rows waiting for them, a bounded batch per tick. Drawing and
/// sorting the list only read what is stored. The selected model's own clues come the
/// same way, from a clues-only worker job: no index query runs on this thread. An index
/// without clue tables (built before them) answers nothing; the status bar says once
/// that rebuilding it adds them.
///
/// The cheap sibling form -- an API-named object that lists one of the model's
/// textures directly (cmap::users_of) -- was measured on 549 unnamed models of a
/// retail Gw2.dat (2026-12-05): 19 hits, every one a Skill listing a generic effect
/// texture that 2 to 23 skills share. Wrong every time, so it is not used: a sibling
/// is another model, named by a skin or mount skin (never a skill), that shares
/// textures at most guess::kSiblingMaxModels models use (name_guess.h for the rules).

#include "detail/app_state.h"
#include "detail/index_side.h"
#include "detail/content_links.h"
#include "detail/name_guess_worker.h"

#include "castlemist/db/index_db.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"

#include <cstring>

namespace castlemist::ui {

namespace ex = castlemist::extract;

namespace {

guess::GuessWorker& worker() {
    static guess::GuessWorker w(guess::run_guess_job);
    return w;
}

// UI thread only.
guess::GuessStore g_store;
uint64_t g_generation = 1;                          // archive and template epoch
std::shared_ptr<const nlohmann::json> g_tpl;        // the template of this epoch
bool g_notify_set = false;
bool g_stopped = false;
bool g_clue_hint_shown = false;  // "rebuild the index for better guesses", once a session
bool g_pump_timer = false;       // the pending-names timer is set
// The selected model's guess, with its reason, for the info panel.
struct Selected {
    uint32_t base_id = 0;
    uint64_t generation = 0;
    const void* model = nullptr;  // the preview it came from
    ex::GuessRead status = ex::GuessRead::NotModel;
    ex::NameGuess guess;    // the file's own guess (labels, shape), rig trait included once known
    uint32_t rig = 0;       // a worn piece waiting for this rig's trait
    ex::ModelShape shape;   // its shape, to redo the guess when the trait lands
    guess::GuessResult result;  // what guess_from_bytes gave, for the store once the clues arrive
    enum class Clues { None, Waiting, Done } clues_state = Clues::None;
    guess::IndexClues clues;  // the index's, once Done
} g_selected;

// The extract worker's guess for the row it extracted (set_precomputed_name_guess),
// taken once by name_guess_text in place of guessing again on this thread.
struct Precomputed {
    uint32_t base_id = 0;
    std::shared_ptr<const guess::GuessResult> result;
    std::shared_ptr<const nlohmann::json> tpl;
} g_precomputed;

ModelWords g_words;   // of the open index

// The open index can answer clue queries (status only: no query runs here).
bool index_has_clues() {
    return g_app && g_app->index_loaded && castlemist::db::status().clue_tables &&
           castlemist::db::usable_for_archive();
}

// The UI thread's names for a model's index clues: its siblings' and maps' fileIds
// (the archive), the objects listing them (the content map) and their API names (the
// name cache, copied). Requests nothing: names not cached yet are pending, and the
// store registers them for pump_clue_names().
guess::ResolvedClues resolve_clues(const guess::IndexClues& c) {
    guess::ClueNames n;
    const bool cmap_ok = !content_map_building() && content_map_current();
    n.ready = cmap_ok;
    n.file_ids = [](uint32_t base) {
        std::vector<uint32_t> v;
        if (base != 0 && base <= g_app->data_gw2.mft_data_list.size()) v = get_by_file_id(g_app->data_gw2, base);
        return v;
    };
    n.users = [cmap_ok](uint32_t fid) {
        std::vector<std::pair<uint32_t, uint32_t>> v;
        if (cmap_ok)
            for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(fid)) v.emplace_back(r.type, r.id);
        return v;
    };
    n.name = [](uint32_t type, uint32_t id) { return content_name_copy(type, id); };
    n.kind = [](uint32_t type) -> const char* {
        const castlemist::cmap::ContentKind* k = castlemist::cmap::content_kind(type);
        return k ? k->name : nullptr;
    };
    return guess::resolve_index_clues(c, n);
}

const guess::GuessStore::Resolve& resolver() {
    static const guess::GuessStore::Resolve r = [](const guess::IndexClues& c) { return resolve_clues(c); };
    return r;
}

// The pending-names pump (review R25 M1): requests the names pending clues wait for
// (each once, then after a backoff), resolves a batch of the rows names or the content
// map have made ready, and sets its timer again while work remains.
constexpr UINT_PTR kCluePumpTimer = 0x4347;  // 'CG'
constexpr size_t kResolveBatch = 128;

void pump_clue_names();

void CALLBACK clue_pump_tick(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    g_pump_timer = false;
    pump_clue_names();
}

void schedule_pump(UINT ms) {
    if (!g_app || !g_app->hwnd_main) return;
    // SetTimer on a timer already set replaces it: the earliest wish wins only when it
    // is the last; good enough for a pump that re-arms itself.
    if (SetTimer(g_app->hwnd_main, kCluePumpTimer, ms, clue_pump_tick)) g_pump_timer = true;
}

void pump_clue_names() {
    if (!g_app || g_stopped) return;
    try {
        const guess::ClueWaiters& w = g_store.clue_waiters();
        if (w.waiting_for_map() && !content_map_building() && content_map_current()) g_store.content_map_ready();
        const auto now = guess::ClueWaiters::Clock::now();
        const std::vector<guess::ClueWaiters::Key> due = g_store.names_due(now);
        if (!due.empty()) {
            std::vector<castlemist::cmap::ContentRef> refs;
            refs.reserve(due.size());
            for (const auto& [type, id] : due) refs.push_back({type, id});
            request_content_names(g_app->hwnd_main, refs);
        }
        // Every 30 ms while rows are ready: redraw just the resolved rows on screen.
        std::vector<uint32_t> resolved;
        if (g_store.resolve_ready(resolver(), kResolveBatch, &resolved) && g_app->hwnd_list)
            castlemist::mft::redraw_rows_showing(g_app->hwnd_list, resolved);
        // Again: soon while rows are ready, at the next retry while names are out, and
        // every second while rows wait for the content map.
        UINT ms = 0;
        if (w.has_ready()) {
            ms = 30;
        } else {
            if (const auto t = w.next_retry()) {
                const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(*t - now).count();
                ms = static_cast<UINT>(std::clamp<long long>(left, 100, 600000));
            }
            if (w.waiting_for_map()) ms = ms ? std::min<UINT>(ms, 1000) : 1000;
        }
        if (ms) schedule_pump(ms);
    } catch (...) {
    }
}

// Once a session, when the list first guesses with an index that has no clue tables.
void maybe_hint_rebuild() {
    if (g_clue_hint_shown || !g_app || !g_app->index_loaded || !castlemist::db::usable_for_archive()) return;
    if (castlemist::db::status().clue_tables) return;
    g_clue_hint_shown = true;
    if (g_app->hwnd_status_label)
        SetWindowTextW(g_app->hwnd_status_label,
                       L"Name guesses: this index predates shared-texture and map clues. Rebuilding it (File > "
                       L"Build Index DB, with a struct template loaded) adds them.");
}

// A new epoch: every guess so far is of another archive or template.
void new_generation(std::shared_ptr<const nlohmann::json> tpl) {
    ++g_generation;
    g_tpl = std::move(tpl);
    g_store.clear();
    g_selected = {};
    g_precomputed = {};
    worker().invalidate(g_generation);
}

// The template of this epoch; a different one (loaded meanwhile) starts a new epoch.
const std::shared_ptr<const nlohmann::json>& current_template() {
    std::shared_ptr<const nlohmann::json> now = castlemist::tpl::get();
    if (now != g_tpl) new_generation(std::move(now));
    return g_tpl;
}

// The index says this base_id is a MODL (its Container column). No index: unknown,
// and the list does not guess -- only a selected model gets one.
bool indexed_as_model(uint32_t base_id) {
    if (!g_app->index_loaded) return false;
    IndexMeta::Entry meta;
    return g_app->index_meta.get(base_id, meta) && meta.container < g_app->idx_cont_names.size() &&
           g_app->idx_cont_names[meta.container] == "MODL";
}

void want_rig(uint32_t file_id);

// Queue one job. False: refused (shut down, or no thread could start); nothing queued.
bool enqueue(guess::GuessJob job) {
    if (g_stopped) return false;
    if (!g_notify_set) {
        worker().invalidate(g_generation);  // the worker publishes this epoch only
        const HWND hwnd = g_app->hwnd_main;
        worker().set_notify([hwnd] { return PostMessageW(hwnd, WM_APP_NAME_GUESSES_DONE, 0, 0) != FALSE; });
        g_notify_set = true;
    }
    job.dat_path = g_app->data_gw2.file_info.file_path;
    job.generation = g_generation;
    job.tpl = g_tpl;
    std::vector<guess::GuessJob> dropped;
    const bool ok = worker().submit(std::move(job), dropped);
    bool selection_dropped = false;
    for (const guess::GuessJob& d : dropped) {
        // Forgotten, not failed: the row asks again when it is drawn again.
        if (d.rig)
            g_store.set_rig_pending(d.rig_file_id, false);
        else if (d.clues_only)
            selection_dropped |= d.base_id == g_selected.base_id && g_selected.clues_state == Selected::Clues::Waiting;
        else
            g_store.forget(d.base_id);
    }
    if (selection_dropped) {
        // The selected model's clues will not come: its own guess goes to its row now.
        g_selected.clues_state = Selected::Clues::None;
        if (g_store.select(g_selected.result, want_rig))
            castlemist::mft::redraw_rows_showing(g_app->hwnd_list, {g_selected.base_id});
        if (g_app->current_mft_index + 1 == g_selected.base_id) refresh_entry_info();
    }
    return ok;
}

// Queue a read of the rig `file_id` unless its trait is known or on its way.
void want_rig(uint32_t file_id) {
    if (!file_id || g_store.rig_trait(file_id) || g_store.rig_pending(file_id)) return;
    const uint32_t base = get_by_base_id(g_app->data_gw2, file_id);  // fileId -> baseId
    if (base == 0 || base > g_app->data_gw2.mft_data_list.size()) {
        g_store.rig_done(file_id, "");
        return;
    }
    guess::GuessJob j;
    j.rig = true;
    j.rig_file_id = file_id;
    j.entry = g_app->data_gw2.mft_data_list[base - 1];
    g_store.set_rig_pending(file_id, true);
    if (!enqueue(std::move(j))) g_store.set_rig_pending(file_id, false);
}

// The row's in-game name, if it has one or one is on its way ("..."): a guess never
// stands in for either.
bool has_real_name(uint32_t mft_index) {
    std::wstring real;
    return name_for_files(get_by_file_id(g_app->data_gw2, mft_index + 1), false, real);
}

} // namespace

const char* ModelWords::of(uint32_t base) const {
    const auto it = std::lower_bound(at.begin(), at.end(), std::pair<uint32_t, uint32_t>(base, 0));
    return it == at.end() || it->first != base ? nullptr : text.c_str() + it->second;
}

ModelWords read_model_words() {
    ModelWords w;
    if (!castlemist::db::usable_for_archive()) return w;
    castlemist::db::load_model_words([&](uint32_t base, const char* words) {
        w.at.emplace_back(base, static_cast<uint32_t>(w.text.size()));
        w.text.append(words, std::strlen(words) + 1);
    });
    return w;
}

void set_model_words(ModelWords words) {
    next_names_epoch();
    g_words = std::move(words);
}

std::vector<uint32_t> base_ids_matching_guess(const std::wstring& key) {
    std::vector<uint32_t> out;
    find_guesses(key, out).finish();
    return out;
}

Sliced find_guesses(std::wstring key, std::vector<uint32_t>& out) {
    std::wstring shown;
    const NameKey match(key);
    size_t step = 0;
    for (const auto& [base, at] : g_words.at) {
        if (++step % 512 == 0) co_await Sliced::Pause{};
        if (match(g_words.text.c_str() + at) &&
            castlemist::mft::row_name_of(g_app->hwnd_list, base, false, shown) == castlemist::mft::RowNameTier::Guess)
            out.push_back(base);
    }
}

bool guess_for_row(uint32_t base_id, bool fetch, std::wstring& text) {
    // Runs inside the list's WM_NOTIFY: nothing may escape.
    bool known = false;   // the index's words stand in until the model is read
    try {
        // While the content map builds, a blank Name may yet become a real one.
        if (!g_app || !g_app->dat_loaded || content_map_building()) return false;
        const guess::GuessStore::Entry* e = g_store.find(base_id);
        if (!e || !e->done)
            if (const char* words = g_words.of(base_id)) {
                text = utf8_to_wide(words);
                known = true;
            }
        if (e) {
            // Only what is stored: clues waiting for names are resolved by the pump.
            if (!e->done || e->text.empty()) return known;
            text = utf8_to_wide(e->text);
            return true;
        }
        if (!fetch || g_stopped || base_id == 0 || base_id > g_app->data_gw2.mft_data_list.size() ||
            !indexed_as_model(base_id))
            return known;
        // No struct template yet (it loads with the first model previewed): nothing to
        // parse with, so ask again later rather than mark the row as unguessable.
        if (!current_template()) return known;
        guess::GuessJob j;
        j.base_id = base_id;
        j.entry = g_app->data_gw2.mft_data_list[base_id - 1];
        g_store.mark_queued(base_id);
        if (!enqueue(std::move(j))) g_store.forget(base_id);
        maybe_hint_rebuild();
    } catch (...) {
        g_store.forget(base_id);
    }
    return known;
}

void add_guessed_bases(std::vector<uint32_t>& out) {
    g_store.each_guess([&](uint32_t base) { out.push_back(base); });
    for (const auto& [base, at] : g_words.at) out.push_back(base);
}

bool guess_shown_peek(uint32_t base_id, const std::vector<uint32_t>& file_ids) {
    if (!g_app || !g_app->dat_loaded) return false;
    const guess::GuessStore::Entry* e = g_store.find(base_id);
    if (e && e->done ? e->text.empty() : !g_words.of(base_id)) return false;
    return !content_map_building() && !real_name_peek(file_ids);
}

void on_name_guesses_done() {
    if (!g_app) return;
    std::vector<guess::GuessResult> results = worker().take();
    // The rows whose Name cell may read differently now: only those on screen redraw.
    std::vector<uint32_t> changed;
    for (const guess::GuessResult& r : results) {
        if (r.generation != g_generation) continue;  // of another archive or template
        if (r.clues_only) {
            // The selected model's index clues: its guess, and its row, now rank them.
            if (g_selected.base_id != r.base_id || g_selected.generation != g_generation ||
                g_selected.clues_state != Selected::Clues::Waiting)
                continue;
            g_selected.clues_state = Selected::Clues::Done;
            g_selected.clues = r.clues;
            guess::GuessResult full = g_selected.result;
            full.clues = r.clues;
            if (g_store.select(full, want_rig, resolver())) changed.push_back(r.base_id);
            if (g_app->current_mft_index + 1 == g_selected.base_id) refresh_entry_info();
            continue;
        }
        if (r.rig) {
            const std::string trait = r.status == ex::GuessRead::Ok ? r.rig_trait : std::string();
            g_store.rig_done(r.rig_file_id, trait, &changed);
            if (g_selected.rig && g_selected.rig == r.rig_file_id && g_selected.generation == g_generation) {
                g_selected.guess = guess::with_rig_trait(g_selected.shape, trait);
                g_selected.rig = 0;
                if (g_app->current_mft_index + 1 == g_selected.base_id) refresh_entry_info();
            }
            continue;
        }
        if (g_store.finish(r, want_rig, resolver())) changed.push_back(r.base_id);
    }
    if (!changed.empty()) castlemist::mft::redraw_rows_showing(g_app->hwnd_list, changed);
    if (g_store.clue_waiters().bases()) schedule_pump(10);  // new names to request, perhaps
}

void on_content_names_for_guesses() {
    if (!g_app || g_stopped || !g_store.clue_waiters().keys()) return;
    g_store.names_arrived([](const std::vector<guess::ClueWaiters::Key>& keys) { return content_names_cached(keys); });
    if (g_store.clue_waiters().has_ready()) schedule_pump(10);
}

void on_content_map_for_guesses() {
    if (!g_app || g_stopped || !g_store.clue_waiters().waiting_for_map()) return;
    schedule_pump(10);
}

void reset_name_guesses() {
    new_generation(castlemist::tpl::get());
}

void on_index_changed_for_guesses() {
    // Another index may have clue tables, or lack them: every guess is redone.
    new_generation(castlemist::tpl::get());
    if (g_app && g_app->hwnd_list) castlemist::mft::redraw_visible_rows(g_app->hwnd_list);
}

void on_struct_template_installed() {
    new_generation(castlemist::tpl::get());
    if (g_app) castlemist::mft::redraw_visible_rows(g_app->hwnd_list);  // the Name cells ask again
}

void stop_name_guesses() {
    g_stopped = true;
    if (g_pump_timer && g_app && g_app->hwnd_main) KillTimer(g_app->hwnd_main, kCluePumpTimer);
    g_pump_timer = false;
    worker().shutdown();
    g_store.clear();
    g_selected = {};
    g_precomputed = {};
    g_notify_set = false;
}

void set_precomputed_name_guess(uint32_t mft_index, std::shared_ptr<const guess::GuessResult> result,
                                std::shared_ptr<const nlohmann::json> tpl) {
    g_precomputed = {};
    if (!result || !tpl) return;
    g_precomputed.base_id = mft_index + 1;
    g_precomputed.result = std::move(result);
    g_precomputed.tpl = std::move(tpl);
}

std::wstring name_guess_text(uint32_t mft_index) {
    if (!g_app || g_app->current_entry().kind != PreviewKind::Model || !g_app->current_entry().model) return {};
    // Only an archive entry, and only the one on show: a loose file or an NPC dialog's
    // model comes with UINT32_MAX and must not land a guess on some list row.
    if (mft_index >= g_app->data_gw2.mft_data_list.size() || mft_index != g_app->current_mft_index) return {};
    const uint32_t base_id = mft_index + 1;
    if (g_app->index_asset_paths.contains(base_id) || content_map_building() || has_real_name(mft_index))
        return {};
    const ModelPreview& m = *g_app->current_entry().model;
    try {
        const std::shared_ptr<const nlohmann::json>& tpl = current_template();
        if (!tpl) return {};
        if (g_selected.base_id != base_id || g_selected.generation != g_generation || g_selected.model != &m) {
            // The worker's producer, on the bytes on show: already run by the extract
            // worker when it read this entry with this template, else here.
            guess::GuessResult r = g_precomputed.result && g_precomputed.base_id == base_id && g_precomputed.tpl == tpl
                                       ? *g_precomputed.result
                                       : guess::guess_from_bytes(base_id, g_app->current_entry().decompressed, *tpl);
            g_precomputed = {};
            r.generation = g_generation;
            g_selected = {};
            g_selected.base_id = base_id;
            g_selected.generation = g_generation;
            g_selected.model = &m;
            g_selected.status = r.status;
            g_selected.guess = r.guess;
            g_selected.result = r;
            if (const uint32_t rig = r.shape.external_rig) {
                if (const std::string* t = g_store.rig_trait(rig)) {
                    g_selected.guess = guess::with_rig_trait(r.shape, *t);
                } else {
                    g_selected.rig = rig;  // on_name_guesses_done() finishes it
                    g_selected.shape = r.shape;
                }
            }
            // With an index that has clue tables, the row's entry is replaced only once
            // the clues are here (a clues-only job), so a row showing "like: ..." does not
            // fall back to its label meanwhile.
            guess::GuessJob j;
            j.base_id = base_id;
            j.clues_only = true;
            if (index_has_clues() && enqueue(std::move(j)))
                g_selected.clues_state = Selected::Clues::Waiting;
            else if (g_store.select(r, want_rig))
                castlemist::mft::redraw_rows_showing(g_app->hwnd_list, {base_id});
        }
    } catch (...) {
        return {};
    }
    std::wstring s = L"\r\n--- Name guess ---\r\n";
    // The file's guess, ranked against the index's clues once they are here (names
    // resolved now: ones that arrived since are used).
    ex::NameGuess g = g_selected.guess;
    bool names_pending = false;
    if (g_selected.clues_state == Selected::Clues::Done) {
        const guess::ResolvedClues rc = resolve_clues(g_selected.clues);
        g = guess::apply_index_clues(g_selected.guess, rc);
        names_pending = rc.pending;
    }
    std::wstring index_note;
    if (g_selected.clues_state == Selected::Clues::Waiting)
        index_note = L"Looking up shared textures and map props in the index...\r\n";
    else if (names_pending)
        index_note = L"Some names of models sharing its textures, or of maps placing it, are being looked up.\r\n";
    else if (g_app->index_loaded && castlemist::db::usable_for_archive() && !castlemist::db::status().clue_tables)
        index_note = L"This index has no shared-texture or map clues; rebuilding it (File > Build Index DB, with "
                     L"a struct template loaded) adds them.\r\n";
    if (g.empty()) {
        if (g_selected.status != ex::GuessRead::Ok && g_selected.status != ex::GuessRead::NoMeshes)
            return s + L"None: the model's names could not be read (" +
                   utf8_to_wide(ex::guess_read_name(g_selected.status)) + L").\r\n" + index_note;
        return s + L"None: nothing in this model names it (no meaningful material or mesh label, and "
                   L"no shape to go on).\r\n" + index_note;
    }
    s += L"~ " + utf8_to_wide(g.text) + L"\r\n";
    s += L"Guessed from " + utf8_to_wide(g.reason) + L".\r\n";
    if (g_selected.rig && g_store.rig_pending(g_selected.rig)) s += L"Its rig is being read; the guess may gain the rig's trait.\r\n";
    s += index_note;
    s += L"A guess, not the game's name: shown grayed with \"~\" in the list, never exported.\r\n";
    return s;
}

} // namespace castlemist::ui
