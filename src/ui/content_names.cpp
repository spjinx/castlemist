/// @file
/// @brief Game names for content objects, and the info panel's "Game content"
///        section built from them. Names come from the public GW2 API (no key)
///        on a background thread, a batch at a time, and are kept in
///        content_names.tsv beside the exe so each id is only ever fetched once.
///        An object the API has not named is called what the game's own text calls it
///        (castlemist/format/content_text_names.h): that needs no download.

#include "detail/app_state.h"
#include "detail/content_folders.h"
#include "detail/content_links.h"
#include "detail/popup_host.h"
#include "detail/text_names.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_names.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/content_type_names.h"
#include "castlemist/format/gadgets.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_pictures.h"
#include "castlemist/ui/shell_new_version.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui {

namespace cmap = castlemist::cmap;

// ---- formatting (no Win32, no network)

std::wstring format_content_ref(const cmap::ContentRef& r, const NameLookup& name) {
    const cmap::ContentKind* k = cmap::content_kind(r.type);
    const char* kind = cmap::named_kind(r.type);
    wchar_t head[64];
    if (kind)
        swprintf(head, 64, L"%hs %u", kind, r.id);
    else
        swprintf(head, 64, L"%hs #%u", castlemist::cschema::content_type_text(r.type).c_str(), r.id);
    std::wstring s = head;
    if (!kind) return s;
    if (const std::string* n = name(r.type, r.id)) {
        if (!n->empty()) s += L"  " + utf8_to_wide(*n);
    } else {
        s += L"  (looking up name...)";
    }
    if (k && k->chat_header) {
        const std::string link = castlemist::chat::encode_id(k->chat_header, r.id);
        s += L"  " + std::wstring(link.begin(), link.end());
    }
    return s;
}

std::wstring format_content_links(const std::vector<LinkedObject>& users, size_t total, const NameLookup& name,
                                  bool used, const std::wstring& folder) {
    std::wstring s = L"\r\n--- Game content ---\r\n";
    if (!folder.empty()) s += L"Content folder: " + folder + L"\r\n";
    if (total == 0)
        return s + (used || !folder.empty()
                        ? L"Game content uses this file, but the content map does not say which object.\r\n"
                        : L"No content object (item, skin, map, ...) lists this file as an asset.\r\n");
    wchar_t head[96];
    swprintf(head, 96, L"Used by %zu content object%ls:\r\n", total, total == 1 ? L"" : L"s");
    s += head;
    constexpr size_t kGrantersShown = 8;
    for (const LinkedObject& u : users) {
        s += L"  " + format_content_ref(u.ref, name) + L"\r\n";
        for (size_t i = 0; i < u.granted_by.size() && i < kGrantersShown; ++i)
            s += L"      unlocked by " + format_content_ref(u.granted_by[i], name) + L"\r\n";
        if (u.granted_by.size() > kGrantersShown) {
            wchar_t more[64];
            swprintf(more, 64, L"      ... and %zu more\r\n", u.granted_by.size() - kGrantersShown);
            s += more;
        }
    }
    if (total > users.size()) {
        wchar_t more[64];
        swprintf(more, 64, L"  ... and %zu more\r\n", total - users.size());
        s += more;
    }
    return s;
}

namespace {

constexpr uint32_t kFileName = 0xFFFFFFFE;   // in the name cache: the id is a file's, not an object's
constexpr uint32_t kMapType = 45;   // cmap::content_kind: "Map"
constexpr const wchar_t* kBlank = L" \t";

std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), static_cast<DWORD>(s.size()));
    return s;
}
} // namespace

bool is_name_query(const std::wstring& text) {
    for (wchar_t c : text)
        if (!wcschr(kBlank, c) && (c < L'0' || c > L'9')) return true;
    return false;
}

std::wstring name_query_key(const std::wstring& text) {
    const size_t b = text.find_first_not_of(kBlank);
    if (b == std::wstring::npos) return {};
    const size_t e = text.find_last_not_of(kBlank);
    return lower(text.substr(b, e - b + 1));
}

NameKey::NameKey(const std::wstring& key) : wide_(key) {
    if (std::all_of(key.begin(), key.end(), [](wchar_t c) { return c < 0x80; }))
        for (wchar_t c : key) ascii_ += static_cast<char>(c);
}

bool NameKey::operator()(const std::string& name) const {
    if (name.empty() || wide_.empty()) return false;
    // Plain letters on both sides need no conversion: a search asks some 100,000 names.
    if (!ascii_.empty() && std::all_of(name.begin(), name.end(), [](char c) { return static_cast<unsigned char>(c) < 0x80; })) {
        const auto small = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
        return std::search(name.begin(), name.end(), ascii_.begin(), ascii_.end(),
                           [&](char a, char b) { return small(a) == b; }) != name.end();
    }
    return lower(utf8_to_wide(name)).find(wide_) != std::wstring::npos;
}

bool name_matches(const std::string& name, const std::wstring& key) { return NameKey(key)(name); }

// ---- the name cache file

bool load_name_cache(const std::wstring& path, std::unordered_map<uint64_t, std::string>& names) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    char line[1024];
    while (std::fgets(line, sizeof line, f)) {
        // A last line without its newline is a write cut short (a crash mid-append): not trusted.
        const size_t len = std::strlen(line);
        if ((len == 0 || line[len - 1] != '\n') && std::feof(f)) break;
        unsigned type = 0, id = 0;
        int used = 0;
        if (std::sscanf(line, "%u\t%u\t%n", &type, &id, &used) < 2 || used == 0) continue;
        std::string n = line + used;
        while (!n.empty() && (n.back() == '\n' || n.back() == '\r')) n.pop_back();
        if (cmap::is_missing_text(n)) n.clear();
        names[content_name_key(type, id)] = n;
    }
    std::fclose(f);
    return true;
}

