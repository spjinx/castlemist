/// @file
/// @brief Tools > Set up castlemist: step states, game-folder detection and output
///        paths, as pure functions (detail/setup_wizard.h). The window is
///        setup_wizard.cpp.

#include "detail/setup_wizard.h"

#include <algorithm>
#include <cctype>
#include <cwctype>

namespace castlemist::ui::setup {
namespace {

namespace fs = std::filesystem;
using castlemist::db::Freshness;

std::wstring lower(std::wstring s) {
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

std::wstring trim(const std::wstring& s) {
    const size_t a = s.find_first_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return {};
    const size_t b = s.find_last_not_of(L" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool ends_with_ci(const std::wstring& s, const std::wstring& tail) {
    return s.size() >= tail.size() && lower(s.substr(s.size() - tail.size())) == lower(tail);
}

// "C:\GW2\" and "c:\gw2" are one folder.
std::wstring folder_key(const fs::path& p) {
    std::wstring s = lower(p.lexically_normal().wstring());
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return s;
}

std::wstring describe_folder(const GameFolder& g) {
    std::wstring s = g.folder.wstring() + L": Gw2.dat " + (g.has_dat ? L"found" : L"MISSING") + L", Gw2-64.exe " +
                     (g.has_exe ? L"found." : L"MISSING (step 2 reads it).");
    return s;
}

std::wstring percent(std::size_t done, std::size_t total) {
    if (total == 0) return {};
    return std::to_wstring(static_cast<int>(100.0 * static_cast<double>(done) / static_cast<double>(total))) + L"%";
}

bool present(const std::optional<Freshness>& f) {
    return f && (*f == Freshness::Ok || *f == Freshness::Unknown);
}

// A row Data status has not given: still checking, or -- when its last check of this
// archive failed -- Failed with the reason, and the button checks again.
StepView unchecked(const Inputs& in, const std::wstring& action, const std::wstring& notes) {
    StepView v;
    if (in.status_error.empty()) {
        v.state = State::Checking;
        v.detail = L"Checking..." + notes;
        v.action = action;
        return v;
    }
    v.state = State::Failed;
    v.detail = L"Data status could not check this: " + in.status_error + notes;
    v.action = L"Check again";
    v.can_run = v.recheck = true;
    return v;
}

StepView game_step(const Inputs& in) {
    StepView v;
    const std::wstring where = in.game ? describe_folder(*in.game) : std::wstring();
    const bool can_open = in.game && in.game->has_dat;
    if (in.dat_loading) {
        v.state = State::Running;
        v.detail = L"Opening Gw2.dat (reading its file table)...";
        v.action = L"Opening...";
        return v;
    }
    if (in.dat_retiring) {
        // Its result is dropped; a new open waits for it to end.
        v.state = State::Running;
        v.detail = L"A Gw2.dat read started before this window was last closed is still finishing.";
        return v;
    }
    if (!in.dat_open_path.empty()) {
        if (in.dat_row == Freshness::Stale) {
            v.state = State::Stale;
            v.detail = L"The game patched Gw2.dat since it was opened: reopen it. " + where;
            v.action = L"Reopen Gw2.dat";
            v.can_run = true;
            return v;
        }
        // A folder picked since (Browse...) whose Gw2.dat is not the open one: the later
        // steps read that folder (its Gw2-64.exe) and the open archive, so they must be
        // one install. Opening the picked folder's Gw2.dat is this step's work.
        if (can_open && !same_install(in.game->folder, in.dat_open_path)) {
            v.state = State::Missing;
            v.detail = L"Open now: " + in.dat_open_path + L", which is not in the folder picked. " + where;
            v.action = L"Open this folder's Gw2.dat";
            v.can_run = true;
            return v;
        }
        v.state = State::Done;
        v.detail = L"Open: " + in.dat_open_path + L"." + (where.empty() ? L"" : L" " + where);
        return v;
    }
    v.action = L"Open Gw2.dat";
    v.can_run = can_open;
    if (!in.dat_error.empty()) {
        v.state = State::Failed;
        v.detail = in.dat_error + (where.empty() ? L"" : L" " + where);
        v.action = L"Try again";
        return v;
    }
    v.state = State::Missing;
    if (!in.game)
        v.detail = L"No Guild Wars 2 folder found. Click Browse... and pick the folder that holds Gw2.dat and "
                   L"Gw2-64.exe.";
    else
        v.detail = where;
    v.not_open = can_open;
    return v;
}

StepView template_step(const Inputs& in) {
    StepView v;
    const bool has_exe = in.game && in.game->has_exe;
    if (in.template_running) {
        v.state = State::Running;
        v.detail = L"Reading the struct layout out of Gw2-64.exe...";
        v.action = L"Cancel";
        v.can_run = v.cancellable = true;
        v.progress = static_cast<int>(std::clamp(in.template_progress, 0.0f, 1.0f) * 1000.0f);
        return v;
    }
    if (in.template_retiring) {
        // Cancelled when its window closed; a new run waits for it to stop.
        v.state = State::Running;
        v.detail = L"A template run from before this window was last closed is still stopping.";
        return v;
    }
    if (present(in.template_row)) {
        v.state = State::Done;
        v.detail = in.template_detail.empty() ? L"Loaded." : in.template_detail;
        return v;
    }
    v.can_run = has_exe;
    const std::wstring needs = has_exe ? L"" : L" Needs Gw2-64.exe: pick the game folder in step 1.";
    if (!in.template_error.empty()) {
        v.state = State::Failed;
        v.detail = in.template_error +
                   L" Or, if you have a template file, click Load JSON... to use it." + needs;
        v.action = L"Try again";
        return v;
    }
    if (!in.template_row) {
        StepView u = unchecked(in, L"Generate from Gw2-64.exe", needs);
        if (!u.recheck) u.can_run = has_exe;
        return u;
    }
    if (*in.template_row == Freshness::Stale) {
        v.state = State::Stale;
        v.detail = in.template_detail + needs;
        v.action = L"Regenerate from Gw2-64.exe";
        return v;
    }
    v.state = State::Missing;
    v.detail = L"Not found: models, materials and maps cannot be read without it. Generated from your installed "
               L"Gw2-64.exe in a minute or so." + needs;
    v.action = L"Generate from Gw2-64.exe";
    return v;
}

StepView index_step(const Inputs& in) {
    StepView v;
    const bool dat_ready = !in.dat_open_path.empty() && in.dat_row != Freshness::Stale;
    if (in.index_running && in.index_finishing) {
        // Past the point a cancel is read: publishing or opening the new index.
        v.state = State::Running;
        v.detail = L"Finishing: the build is done and its index is being put in place.";
        return v;
    }
    if (in.index_running) {
        v.state = State::Running;
        v.detail = in.index_total ? L"Building: " + std::to_wstring(in.index_done) + L" / " +
                                        std::to_wstring(in.index_total) + L" entries (" +
                                        percent(in.index_done, in.index_total) +
                                        L"). Cancel keeps what is done; building again resumes."
                                  : L"Building: starting...";
        v.action = L"Cancel";
        v.can_run = v.cancellable = true;
        if (in.index_total)
            v.progress = static_cast<int>(1000.0 * static_cast<double>(std::min(in.index_done, in.index_total)) /
                                          static_cast<double>(in.index_total));
        return v;
    }
    if (in.index_row == Freshness::Ok) {
        v.state = State::Done;
        v.detail = in.index_detail.empty() ? L"Open and current." : in.index_detail;
        return v;
    }
    std::wstring notes;
    if (!dat_ready) notes += L" Open Gw2.dat first (step 1).";
    if (!present(in.template_row))
        notes += L" Without a struct template (step 2) it has no chunk variants or name-guess clues.";
    v.can_run = dat_ready;
    if (!in.index_error.empty()) {
        v.state = State::Failed;
        v.detail = in.index_error + L" Build it again: it reads only what it has not read yet." + notes;
        v.action = L"Build again";
        return v;
    }
    if (!in.index_row) {
        StepView u = unchecked(in, L"Build index", {});
        if (!u.recheck) u.can_run = dat_ready;
        return u;
    }
    if (*in.index_row == Freshness::Missing) {
        v.state = State::Missing;
        if (!in.index_unopened.empty()) {
            v.detail = L"Found " + in.index_unopened + L", not open yet." + notes;
            v.action = L"Open index";
            // After step 1: with no dat open, opening an index reads its Gw2.dat's file
            // table on the UI thread (finish_open_index).
            v.can_run = dat_ready;
            return v;
        }
        v.detail = L"None open: no type filters, real sizes or content map. Building reads every entry once "
                   L"(a while; it can be cancelled and resumed)." + notes;
        v.action = L"Build index";
        return v;
    }
    // Stale, or Unknown: an index that is not stamped complete is not trusted (N10).
    v.state = State::Stale;
    v.detail = in.index_detail + notes;
    v.action = L"Rebuild index";
    return v;
}

StepView extras_step(const Inputs& in) {
    StepView v;
    if (in.cmap_running || in.names_running) {
        v.state = State::Running;
        v.detail = in.cmap_running ? L"Building the content map from the dat..."
                                   : L"Downloading game names from api.guildwars2.com...";
        return v;
    }
    const bool cmap_ok = in.cmap_row == Freshness::Ok;
    if (cmap_ok && in.names_row == Freshness::Ok) {
        v.state = State::Done;
        v.detail = L"Content map and game names are current.";
        return v;
    }
    const bool ready = !in.dat_open_path.empty() && in.index_row == Freshness::Ok;
    v.can_run = ready;
    const std::wstring needs = ready ? L"" : L" Needs Gw2.dat and a current index (steps 1 and 3).";
    // Names only fill the Name column (and fill in while browsing); no export reads
    // them. With the map current, missing names are not a failure (user report, v0.5.2).
    const std::wstring names_optional = L" Names are optional. They fill in while you browse. Exports don't need them.";
    if (!in.extras_error.empty() && cmap_ok) {
        v.state = State::Optional;
        v.detail = in.extras_error + names_optional + needs;
        v.action = L"Download names";
        return v;
    }
    if (!in.extras_error.empty()) {
        v.state = State::Failed;
        v.detail = in.extras_error + L" Run it again to resume." + needs;
        v.action = L"Try again";
        return v;
    }
    if (!in.cmap_row) {
        StepView u = unchecked(in, L"Build map, download names", {});
        if (!u.recheck) u.can_run = ready;
        return u;
    }
    if (*in.cmap_row == Freshness::Stale) {
        v.state = State::Stale;
        v.detail = L"The content map predates the last game patch. Rebuilds it, then downloads names." + needs;
        v.action = L"Rebuild map and names";
        return v;
    }
    if (*in.cmap_row == Freshness::Unknown) {
        // On disk but never stamped for a Gw2.dat (plan_extras).
        v.state = State::Stale;
        v.detail = L"A content map is on disk, but nothing records which Gw2.dat it is from. Checks that it is this "
                   L"one's (rebuilds it if not), then downloads names." + needs;
        v.action = L"Check map, download names";
        return v;
    }
    if (cmap_ok) {
        v.state = State::Optional;
        v.detail = (in.names_row == Freshness::Stale ? L"Content map is ready. Game names are from before the last patch."
                                                     : L"Content map is ready. Some game names are not downloaded.") +
                   names_optional + needs;
        v.action = L"Download names";
        return v;
    }
    v.state = State::Missing;
    v.detail = L"Content map not built (Character Ripper, chat links, names). Builds it from the dat, then "
               L"downloads game names from api.guildwars2.com (online)." + needs;
    v.action = L"Build map, download names";
    return v;
}

} // namespace

GameFolder check_game_folder(const fs::path& folder, const Exists& exists) {
    GameFolder g;
    g.folder = folder;
    if (folder.empty()) return g;
    g.has_dat = exists(folder / L"Gw2.dat");
    g.has_exe = exists(folder / L"Gw2-64.exe");
    for (const fs::path& b : {folder / L"bink2w64.dll", folder / L"bin64" / L"bink2w64.dll"}) {
        if (exists(b)) {
            g.bink = b;
            break;
        }
    }
    return g;
}

bool same_install(const fs::path& game_folder, const fs::path& dat) {
    if (game_folder.empty() || dat.empty()) return false;
    return folder_key(game_folder) == folder_key(dat.parent_path());
}

fs::path folder_from_registry_value(const std::wstring& value) {
    std::wstring s = trim(value);
    if (s.empty()) return {};
    if (s.front() == L'"') {
        const size_t close = s.find(L'"', 1);
        s = s.substr(1, close == std::wstring::npos ? std::wstring::npos : close - 1);
    } else {
        // Arguments after the exe ("...\Gw2-64.exe -uninstall"), or an icon index
        // ("...\Gw2-64.exe,0"): only an ".exe" that ends the path counts, not one inside
        // a folder name ("D:\x.exe tools\Guild Wars 2").
        const std::wstring l = lower(s);
        for (size_t at = l.find(L".exe"); at != std::wstring::npos; at = l.find(L".exe", at + 1)) {
            const size_t end = at + 4;
            if (end == l.size() || l[end] == L',') {
                s.resize(end);
                break;
            }
            if (l[end] == L' ' || l[end] == L'\t') {
                // " -uninstall" or " /S" is an argument, as is a last word with no path
                // in it; " tools\Guild Wars 2" goes on into a folder.
                const size_t arg = l.find_first_not_of(L" \t", end);
                if (arg == std::wstring::npos || l[arg] == L'-' || l[arg] == L'/' ||
                    l.find_first_of(L"\\/", arg) == std::wstring::npos) {
                    s.resize(end);
                    break;
                }
            }
        }
    }
    s = trim(s);
    if (s.empty()) return {};
    fs::path p(s);
    if (ends_with_ci(s, L".exe")) return p.parent_path();
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    return fs::path(s);
}

namespace {

// A minimal VDF (Valve KeyValues) reader: "quoted" or bare tokens, { } objects,
// // comments. Enough for libraryfolders.vdf; anything malformed ends the parse
// with what was read so far.
struct VdfReader {
    const std::string& s;
    size_t i = 0;

    enum class Tok { End, Open, Close, Text };

    void skip_space() {
        for (;;) {
            while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            if (i + 1 < s.size() && s[i] == '/' && s[i + 1] == '/') {
                while (i < s.size() && s[i] != '\n') ++i;
                continue;
            }
            return;
        }
    }

    Tok next(std::string& text) {
        skip_space();
        if (i >= s.size()) return Tok::End;
        if (s[i] == '{') { ++i; return Tok::Open; }
        if (s[i] == '}') { ++i; return Tok::Close; }
        text.clear();
        if (s[i] == '"') {
            for (++i; i < s.size() && s[i] != '"'; ++i) {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    const char e = s[i + 1];
                    if (e == '\\' || e == '"') { text += e; ++i; continue; }
                    if (e == 'n') { text += '\n'; ++i; continue; }
                    if (e == 't') { text += '\t'; ++i; continue; }
                }
                text += s[i];  // any other backslash is kept as written
            }
            if (i >= s.size()) return Tok::End;  // unterminated
            ++i;
            return Tok::Text;
        }
        while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i])) && s[i] != '{' && s[i] != '}' &&
               s[i] != '"')
            text += s[i++];
        return Tok::Text;
    }

    // Skips the rest of an object whose { was read. False when the input ends first.
    bool skip_object() {
        std::string t;
        for (int depth = 1; depth > 0;) {
            switch (next(t)) {
            case Tok::End: return false;
            case Tok::Open: ++depth; break;
            case Tok::Close: --depth; break;
            case Tok::Text: break;
            }
        }
        return true;
    }
};

bool iequals(const std::string& a, const char* b) {
    size_t n = 0;
    for (; b[n]; ++n)
        if (n >= a.size() || std::tolower(static_cast<unsigned char>(a[n])) != std::tolower(static_cast<unsigned char>(b[n])))
            return false;
    return n == a.size();
}

bool all_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

// Strict UTF-8 (no overlongs, surrogates or code points past U+10FFFF).
bool valid_utf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n = 0;
        uint32_t cp = 0;
        if (c < 0x80) { ++i; continue; }
        if (c >= 0xC2 && c <= 0xDF) { n = 1; cp = c & 0x1F; }
        else if (c >= 0xE0 && c <= 0xEF) { n = 2; cp = c & 0x0F; }
        else if (c >= 0xF0 && c <= 0xF4) { n = 3; cp = c & 0x07; }
        else return false;
        for (size_t k = 1; k <= n; ++k) {
            if (i + k >= s.size()) return false;
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3F);
        }
        if ((n == 2 && cp < 0x800) || (n == 3 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n + 1;
    }
    return true;
}

void add_library(std::vector<fs::path>& out, const std::string& path) {
    if (path.empty() || !valid_utf8(path)) return;
    try {
        out.push_back(fs::path(std::u8string(path.begin(), path.end())));  // VDF is UTF-8
    } catch (...) {
        // Not a path this system can hold: skip it, keep the rest.
    }
}

} // namespace