bool append_name_cache(const std::wstring& path, const std::string& text, std::string* error) {
    const auto failed = [&](const char* what) {
        if (error) *error = std::string(what) + " (Win32 error " + std::to_string(GetLastError()) + ")";
        return false;
    };
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return failed("cannot open the name cache");
    struct Closer {
        HANDLE h;
        ~Closer() { CloseHandle(h); }
    } closer{h};
    LARGE_INTEGER end{};
    if (!GetFileSizeEx(h, &end)) return failed("cannot size the name cache");
    // R10: a torn last line (a crash mid-append) is cut back to the last newline, not ended with
    // one: ending it would turn "123<TAB>456<TAB>Par" into a complete record of the wrong name.
    if (end.QuadPart > 0) {
        LONGLONG keep = end.QuadPart;
        char buf[4096];
        bool found = false;
        while (keep > 0 && !found) {
            const LONGLONG from = keep > LONGLONG(sizeof buf) ? keep - LONGLONG(sizeof buf) : 0;
            const DWORD want = static_cast<DWORD>(keep - from);
            LARGE_INTEGER at{};
            at.QuadPart = from;
            DWORD got = 0;
            if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN) || !ReadFile(h, buf, want, &got, nullptr) || got != want)
                return failed("cannot read the name cache");
            for (DWORD i = want; i > 0; --i)
                if (buf[i - 1] == '\n') {
                    keep = from + i;
                    found = true;
                    break;
                }
            if (!found) keep = from;
        }
        if (keep != end.QuadPart) {
            LARGE_INTEGER at{};
            at.QuadPart = keep;
            if (!SetFilePointerEx(h, at, nullptr, FILE_BEGIN) || !SetEndOfFile(h) || !FlushFileBuffers(h))
                return failed("cannot cut the torn last line of the name cache");
            end = at;
        }
    }
    if (!SetFilePointerEx(h, end, nullptr, FILE_BEGIN)) return failed("cannot seek in the name cache");
    DWORD wrote = 0;
    if (WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) && wrote == text.size() &&
        FlushFileBuffers(h))
        return true;
    failed("cannot append to the name cache");
    // Back to the old end, so the lines already there stay whole.
    if ((!SetFilePointerEx(h, end, nullptr, FILE_BEGIN) || !SetEndOfFile(h)) && error)
        *error += "; nor cut it back (the torn line is cut off before the next append)";
    return false;
}

// ---- the name cache