std::vector<fs::path> steam_library_folders(const std::string& vdf) {
    std::vector<fs::path> out;
    VdfReader r{vdf};
    std::string key, value;
    using Tok = VdfReader::Tok;
    // Top level: "libraryfolders" { ... }; any other top-level object is skipped.
    for (;;) {
        if (r.next(key) != Tok::Text) return out;
        if (r.next(value) != Tok::Open) continue;  // a bare top-level pair: ignore
        if (!iequals(key, "libraryfolders")) {
            if (!r.skip_object()) return out;
            continue;
        }
        // Its entries: "0" { "path" "..." ... } (current) or "1" "D:\\Lib" (older Steam).
        for (;;) {
            const Tok k = r.next(key);
            if (k == Tok::End) return out;
            if (k == Tok::Close) break;
            if (k == Tok::Open) {  // a value with no key: skip it
                if (!r.skip_object()) return out;
                continue;
            }
            const Tok v = r.next(value);
            if (v == Tok::End) return out;
            if (v == Tok::Close) break;
            if (v == Tok::Text) {
                if (all_digits(key)) add_library(out, value);
                continue;
            }
            // An entry object: its own "path"; nested objects ("apps") are skipped.
            std::string path;
            for (;;) {
                std::string ek, ev;
                const Tok a = r.next(ek);
                if (a == Tok::End) {
                    add_library(out, path);
                    return out;
                }
                if (a == Tok::Close) break;
                if (a == Tok::Open) {
                    if (!r.skip_object()) return out;
                    continue;
                }
                const Tok b = r.next(ev);
                if (b == Tok::End) {
                    add_library(out, path);
                    return out;
                }
                if (b == Tok::Close) break;
                if (b == Tok::Open) {
                    if (!r.skip_object()) return out;
                    continue;
                }
                if (iequals(ek, "path") && path.empty()) path = ev;
            }
            add_library(out, path);
        }
    }
}