namespace {

std::mutex g_names_mutex;
// Never destroyed: names_worker() can be waiting for an answer while the program ends.
std::unordered_map<uint64_t, std::string>& g_names = *new std::unordered_map<uint64_t, std::string>;  // "" = the API has no name for it
std::set<uint64_t>& g_wanted = *new std::set<uint64_t>;   // queued for the worker
bool g_names_loaded = false;
bool g_worker_running = false;
ULONGLONG g_offline_until = 0;  // after a failed fetch, don't retry before this tick
HWND g_names_notify = nullptr;

const wchar_t* const kOnlinePref = L"OnlineNames";   // 0 = off; none = on
std::atomic<bool>& online_names() {
    static std::atomic<bool> on{read_ui_pref_dword(kOnlinePref).value_or(1) != 0};
    return on;
}

std::wstring names_cache_path() {
    std::wstring p = cmap_cache_path();
    return p.substr(0, p.find_last_of(L"\\/") + 1) + L"content_names.tsv";
}

// Call with g_names_mutex held.
void load_names_locked() {
    if (g_names_loaded) return;
    g_names_loaded = true;
    load_name_cache(names_cache_path(), g_names);
}

// The API's name alone: nullptr = not asked yet, "" = it has none.
const std::string* api_name(uint32_t type, uint32_t id) {
    std::lock_guard<std::mutex> lock(g_names_mutex);
    load_names_locked();
    const auto it = g_names.find(content_name_key(type, id));
    return it == g_names.end() ? nullptr : &it->second;  // entries are never erased, so the pointer stays valid
}

// Appends `fresh` to the cache (append_name_cache). The cache stays an append-only log (a bulk
// download appends a page at a time; rewriting the whole file each page would be quadratic).
// Appenders (the names worker, the bulk download) take turns.
void append_names(const std::vector<std::pair<uint64_t, std::string>>& fresh) {
    if (fresh.empty()) return;
    std::string text;
    for (const auto& [k, n] : fresh) {
        std::string clean = n;
        std::replace(clean.begin(), clean.end(), '\t', ' ');
        std::replace(clean.begin(), clean.end(), '\n', ' ');
        std::replace(clean.begin(), clean.end(), '\r', ' ');
        text += std::to_string(static_cast<unsigned>(k >> 32)) + '\t' + std::to_string(static_cast<unsigned>(k)) + '\t' +
                clean + '\n';
    }
    static std::mutex append_mutex;
    std::lock_guard<std::mutex> lock(append_mutex);
    append_name_cache(names_cache_path(), text);   // on failure those names are fetched again next time
}

// Drains g_wanted a batch at a time, grouped by type (one endpoint each).
void names_worker() {
    castlemist::character::WinHttpClient http;
    castlemist::character::Gw2Api api(http, "");
    for (;;) {
        std::map<uint32_t, std::vector<uint32_t>> batch;
        {
            std::lock_guard<std::mutex> lock(g_names_mutex);
            if (g_wanted.empty()) {
                g_worker_running = false;
                break;
            }
            // A few API pages per round, so a big list fills in as it goes.
            constexpr size_t kPerRound = 600;
            size_t taken = 0;
            for (auto it = g_wanted.begin(); it != g_wanted.end() && taken < kPerRound; ++taken) {
                batch[static_cast<uint32_t>(*it >> 32)].push_back(static_cast<uint32_t>(*it));
                it = g_wanted.erase(it);
            }
        }
        std::vector<std::pair<uint64_t, std::string>> fresh;
        bool failed = false;
        for (const auto& [type, ids] : batch) {
            const cmap::ContentKind* k = cmap::content_kind(type);
            if (!k) continue;
            try {
                std::map<uint32_t, std::string> got = api.names(k->api, ids);
                for (uint32_t id : ids) {
                    auto it = got.find(id);
                    fresh.push_back({content_name_key(type, id), it == got.end() ? std::string() : it->second});
                }
            } catch (const std::exception&) {
                failed = true;  // offline / API down: leave these unknown, try again later
            }
        }
        {
            std::lock_guard<std::mutex> lock(g_names_mutex);
            for (const auto& [key, n] : fresh) g_names[key] = cmap::is_missing_text(n) ? std::string() : n;
            if (failed) {
                g_offline_until = GetTickCount64() + 60 * 1000;
                g_wanted.clear();
            }
        }
        append_names(fresh);
        if (!fresh.empty() && g_names_notify && IsWindow(g_names_notify))
            PostMessageW(g_names_notify, WM_APP_CONTENT_NAMES_DONE, 0, 0);
    }
}

// ---- downloading every name at once (Tools > Download all game names)

std::atomic<bool> g_bulk_running{false};
bool g_bulk_after_cmap = false;  // start once the content map build finishes (UI thread only)
std::string g_bulk_error;        // why the last bulk run stopped; read after WM_APP_NAMES_BULK_DONE
bool g_bulk_failed = false;      // the last bulk run stopped early (UI thread only)
std::atomic<bool> g_bulk_cancel{false};  // app exit: stop after the current request
// The archive revision and fingerprint whose content map the running (or last) bulk
// run's ids were taken from, on the UI thread when it started (UI thread only).
std::string g_bulk_source_rev;
castlemist::db::DatFingerprint g_bulk_source_fp;

// Waits @p ms, or less once the run is cancelled.
void bulk_wait(DWORD ms) {
    for (DWORD waited = 0; waited < ms && !g_bulk_cancel.load();) {
        const DWORD slice = std::min<DWORD>(100, ms - waited);
        Sleep(slice);
        waited += slice;
    }
}

// @p get, waiting out the API's rate limit (HTTP 429) or a timed-out request (status 0)
// a few times before giving up. Other failures throw.
template <class Get> auto patiently(const Get& get) {
    for (int attempt = 0;; ++attempt) {
        try {
            return get();
        } catch (const castlemist::character::ApiError& e) {
            if ((e.status() != 429 && e.status() != 0) || attempt >= 6 || g_bulk_cancel.load()) throw;
            bulk_wait(e.status() == 429 ? 15000 : 5000);
        }
    }
}

// @p objects: the content map's objects, copied on the UI thread when the run started
// (review R27 H2): File > Open may retire and clear the shared map meanwhile.
void bulk_worker(HWND notify, std::vector<cmap::ContentRef> objects) {
    // Every object the API can name that isn't cached yet, by endpoint.
    std::map<uint32_t, std::vector<uint32_t>> todo;  // type -> ids
    size_t total = 0;
    {
        std::lock_guard<std::mutex> lock(g_names_mutex);
        load_names_locked();
        for (const cmap::ContentRef& r : objects)
            if (cmap::content_kind(r.type) && !g_names.count(content_name_key(r.type, r.id))) {
                todo[r.type].push_back(r.id);
                ++total;
            }
    }
    castlemist::character::WinHttpClient http;
    castlemist::character::Gw2Api api(http, "");
    constexpr DWORD kPaceMs = 250;  // ~4 requests/s, under the ~300/min limit
    size_t done = 0;
    bool ok = true;
    PostMessageW(notify, WM_APP_NAMES_PROGRESS, 0, static_cast<LPARAM>(total));
    // Skins first (the wardrobes wait for them, and they are few beside the items); achievements last -- that endpoint is slow
    // (~20 s for 200 ids, past the client's timeout), so it goes 50 at a time.
    std::vector<uint32_t> order;
    for (const auto& [type, ids] : todo) order.push_back(type);
    const auto rank = [](uint32_t type) { return type == cmap::CONTENT_TYPE_SKIN ? 0 : type == 0 ? 2 : 1; };
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return rank(a) < rank(b); });
    for (uint32_t type : order) {
        std::vector<uint32_t>& ids = todo[type];
        std::sort(ids.begin(), ids.end());
        const char* endpoint = cmap::content_kind(type)->api;
        const size_t kPage = type == 0 ? 50 : 200;  // 200 = the API's ?ids= limit
        for (size_t at = 0; at < ids.size() && ok; at += kPage) {
            if (g_bulk_cancel.load()) {
                g_bulk_error = "cancelled";
                ok = false;
                break;
            }
            const std::vector<uint32_t> page(ids.begin() + at, ids.begin() + std::min(ids.size(), at + kPage));
            std::vector<std::pair<uint64_t, std::string>> fresh;
            try {
                std::map<uint32_t, std::string> got = patiently([&] { return api.names(endpoint, page); });
                for (uint32_t id : page) {
                    auto it = got.find(id);
                    fresh.push_back({content_name_key(type, id), it == got.end() ? std::string() : it->second});
                }
            } catch (const std::exception& e) {
                g_bulk_error = std::string(endpoint) + ": " + e.what();
                ok = false;  // offline / API down: keep what we have; running it again resumes
                break;
            }
            {
                std::lock_guard<std::mutex> lock(g_names_mutex);
                for (const auto& [key, n] : fresh) g_names[key] = cmap::is_missing_text(n) ? std::string() : n;
            }
            append_names(fresh);
            done += page.size();
            PostMessageW(notify, WM_APP_NAMES_PROGRESS, static_cast<WPARAM>(done), static_cast<LPARAM>(total));
            if ((done / kPage) % 10 == 0) PostMessageW(notify, WM_APP_CONTENT_NAMES_DONE, 0, 0);
            bulk_wait(kPaceMs);
        }
        if (!ok) break;
    }
    // Few and in one answer each, so they are asked for every time.
    static constexpr std::pair<uint32_t, const char*> kLists[] = {{kQuestNames, "quests"}, {kStoryNames, "stories"}, {kSeasonNames, "stories/seasons"}};
    for (const auto& [type, list] : kLists) {
        if (!ok) break;
        if (g_bulk_cancel.load()) {
            g_bulk_error = "cancelled";
            ok = false;
            break;
        }
        try {
            std::vector<std::pair<uint64_t, std::string>> fresh;
            for (auto& [id, name] : api_list_names(patiently([&] { return api.raw(std::string("/v2/") + list + "?ids=all"); }))) {
                const uint64_t key = content_name_key(type, id);
                std::lock_guard<std::mutex> lock(g_names_mutex);
                if (std::string& known = g_names[key]; known != name) known = name, fresh.push_back({key, std::move(name)});
            }
            append_names(fresh);
        } catch (const std::exception& e) {
            g_bulk_error = std::string(list) + ": " + e.what();
            ok = false;
        }
        bulk_wait(kPaceMs);
    }
    if (ok) try {
        std::vector<std::pair<uint64_t, std::string>> fresh;
        for (const auto& [file, name] : profession_pictures(patiently([&] { return api.raw("/v2/professions?ids=all"); }))) {
            const uint64_t key = content_name_key(kFileName, file);
            std::lock_guard<std::mutex> lock(g_names_mutex);
            if (g_names.emplace(key, name).second) fresh.push_back({key, name});
        }
        append_names(fresh);
    } catch (const std::exception& e) {
        g_bulk_error = std::string("professions: ") + e.what();
        ok = false;
    }
    g_bulk_running = false;
    PostMessageW(notify, WM_APP_CONTENT_NAMES_DONE, 0, 0);
    PostMessageW(notify, WM_APP_NAMES_BULK_DONE, ok ? 1 : 0, static_cast<LPARAM>(total));
}

} // namespace