std::vector<fs::path> game_folder_candidates(const FolderHints& h) {
    std::vector<fs::path> raw;
    if (!h.open_dat.empty()) raw.push_back(h.open_dat.parent_path());
    raw.push_back(h.remembered);
    for (const std::wstring& r : h.registry) raw.push_back(folder_from_registry_value(r));
    for (const fs::path& lib : h.steam_libraries)
        if (!lib.empty()) raw.push_back(lib / L"steamapps" / L"common" / L"Guild Wars 2");
    for (const fs::path& pf : h.program_files)
        if (!pf.empty()) raw.push_back(pf / L"Guild Wars 2");

    std::vector<fs::path> out;
    std::vector<std::wstring> seen;
    for (const fs::path& p : raw) {
        if (p.empty()) continue;
        const std::wstring k = folder_key(p);
        if (std::find(seen.begin(), seen.end(), k) != seen.end()) continue;
        seen.push_back(k);
        out.push_back(p.lexically_normal());
    }
    return out;
}

std::optional<GameFolder> detect_game_folder(const std::vector<fs::path>& candidates, const Exists& exists) {
    std::optional<GameFolder> dat_only;
    for (const fs::path& c : candidates) {
        GameFolder g = check_game_folder(c, exists);
        if (g.valid()) return g;
        if (g.has_dat && !dat_only) dat_only = g;
    }
    return dat_only;
}