void download_all_names(HWND hwnd, bool quiet) {
    if (g_bulk_running) {
        SetWindowTextW(g_app->hwnd_status_label, L"Game names are already downloading.");
        return;
    }
    switch (ensure_content_map(hwnd)) {
    case CmapEnsure::Ready: break;
    case CmapEnsure::Started:
    case CmapEnsure::Building:
        g_bulk_after_cmap = true;
        SetWindowTextW(g_app->hwnd_status_label, L"Building the content map first, then downloading game names...");
        return;
    default:
        g_bulk_after_cmap = false;   // a map built later, for something else, starts no download
        if (quiet)
            SetWindowTextW(g_app->hwnd_status_label, L"Game names: open the .dat and an index to build the content map.");
        else
            popup_notice(hwnd, L"Game names come from the content map, which is built from the .dat.\n\n"
                               L"Open the .dat and an index DB first.", L"castlemist", MB_ICONINFORMATION | MB_OK);
        return;
    }
    g_bulk_after_cmap = false;
    g_bulk_failed = false;
    g_bulk_cancel = false;
    // The ids and the archive they belong to, taken here on the UI thread, where the map
    // is current for the bound archive (Ready) and nothing can retire it meanwhile.
    g_bulk_source_rev = castlemist::db::bound_archive();
    g_bulk_source_fp = castlemist::db::fingerprint_of(g_app->data_gw2);
    std::vector<cmap::ContentRef> objects = cmap::objects();
    g_bulk_running = true;
    {
        std::lock_guard<std::mutex> lock(g_names_mutex);
        g_wanted.clear();  // the bulk run covers these
    }
    std::thread(bulk_worker, hwnd, std::move(objects)).detach();
}

bool names_stamp_applies(const std::string& source_rev, const std::string& bound_rev) {
    return !source_rev.empty() && source_rev == bound_rev;
}

void cancel_names_download() { g_bulk_cancel = true; }

bool names_download_running() { return g_bulk_running.load(); }

// Waiting on the map counts only while it builds: a build that could not start leaves
// g_bulk_after_cmap set with nothing to wait for.
bool names_download_active() { return g_bulk_running || (g_bulk_after_cmap && content_map_building()); }

std::wstring names_download_failure() { return g_bulk_failed ? utf8_to_wide(g_bulk_error) : std::wstring(); }

void clear_names_download_failure() { g_bulk_failed = false; }

void on_main_cmap_done(HWND hwnd) {
    if (g_bulk_after_cmap) download_all_names(hwnd, true);   // asked for while the map was built
    PostMessageW(hwnd, WM_APP_CONTENT_NAMES_DONE, 0, 0);     // the names in the game's files show now
    on_content_map_for_guesses();  // guesses whose clues waited for the map
}

void on_names_progress(size_t done, size_t total) {
    wchar_t s[128];
    swprintf(s, 128, L"Downloading game names: %zu / %zu", done, total);
    SetWindowTextW(g_app->hwnd_status_label, s);
}

void on_names_bulk_done(bool ok, size_t total) {
    g_bulk_failed = !ok;
    size_t named = 0;
    {
        std::lock_guard<std::mutex> lock(g_names_mutex);
        for (const auto& [k, n] : g_names) named += !n.empty();
    }
    wchar_t s[512];
    // Complete for the archive whose map listed the ids -- only while that archive is
    // still the bound one: another Gw2.dat opened meanwhile has its own list.
    if (ok && g_app->dat_loaded && names_stamp_applies(g_bulk_source_rev, castlemist::db::bound_archive())) {
        stamp_data_file("content_names", g_bulk_source_fp);
        request_data_status_refresh();
    }
    if (ok)
        swprintf(s, 512, L"Game names ready: %zu named (%zu looked up this run). Search the list by name.", named, total);
    else
        swprintf(s, 512, L"Game names stopped early (%ls); %zu named so far. Run it again to resume.",
                 utf8_to_wide(g_bulk_error).c_str(), named);
    SetWindowTextW(g_app->hwnd_status_label, s);
    castlemist::mft::redraw_visible_rows(g_app->hwnd_list);
}

// ---- content folders (detail/content_folders.h)

namespace {

// Last parts that say nothing alone although only one folder has them (a word several
// folders end in is found by counting them).
constexpr const wchar_t* kPlainWords[] = {L"Animation", L"Configuration", L"Material", L"Style"};

// What a search reads of a folder's name: "Gw2.Common.Skin.Armor" -> "skin.armor".
std::wstring folder_search_key(const std::wstring& full) {
    for (const std::wstring start : {L"Gw2.Common", L"Gw2.World", L"Gw2"}) {
        if (full == start) return {};
        if (full.starts_with(start + L'.')) return lower(full.substr(start.size() + 1));
    }
    return lower(full);
}

} // namespace

void ContentFolders::refresh(const std::string& archive, uint64_t now_ms, const Read& read) {
    if (tried_ && archive_ == archive && !(failed_ && now_ms - tried_ms_ >= kRetryMs)) return;
    tried_ = true;
    tried_ms_ = now_ms;
    archive_ = archive;
    folders_.clear();
    const std::optional<NamesByCode> names = read();
    failed_ = !names;
    if (!names) return;

    const auto last_dot = [](const std::wstring& s, size_t before = std::wstring::npos) { return s.rfind(L'.', before); };
    std::unordered_map<std::wstring, size_t> ends;  // last part -> how many folders end in it
    for (const auto& [code, name] : *names) {
        const std::wstring full = utf8_to_wide(name);
        ++ends[full.substr(last_dot(full) + 1)];  // npos + 1 == 0: a name without a dot
        folders_.emplace(code, Entry{{full, {}}, folder_search_key(full)});
    }
    for (auto& [code, e] : folders_) {
        const std::wstring& full = e.name.full;
        const size_t dot = last_dot(full);
        e.name.label = full.substr(dot + 1);
        const bool plain = ends[e.name.label] > 1 || std::find(std::begin(kPlainWords), std::end(kPlainWords),
                                                               e.name.label) != std::end(kPlainWords);
        if (plain && dot != std::wstring::npos && dot > 0) {
            const size_t above = last_dot(full, dot - 1);
            e.name.label = above == std::wstring::npos ? full : full.substr(above + 1);
        }
    }
}

const ContentFolders::Folder* ContentFolders::of_object(const std::string& code_name) const {
    const size_t dot = code_name.find('.');
    if (dot == std::string::npos) return nullptr;
    const auto it = folders_.find(code_name.substr(0, dot));
    return it == folders_.end() ? nullptr : &it->second.name;
}

const ContentFolders::Folder* ContentFolders::of(const std::vector<uint32_t>& file_ids, const CodeNames& code_names) const {
    for (uint32_t fid : file_ids)
        if (const auto it = code_names.find(fid); it != code_names.end())
            if (const Folder* f = of_object(it->second)) return f;
    return nullptr;
}