fs::path choose_output(const fs::path& in_use, const std::vector<fs::path>& candidates, const Exists& exists) {
    if (!in_use.empty()) return in_use;
    if (candidates.empty()) return {};
    for (const fs::path& c : candidates)
        if (exists(c)) return c.lexically_normal();
    for (const fs::path& c : candidates) {
        const fs::path n = c.lexically_normal();
        for (fs::path dir = n.parent_path(); !dir.empty() && dir != dir.parent_path(); dir = dir.parent_path()) {
            if (lower(dir.filename().wstring()) == L"dumps") {
                if (exists(dir)) return n;
                break;
            }
        }
    }
    return candidates.front().lexically_normal();
}

const wchar_t* state_label(State s) {
    switch (s) {
    case State::Checking: return L"Checking...";
    case State::Done: return L"Done";
    case State::Missing: return L"Missing";
    case State::Stale: return L"Stale";
    case State::Optional: return L"Optional";
    case State::Running: return L"Running...";
    case State::Failed: return L"Failed";
    }
    return L"";
}

const wchar_t* state_label(const StepView& v) { return v.not_open ? L"Not open yet" : state_label(v.state); }

std::array<StepView, kStepCount> evaluate(const Inputs& in) {
    return {game_step(in), template_step(in), index_step(in), extras_step(in)};
}