std::unordered_set<const ContentFolders::Folder*> ContentFolders::matching(const std::wstring& key) const {
    std::unordered_set<const Folder*> out;
    if (key.empty()) return out;
    for (const auto& [code, e] : folders_)
        if (e.key.find(key) != std::wstring::npos) out.insert(&e.name);
    return out;
}

namespace {

// How many small steps of a search go between two looks at the clock.
constexpr size_t kSteps = 512;

// rows_matching_name() in slices: what it is given must stay as it is until it ends.
Sliced match_rows(const std::vector<MftBaseIdData>& rows, const std::unordered_set<uint64_t>& objects,
                  const ContentFolders* folders, const CodeNames& code_names, const std::wstring& key,
                  const std::function<bool(uint32_t base_id)>& shows_folder, uint32_t last, std::vector<uint32_t>& out) {
    std::unordered_set<const ContentFolders::Folder*> found;
    if (folders) found = folders->matching(key);
    if (objects.empty() && found.empty()) co_return;
    size_t step = 0;

    // What each file means to this search, worked out once: the rows (some 800,000) then
    // only read an array, instead of asking two hash tables per file.
    if (last == 0)
        for (const MftBaseIdData& e : rows)
            for (uint32_t fid : e.file_id) last = std::max(last, fid);
    enum : uint8_t { kNothing, kOtherFolder, kFoundFolder, kFoundObject };
    std::vector<uint8_t> file(size_t{last} + 1, kNothing);
    if (!found.empty())
        for (const auto& [fid, code_name] : code_names) {
            if (++step % kSteps == 0) co_await Sliced::Pause{};
            if (fid <= last)
                if (const auto* folder = folders->of_object(code_name))
                    file[fid] = found.count(folder) ? kFoundFolder : kOtherFolder;
        }
    for (uint64_t k : objects) {
        if (++step % kSteps == 0) co_await Sliced::Pause{};
        for (uint32_t fid : cmap::resolve_all(static_cast<uint32_t>(k >> 32), static_cast<uint32_t>(k)))
            // Some 300 maps share the stand-in map file: it is called after none of them.
            if (fid <= last && fid != castlemist::format::kContentPlaceholderMapFile) file[fid] = kFoundObject;
    }

    for (const MftBaseIdData& e : rows) {
        if (++step % kSteps == 0) co_await Sliced::Pause{};
        uint8_t row = kNothing;  // the first of its files with a folder decides, as in the list
        for (uint32_t fid : e.file_id) {
            const uint8_t f = file[fid];
            if (f == kFoundObject) { row = f; break; }
            if (row == kNothing) row = f;
        }
        if (row == kFoundObject || (row == kFoundFolder && shows_folder(e.base_id))) out.push_back(e.base_id);
    }
}

} // namespace

std::vector<uint32_t> rows_matching_name(const std::vector<MftBaseIdData>& rows,
                                         const std::unordered_set<uint64_t>& objects, const ContentFolders* folders,
                                         const CodeNames& code_names, const std::wstring& key,
                                         const std::function<bool(uint32_t base_id)>& shows_folder, uint32_t last) {
    std::vector<uint32_t> out;
    match_rows(rows, objects, folders, code_names, key, shows_folder, last, out).finish();
    return out;
}

namespace {

// The folder names of the bound archive: those that ship with the program, checked against
// the archive's own table (format/content_names.h). Nullopt when Gw2.dat cannot be read now.
std::optional<ContentFolders::NamesByCode> read_folder_names(Gw2Dat& dat) {
    ContentFolders::NamesByCode none;
    const uint32_t base = get_by_base_id(dat, castlemist::cschema::CONTENT_ROOT_FILE_ID);
    if (base == 0 || base > dat.mft_data_list.size()) return none;
    const MftData& row = dat.mft_data_list[base - 1];
    std::vector<uint8_t> raw;
    try {
        raw = read_entry_bytes(dat.file_info.file_path, row);
    } catch (const std::exception&) {
        return std::nullopt;  // locked by the game or its launcher, perhaps: not for good
    }
    try {
        const auto meta = castlemist::cschema::parse_content_metadata(
            castlemist::cntc::decompress_cntc(raw, row.compression_flag != 0));
        if (meta && meta->namespaces) return castlemist::cschema::known_namespace_names_by_code(*meta->namespaces);
    } catch (const std::exception&) {
    }
    return none;  // a root file that does not decode names no folder, now or later
}

// The bound archive's folders, or null while its content map is not there. The checks take
// a lock and copy strings: once per search, and in the list only for a row with a code name.
ContentFolders g_folders;   // window's thread, or load_names_ahead()

const ContentFolders* bound_folders() {
    if (!g_app || content_map_building() || !content_map_current()) return nullptr;
    g_folders.refresh(castlemist::db::bound_archive(), GetTickCount64(), [] { return read_folder_names(g_app->data_gw2); });
    return &g_folders;
}

// The Name column's folder (mft::ContentFolderProvider).
const ContentFolders::Folder* content_folder_of(const std::vector<uint32_t>& file_ids) {
    if (content_map_building()) return nullptr;
    // Most rows stop here: no object with a code name uses them.
    if (std::all_of(file_ids.begin(), file_ids.end(), [](uint32_t f) { return cmap::name_for_fileid(f).empty(); }))
        return nullptr;
    const ContentFolders* folders = bound_folders();
    return folders ? folders->of(file_ids, cmap::file_code_names()) : nullptr;
}

} // namespace

std::vector<uint32_t> base_ids_matching_name(const std::wstring& key, size_t* named_total) {
    std::vector<uint32_t> out;
    find_names(key, out, named_total).finish();
    return out;
}