AutoNext next_auto_step(const std::array<StepView, kStepCount>& views, const std::array<bool, kStepCount>& tried,
                        bool settling) {
    if (settling) return {AutoKind::Wait, Step::Game};
    for (int i = 0; i < kStepCount; ++i) {
        const Step step = static_cast<Step>(i);
        const StepView& v = views[static_cast<size_t>(i)];
        switch (v.state) {
        case State::Done: continue;
        case State::Checking:
        case State::Running: return {AutoKind::Wait, step};
        case State::Failed: return {AutoKind::Stopped, step};
        case State::Optional:
            // Tried once if it can run; never stops the run.
            if (tried[static_cast<size_t>(i)] || !v.can_run) continue;
            return {AutoKind::Run, step};
        case State::Missing:
        case State::Stale:
            if (tried[static_cast<size_t>(i)] || !v.can_run) return {AutoKind::Stopped, step};
            return {AutoKind::Run, step};
        }
    }
    return {AutoKind::Finished, Step::Extras};
}

IndexOwner index_owner(bool exists, const std::string& meta_dat_path, const fs::path& open_dat) {
    if (!exists) return IndexOwner::None;
    if (meta_dat_path.empty() || open_dat.empty() || !valid_utf8(meta_dat_path)) return IndexOwner::Unidentified;
    fs::path built;
    try {
        built = fs::path(std::u8string(meta_dat_path.begin(), meta_dat_path.end()));
    } catch (...) {
        return IndexOwner::Unidentified;
    }
    // The whole path: every install's archive is called Gw2.dat.
    return folder_key(built) == folder_key(open_dat) ? IndexOwner::ThisArchive : IndexOwner::OtherArchive;
}

ExtrasAction plan_extras(const std::optional<Freshness>& cmap_row, bool map_verified) {
    if (cmap_row == Freshness::Stale) return ExtrasAction::RebuildMap;
    if (cmap_row == Freshness::Unknown) return map_verified ? ExtrasAction::StampMap : ExtrasAction::RebuildMap;
    return ExtrasAction::Download;
}

bool load_generated_template(std::uint64_t started, std::uint64_t now, const fs::path& exe_folder,
                             const fs::path& open_dat) {
    return started == now || same_install(exe_folder, open_dat);
}

StopPlan plan_stop(const RunJobs& started, const Inputs& in) {
    StopPlan p;
    std::vector<std::wstring> stopping, going_on;
    if (in.template_running) {
        if (started.template_gen) {
            p.cancel_template = true;
            stopping.push_back(L"the struct template generation");
        } else {
            going_on.push_back(L"the struct template generation");
        }
    }
    if (in.index_running) {
        if (started.index_build && !in.index_finishing) {
            p.cancel_index = true;
            stopping.push_back(L"the index build (it keeps what it has read)");
        } else if (started.index_build) {
            going_on.push_back(L"the index build, which is already finishing");
        } else {
            going_on.push_back(L"the index build started from the File menu");
        }
    }
    if (in.dat_loading) going_on.push_back(L"reading Gw2.dat (it opens when done)");
    if (in.cmap_running) going_on.push_back(L"the content map build");
    if (in.names_running) going_on.push_back(L"the game names download");
    auto join = [](const std::vector<std::wstring>& v) {
        std::wstring s;
        for (size_t i = 0; i < v.size(); ++i) s += (i == 0 ? L"" : i + 1 == v.size() ? L" and " : L", ") + v[i];
        return s;
    };
    p.note = L"Stopped.";
    if (!stopping.empty()) p.note += L" Cancelling " + join(stopping) + L".";
    if (!going_on.empty()) p.note += L" Still running in the background: " + join(going_on) + L".";
    return p;
}

bool post_is_current(std::uint64_t job, std::uint64_t current, bool open) { return open && job == current; }

bool should_offer_at_startup(bool dismissed, bool dat_open, bool index_open, bool template_loaded) {
    return !dismissed && !dat_open && !index_open && !template_loaded;
}

} // namespace castlemist::ui::setup