Sliced find_names(std::wstring key, std::vector<uint32_t>& out, size_t* named_total) {
    // The map files, by the name or codename of any map on them: these need no content map.
    read_map_names();
    for (uint32_t file : shell::map_files_matching(shell::map_names(), [&](const std::string& n) { return name_matches(n, key); }))
        if (const uint32_t base = get_by_base_id(g_app->data_gw2, file)) out.push_back(base);
    // The paged pictures, by what the content database says they are.
    shell::want_map_pictures();
    for (uint32_t file : shell::map_pictures_matching(*castlemist::format::loaded_map_pictures(), [&](const std::string& n) { return name_matches(n, key); }))
        if (const uint32_t base = get_by_base_id(g_app->data_gw2, file)) out.push_back(base);
    if (named_total) *named_total = 0;
    std::wstring ignored;
    name_for_files({}, false, ignored);  // loads the content map from its cache if needed
    if (!content_map_current()) co_return;  // R20 #9: only the bound archive's map

    // The (type, id)s whose cached name matches, then the files any of them use.
    std::unordered_set<uint64_t> hits;
    std::set<uint32_t> files;  // the rows of files with a name of their own: gadgets, creatures...
    const auto add_file = [&](uint32_t file) {
        if (const uint32_t base = get_by_base_id(g_app->data_gw2, file)) files.insert(base);
    };
    const NameKey match(key);
    size_t others = 0;   // the maps' names come by themselves: they do not say the rest was fetched
    for (size_t bucket = 0, buckets = 0;;) {
        {
            std::lock_guard<std::mutex> lock(g_names_mutex);
            load_names_locked();
            if (g_names.bucket_count() != buckets) {   // names came and moved the others: from the start
                buckets = g_names.bucket_count();
                bucket = others = 0;
            }
            for (const size_t end = std::min(buckets, bucket + kSteps); bucket < end; ++bucket)
                for (auto it = g_names.begin(bucket); it != g_names.end(bucket); ++it) {
                    const auto& [k, n] = *it;
                    others += (k >> 32) != kMapType;
                    if (!match(n)) continue;
                    if ((k >> 32) == kFileName) add_file(static_cast<uint32_t>(k));
                    else hits.insert(k);
                }
        }
        if (bucket == buckets) break;
        co_await Sliced::Pause{};
    }
    co_await Sliced::Pause{};
    cmap::text_names()->each([&](uint32_t type, uint32_t id, const std::string& n) {
        ++others;
        if (match(n)) hits.insert(content_name_key(type, id));
    });
    if (named_total) *named_total = others;
    co_await Sliced::Pause{};
    // "mesmer" finds what belongs to a mesmer; "dueling [mesmer]" what of that is called so.
    if (const ProfessionQuery q = profession_query(key); q.mask) {
        const NameKey rest(q.rest);
        cmap::professions()->each([&](uint32_t type, uint32_t id, uint16_t mask) {
            if ((mask & q.mask) != q.mask) return;
            if (q.rest.empty() || rest(content_name_copy(type, id).value_or(std::string())))
                hits.insert(content_name_key(type, id));
        });
        co_await Sliced::Pause{};
    }
    size_t step = 0;
    if (gadget_query(key)) {
        for (const cmap::ContentRef& r : cmap::objects()) {
            if (++step % kSteps == 0) co_await Sliced::Pause{};
            if (r.type == castlemist::cschema::kGadgetType) hits.insert(content_name_key(r.type, r.id));
        }
    }
    const auto text = cmap::text_names();
    for (const auto& f : text->file_names()) {
        if (++step % kSteps == 0) co_await Sliced::Pause{};
        if (f.file != castlemist::format::kContentPlaceholderMapFile && match(text->text(f))) add_file(f.file);
    }
    const auto shows_folder = [](uint32_t base_id) {
        std::wstring text;
        return castlemist::mft::row_name_of(g_app->hwnd_list, base_id, false, text) == castlemist::mft::RowNameTier::Folder;
    };
    const std::set<uint32_t> maps(out.begin(), out.end());
    const std::vector<MftFileIdData>& by_file = g_app->data_gw2.mft_file_id_data_list;  // sorted by file id
    std::vector<uint32_t> rows;
    co_await match_rows(g_app->data_gw2.mft_base_id_data_list, hits, bound_folders(), cmap::file_code_names(), key,
                        shows_folder, by_file.empty() ? 0 : by_file.back().file_id, rows);
    for (uint32_t base : rows) {
        if (!maps.count(base)) out.push_back(base);
        files.erase(base);
    }
    for (uint32_t base : files)
        if (!maps.count(base)) out.push_back(base);
}

std::vector<uint32_t> base_ids_with_names() {
    std::vector<uint32_t> out;
    list_names(out).finish();
    return out;
}

Sliced list_names(std::vector<uint32_t>& out) {
    if (!g_app || !g_app->dat_loaded) co_return;
    size_t step = 0;
    // By file: what name_for_files() and content_folder_of() look a row's files up in.
    std::wstring ignored;
    name_for_files({}, false, ignored);  // loads the content map from its cache if needed
    std::vector<uint32_t> files = shell::map_names().files();
    for (const auto& p : castlemist::format::loaded_map_pictures()->all()) files.push_back(p.file);
    if (!content_map_building() && content_map_current()) {
        for (const cmap::ContentRef& r : cmap::objects()) {
            if (++step % kSteps == 0) co_await Sliced::Pause{};
            if (cmap::named_kind(r.type)) {
                const std::vector<uint32_t>& used = cmap::resolve_all(r.type, r.id);
                files.insert(files.end(), used.begin(), used.end());
            }
        }
        for (const auto& [file, code_name] : cmap::file_code_names()) files.push_back(file);
        const auto text = cmap::text_names();
        for (const auto& f : text->file_names()) files.push_back(f.file);
        std::lock_guard<std::mutex> lock(g_names_mutex);
        for (const auto& [k, n] : g_names)
            if ((k >> 32) == kFileName) files.push_back(static_cast<uint32_t>(k));
    }
    co_await Sliced::Pause{};
    std::sort(files.begin(), files.end());
    files.erase(std::unique(files.begin(), files.end()), files.end());
    for (uint32_t file : files) {
        if (++step % kSteps == 0) co_await Sliced::Pause{};
        if (const uint32_t base = get_by_base_id(g_app->data_gw2, file)) out.push_back(base);
    }
    // By row: asset paths and guesses. (A map's codename is by file, above.)
    for (const auto& [base, path] : g_app->index_asset_paths) out.push_back(base);
    add_guessed_bases(out);
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}

const std::string* cached_content_name(uint32_t type, uint32_t id) {
    static const std::string none;
    const std::string* n = api_name(type, id);
    if (n && !n->empty()) return n;
    // The loaded map keeps its names until it is cleared, on this thread.
    if (const std::string& text = cmap::text_names()->name(type, id); !text.empty()) return &text;
    return n || (cmap::content_kind(type) && shell::names_online()) ? n : &none;
}

std::optional<std::string> content_name_copy(uint32_t type, uint32_t id) {
    std::optional<std::string> out;
    {
        std::lock_guard<std::mutex> lock(g_names_mutex);
        load_names_locked();
        // Copied under the lock: a fetch may replace the value meanwhile.
        if (const auto it = g_names.find(content_name_key(type, id)); it != g_names.end()) out = it->second;
    }
    if (out && !out->empty()) return out;
    const auto text = cmap::text_names();   // held: another thread may let go of the map
    if (const std::string& n = text->name(type, id); !n.empty()) return n;
    return out || (cmap::content_kind(type) && shell::names_online()) ? out : std::string();
}

std::vector<bool> content_names_cached(const std::vector<std::pair<uint32_t, uint32_t>>& keys) {
    std::vector<bool> out(keys.size(), false);
    std::lock_guard<std::mutex> lock(g_names_mutex);
    load_names_locked();
    for (size_t i = 0; i < keys.size(); ++i) out[i] = g_names.count(content_name_key(keys[i].first, keys[i].second)) != 0;
    return out;
}

bool real_name_peek(const std::vector<uint32_t>& file_ids) {
    for (uint32_t fid : file_ids)
        if (!shell::map_names().file_label(fid).empty()) return true;
    if (shell::map_stand_in(file_ids)) return false;
    const auto pictures = castlemist::format::loaded_map_pictures();
    if (std::any_of(file_ids.begin(), file_ids.end(), [&](uint32_t f) { return pictures->find(f) != nullptr; })) return true;
    if (content_map_building() || !content_map_current()) return false;
    const auto text = cmap::text_names();
    for (uint32_t fid : file_ids)
        if (!text->of_file(fid).empty()) return true;
    std::lock_guard<std::mutex> lock(g_names_mutex);
    for (uint32_t fid : file_ids)
        if (g_names.count(content_name_key(kFileName, fid))) return true;
    for (uint32_t fid : file_ids)
        for (const cmap::ContentRef& r : cmap::users_of(fid)) {
            if (!cmap::named_kind(r.type)) continue;
            if (!text->name(r.type, r.id).empty()) return true;
            if (cmap::minor_kind(r.type)) continue;
            if (!cmap::content_kind(r.type)) continue;
            auto it = g_names.find(content_name_key(r.type, r.id));
            if (it == g_names.end() && !(r.type == kMapType ? map_names_reading() : shell::names_online())) continue;
            if (it == g_names.end() || !it->second.empty()) return true;  // "..." or a name
        }
    return false;
}

bool shell::names_online() { return online_names(); }

void shell::set_names_online(bool on, bool save) {
    online_names() = on;
    if (save) write_ui_pref_dword(kOnlinePref, on ? 1 : 0);
    if (on) return;
    std::lock_guard<std::mutex> lock(g_names_mutex);
    g_wanted.clear();
}

void request_content_names(HWND notify, const std::vector<cmap::ContentRef>& refs) {
    // A map's name is in the archive: read there, never asked for online.
    if (std::any_of(refs.begin(), refs.end(), [](const cmap::ContentRef& r) { return r.type == kMapType; })) read_map_names();
    if (!shell::names_online()) return;
    std::lock_guard<std::mutex> lock(g_names_mutex);
    load_names_locked();
    if (GetTickCount64() < g_offline_until || g_bulk_running) return;  // a bulk run covers everything
    g_names_notify = notify;
    for (const cmap::ContentRef& r : refs) {
        const uint64_t k = content_name_key(r.type, r.id);
        if (r.type != kMapType && cmap::content_kind(r.type) && !g_names.count(k)) g_wanted.insert(k);
    }
    if (g_wanted.empty() || g_worker_running) return;
    g_worker_running = true;
    std::thread(names_worker).detach();
}

// ---- the main list's Name column

namespace {
std::optional<std::string> g_map_tried_for;   // the archive whose disk cache was tried last; as g_folders
}

bool name_for_files(const std::vector<uint32_t>& file_ids, bool fetch, std::wstring& out) {
    // A map file: the archive's own names, which need neither the content map nor the API.
    if (const std::string name = shell::map_row_name(shell::map_names(), file_ids); !name.empty()) {
        out = utf8_to_wide(name);
        return true;
    }
    if (shell::map_stand_in(file_ids)) return false;
    // A floor of the world map, a building's inside, a map's terrain paint.
    if (const std::string name = shell::map_picture_row_name(*castlemist::format::loaded_map_pictures(), file_ids); !name.empty()) {
        out = utf8_to_wide(name);
        return true;
    }
    // The map from its disk cache, tried once; a build in progress answers nothing yet.
    // Tried once per bound archive (R20 #9): a map or cache of another Gw2.dat names nothing.
    if (content_map_building()) return false;
    if (!content_map_current()) {
        const std::string bound = castlemist::db::bound_archive();
        if (g_map_tried_for == bound) return false;
        g_map_tried_for = bound;
        if (!content_map_usable()) return false;
    }

    for (uint32_t fid : file_ids)
        if (const std::string* n = api_name(kFileName, fid)) {
            out = utf8_to_wide(*n);
            return true;
        }

    // The users that can have a name, in users_of() order (by type, then id).
    std::vector<cmap::ContentRef> named;
    for (uint32_t fid : file_ids)
        for (const cmap::ContentRef& r : cmap::users_of(fid))
            if (cmap::named_kind(r.type) && !cmap::minor_kind(r.type)) named.push_back(r);

    if (fetch && std::any_of(named.begin(), named.end(), [](const cmap::ContentRef& r) { return r.type == kMapType; })) read_map_names();
    static const std::string none;
    const NameChoice c = choose_name(named, [](uint32_t type, uint32_t id) -> const std::string* {
        const std::string* n = api_name(type, id);
        return n || (type == kMapType ? map_names_reading() : shell::names_online()) ? n : &none;   // no name to come
    }, *cmap::text_names());
    // Also when the game's text gave a name: the API's can say more ("Trident of Force").
    if (fetch && !c.unknown.empty()) request_content_names(g_app->hwnd_main, c.unknown);
    if (!c.name.empty()) {
        // The role is the file's: a row can have more than one.
        std::string suffix;
        for (uint32_t fid : file_ids)
            if (suffix = profession_suffix(*cmap::professions(), c.of, c.name, fid); !suffix.empty()) break;
        out = utf8_to_wide(c.name + suffix);
        if (c.others) out += L"  (+" + std::to_wstring(c.others) + L")";
        return true;
    }
    // Gadgets, creatures, map markers and the like: when nothing better has a name.
    const auto text = cmap::text_names();
    for (uint32_t fid : file_ids)
        if (const auto minor = text->of_file(fid); !minor.empty()) {
            out = utf8_to_wide(text->text(minor.front()));
            if (const size_t n = minor_others(cmap::users_of(fid).size(), minor)) out += L"  (+" + std::to_wstring(n) + L")";
            return true;
        }
    if (c.unknown.empty()) return false;  // looked up, and none of them has a name
    out = L"\x2026";
    return true;
}

// ---- the info panel section

std::wstring content_links_text(uint32_t mft_index) {
    if (content_map_building())
        return L"\r\n--- Game content ---\r\nThe content map is being built; this fills in when it is done.\r\n";
    if (!content_map_usable())
        return L"\r\n--- Game content ---\r\nNo content map for this Gw2.dat yet: " +
               castlemist::ui::shell::menu_place_w("tools.chat-link") + L" > Resolve assets builds it once.\r\n";

    // The file's fileIds (one baseId can carry several); a cntc object selected
    // in the content browser shows that object instead.
    std::vector<cmap::ContentRef> objects;
    size_t total = 0;
    bool used = false;    // an object with a code name uses the file
    std::wstring folder;  // the one the Name column would show
    std::map<uint64_t, uint32_t> file_of;  // object -> the file it uses
    std::set<uint32_t> files_shown;
    const auto& objs = g_app->current_entry().content_objects;
    const int oi = g_app->content_obj_sel;
    if (g_app->current_entry().kind == PreviewKind::Content && oi >= 0 && oi < static_cast<int>(objs.size())) {
        objects.push_back({objs[oi].type, objs[oi].data_id});
        total = 1;
    } else {
        std::set<std::pair<uint32_t, uint32_t>> seen;
        const std::vector<uint32_t> file_ids = get_by_file_id(g_app->data_gw2, mft_index + 1);
        for (uint32_t fid : file_ids) {
            used |= !cmap::name_for_fileid(fid).empty();
            for (const cmap::ContentRef& r : cmap::users_of(fid))
                if (seen.insert({r.type, r.id}).second) {
                    objects.push_back(r);
                    file_of[content_name_key(r.type, r.id)] = fid;
                }
        }
        total = objects.size();
        if (const auto* f = content_folder_of(file_ids)) folder = f->full;
    }

    constexpr size_t kShown = 40;
    std::vector<LinkedObject> users;
    std::vector<cmap::ContentRef> want;
    for (size_t i = 0; i < objects.size() && i < kShown; ++i) {
        LinkedObject u{objects[i], cmap::granted_by(objects[i].type, objects[i].id)};
        want.push_back(u.ref);
        for (size_t g = 0; g < u.granted_by.size() && g < 8; ++g) want.push_back(u.granted_by[g]);
        users.push_back(std::move(u));
    }
    request_content_names(g_app->hwnd_main, want);
    std::string with_profession;
    const auto name = [&](uint32_t type, uint32_t id) -> const std::string* {
        static const std::string none;
        const std::string* n = cached_content_name(type, id);
        if (n && !n->empty()) {
            const auto file = file_of.find(content_name_key(type, id));
            with_profession = *n + profession_suffix(*cmap::professions(), {type, id}, *n, file == file_of.end() ? 0 : file->second);
            return &with_profession;   // read before the next is asked for
        }
        return n || type != kMapType || map_names_reading() ? n : &none;   // no name to come
    };
    std::wstring out = format_content_links(users, total, name, used, folder);
    // The minor names by file: many of their objects share an id, so the list above has not all.
    const auto text = cmap::text_names();
    size_t lines = 0;
    for (const auto& [object, fid] : file_of) files_shown.insert(fid);
    for (uint32_t fid : files_shown)
        for (const auto& f : text->of_file(fid)) {
            if (lines == 0) out += L"The game's own names for it:\r\n";
            if (++lines > kShown) break;
            out += L"  " + utf8_to_wide(cmap::named_kind(f.type)) + L": " + utf8_to_wide(text->text(f)) + L"\r\n";
        }
    return out;
}

namespace {

constexpr UINT_PTR kInfoRefreshTimer = 0x4952;  // 'IR'
bool g_info_refresh_pending = false;

void CALLBACK info_refresh_tick(HWND hwnd, UINT, UINT_PTR id, DWORD) {
    KillTimer(hwnd, id);
    g_info_refresh_pending = false;
    refresh_entry_info();
}

} // namespace

void request_entry_info_refresh() {
    if (!g_app || !g_app->hwnd_main) return;
    if (g_info_refresh_pending) return;  // the refresh already set reads the newest names
    if (SetTimer(g_app->hwnd_main, kInfoRefreshTimer, 200, info_refresh_tick)) g_info_refresh_pending = true;
    else refresh_entry_info();
}

void adopt_map_names(const castlemist::format::MapNames& names) {
    if (names.empty()) return;
    std::lock_guard<std::mutex> lock(g_names_mutex);
    load_names_locked();
    // "" is "looked up, it has none", as the API's answers are kept.
    for (const castlemist::format::MapName& m : names.maps()) {
        if (!m.name.empty()) g_names[content_name_key(kMapType, m.map_id)] = m.name;
        else g_names.try_emplace(content_name_key(kMapType, m.map_id));
    }
}

void warm_name_caches() {
    // What the list's first Name cell would load (UI2 audit F7): the content map from its
    // disk cache, tried once per bound archive, and the cached names.
    std::wstring ignored;
    name_for_files({}, false, ignored);
    content_names_cached({});
    // The Name column's content folders: set here, beside what else the column loads.
    castlemist::mft::set_content_folder_provider(g_app->hwnd_list, content_folder_of);
}

void load_names_ahead(Gw2Dat& dat, const std::string& revision) {
    content_names_cached({});
    g_map_tried_for = revision;
    if (!cmap::load(cmap_cache_path(), revision)) return;
    cmap::users_of(0);   // makes the lookup by file, which the first Name cell needs
    g_folders.refresh(revision, GetTickCount64(), [&] { return read_folder_names(dat); });
}

void refresh_entry_info() {
    if (!g_app || !g_app->has_loaded_entry) return;
    // Keep the reader's place: re-setting the text scrolls the edit to the top.
    const LRESULT first = SendMessageW(g_app->hwnd_info, EM_GETFIRSTVISIBLELINE, 0, 0);
    castlemist::info::show_entry_info(g_app->hwnd_info, g_app->data_gw2, g_app->current_mft_index,
                                      g_app->current_entry(),
                                      map_names_text_for(g_app->current_mft_index) +
                                          map_pictures_text_for(g_app->current_mft_index) +
                                          content_links_text(g_app->current_mft_index) +
                                          asset_path_text(g_app->current_mft_index) +
                                          name_guess_text(g_app->current_mft_index) + submesh_names_text() +
                                          asset_age_text(g_app->current_mft_index));
    SendMessageW(g_app->hwnd_info, EM_LINESCROLL, 0, first);
}

} // namespace castlemist::ui
