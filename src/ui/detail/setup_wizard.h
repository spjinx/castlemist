/// @file
/// @brief Tools > Set up castlemist: the decisions behind the window, kept free of
///        Win32 so they can be tested (tests/test_ui_setup_wizard.cpp).
///
/// The window (setup_wizard.cpp) gathers what it can see -- the open dat, the Data
/// status rows, which workers run -- into Inputs on the UI thread, and draws what
/// evaluate() makes of it. Finding the game folder and choosing where a generated
/// file goes are plain functions over an "exists" predicate for the same reason.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/db/data_status.h"

namespace castlemist::ui::setup {

/// Whether a path exists on disk (a file or a folder). The window passes the real
/// check; the tests a set of made-up paths.
using Exists = std::function<bool(const std::filesystem::path&)>;

// ---- step 1: the game folder

/// What a folder holds of a Guild Wars 2 install.
struct GameFolder {
    std::filesystem::path folder;
    bool has_dat = false;              ///< Gw2.dat
    bool has_exe = false;              ///< Gw2-64.exe (the struct template is read from it)
    std::filesystem::path bink;        ///< bink2w64.dll in the folder or its bin64\, empty when none
    bool valid() const { return has_dat && has_exe; }
    std::filesystem::path dat() const { return folder / L"Gw2.dat"; }
    std::filesystem::path exe() const { return folder / L"Gw2-64.exe"; }
};

GameFolder check_game_folder(const std::filesystem::path& folder, const Exists& exists);

/// Whether @p game_folder is the folder @p dat (a Gw2.dat path) is in, ignoring case and
/// trailing slashes. False when either is empty.
bool same_install(const std::filesystem::path& game_folder, const std::filesystem::path& dat);

/// The folder a registry value names: the client's path (HKLM\SOFTWARE\ArenaNet\Guild
/// Wars 2 "Path"), an uninstall entry's DisplayIcon ("...\Gw2-64.exe,0") or
/// UninstallString ("\"...\Gw2-64.exe\" -uninstall"), or a folder (InstallLocation).
/// Only an executable's own ".exe" ends the path (at the end, or before ",index" or
/// " arguments"): a folder named "x.exe tools" is kept whole. Empty when it names
/// nothing usable.
std::filesystem::path folder_from_registry_value(const std::wstring& value);

/// The library folders in Steam's steamapps\libraryfolders.vdf, in file order: each
/// entry of its top-level "libraryfolders" object, either an object with a "path"
/// (current Steam) or a numbered string (older Steam). VDF nesting and // comments are
/// honoured, so "path" keys elsewhere do not count; \\ and \" are undone, other
/// escapes kept. A path that is not valid UTF-8 is skipped. Never throws.
std::vector<std::filesystem::path> steam_library_folders(const std::string& vdf);

/// Where to look for the game, gathered by the window.
struct FolderHints {
    std::filesystem::path open_dat;      ///< the Gw2.dat open now (its folder is tried first)
    std::filesystem::path remembered;    ///< the folder an earlier setup used
    std::vector<std::wstring> registry;  ///< values as folder_from_registry_value reads them
    std::vector<std::filesystem::path> steam_libraries;  ///< Steam's own folder first
    std::vector<std::filesystem::path> program_files;    ///< %ProgramFiles%, %ProgramFiles(x86)%
};

/// Every folder worth checking, best first, without empties or (case-insensitive)
/// repeats: the open dat's folder, the remembered one, the registry's, each Steam
/// library's steamapps\common\Guild Wars 2, then <Program Files>\Guild Wars 2.
std::vector<std::filesystem::path> game_folder_candidates(const FolderHints& h);

/// The first candidate with both Gw2.dat and Gw2-64.exe, else the first with Gw2.dat;
/// nullopt when no candidate has a Gw2.dat.
std::optional<GameFolder> detect_game_folder(const std::vector<std::filesystem::path>& candidates,
                                             const Exists& exists);

// ---- where generated files go

/// Where a file the app auto-loads from @p candidates (exe-relative, in the order the
/// loader tries them) should be written so that the next start loads it:
///   - @p in_use, when the app already uses a file (a rebuild replaces it);
///   - else the first candidate that exists (the one the loader would pick anyway);
///   - else the first candidate inside an existing `dumps` folder;
///   - else the first candidate.
/// Empty only when there are no candidates.
std::filesystem::path choose_output(const std::filesystem::path& in_use,
                                    const std::vector<std::filesystem::path>& candidates, const Exists& exists);

// ---- step 3: whose index a file is

/// Whose index the file a build would write over is, from the "dat_path" its meta table
/// records (UTF-8; the archive it was built from) against the Gw2.dat open now.
enum class IndexOwner {
    None,          ///< no file there: nothing is replaced
    ThisArchive,   ///< built from the open Gw2.dat (the same path): a rebuild refreshes it
    OtherArchive,  ///< built from another Gw2.dat: replacing it needs the user's say-so
    Unidentified,  ///< no readable provenance: likewise
};
IndexOwner index_owner(bool exists, const std::string& meta_dat_path, const std::filesystem::path& open_dat);

// ---- the steps

enum class Step { Game = 0, Template, Index, Extras };
constexpr int kStepCount = 4;

enum class State {
    Checking,  ///< Data status has not answered yet
    Done,
    Missing,
    Stale,
    Optional,  ///< not done, but nothing needs it (step 4's game names): neutral, never blocks
    Running,
    Failed,
};

const wchar_t* state_label(State s);

/// What the window sees, snapshotted on the UI thread. A row is nullopt until the
/// first Data status check has answered.
struct Inputs {
    // step 1
    std::optional<GameFolder> game;  ///< the folder picked or detected; nullopt = none found
    std::optional<castlemist::db::Freshness> dat_row;
    std::wstring dat_open_path;      ///< empty when no Gw2.dat is open
    bool dat_loading = false;
    bool dat_retiring = false;       ///< a closed window's read still runs (its result is dropped)
    std::wstring dat_error;          ///< the last open's failure, until the next try

    // step 2
    std::optional<castlemist::db::Freshness> template_row;
    std::wstring template_detail;    ///< Data status's sentence about it
    bool template_running = false;
    bool template_retiring = false;  ///< a closed window's generator is still stopping
    float template_progress = 0.0f;  ///< [0, 1]
    std::wstring template_error;     ///< the last generation's failure, until the next try

    // step 3
    std::optional<castlemist::db::Freshness> index_row;
    std::wstring index_detail;
    std::wstring index_unopened;     ///< an index file on disk that is not open (empty: none)
    bool index_running = false;
    bool index_finishing = false;    ///< running, past cancelling: its end is being handled
    std::size_t index_done = 0, index_total = 0;
    std::wstring index_error;        ///< the last build's failure, until the next try

    // step 4 (optional)
    std::optional<castlemist::db::Freshness> cmap_row, names_row;
    bool cmap_running = false;
    bool names_running = false;
    std::wstring extras_error;       ///< the last run's failure, until the next try
    std::wstring bink_in_use;        ///< the Bink DLL the app was pointed at (empty: none)

    /// The last Data status check of the open archive failed (its reason): the rows it
    /// would have given are absent, and no later check is coming by itself.
    std::wstring status_error;
};

struct StepView {
    State state = State::Checking;
    std::wstring detail;     ///< what it found, or why it cannot run yet
    std::wstring action;     ///< the step button's label (empty: no button)
    bool can_run = false;    ///< the button is enabled
    bool cancellable = false;  ///< running, and the button cancels it
    bool recheck = false;    ///< the button asks Data status to check again (its last check failed)
    bool not_open = false;   ///< Missing, but the file is there: it only has to be opened
    int progress = -1;       ///< 0..1000 while running with a known fraction; -1 = none
};

/// The word for a step's state.
const wchar_t* state_label(const StepView& v);

std::array<StepView, kStepCount> evaluate(const Inputs& in);

/// What "Do everything" does next.
enum class AutoKind {
    Run,       ///< start `step`
    Wait,      ///< a step is running, or Data status has not caught up with the last one
    Finished,  ///< every step is done
    Stopped,   ///< `step` failed, cannot run, or did not finish after its one try
};
struct AutoNext {
    AutoKind kind = AutoKind::Wait;
    Step step = Step::Game;
};

/// Steps in order: Done ones are passed, the first Missing or Stale one runs if it can
/// and was not already tried in this run (@p tried), else the run stops there. An
/// Optional one runs once if it can and is passed otherwise. A
/// running or still-checking step, or @p settling (Data status has not re-checked
/// since a step ended), means wait.
AutoNext next_auto_step(const std::array<StepView, kStepCount>& views, const std::array<bool, kStepCount>& tried,
                        bool settling);

/// What step 4's button does first. A stale content map is rebuilt. One Data status
/// cannot vouch for (Unknown: on disk, never stamped) is stamped when @p map_verified --
/// it loaded for the open archive's revision -- and rebuilt otherwise. Then, or else,
/// the names download (which builds a missing map first).
enum class ExtrasAction { RebuildMap, StampMap, Download };
ExtrasAction plan_extras(const std::optional<castlemist::db::Freshness>& cmap_row, bool map_verified);

/// Whether a template generated from @p exe_folder's Gw2-64.exe is loaded when it is
/// done: yes while the archive open when it started is still open (@p started ==
/// @p now, archive generations), or when the open Gw2.dat is in that same folder.
bool load_generated_template(std::uint64_t started, std::uint64_t now, const std::filesystem::path& exe_folder,
                             const std::filesystem::path& open_dat);

/// Which jobs "Do everything" itself started in this run: Stop cancels only those.
struct RunJobs {
    bool template_gen = false;
    bool index_build = false;
};

/// What Stop does: cancel the run's own template generation and index build (the
/// build only while it can still be cancelled), and say what else carries on.
struct StopPlan {
    bool cancel_template = false;
    bool cancel_index = false;
    std::wstring note;
};
StopPlan plan_stop(const RunJobs& started, const Inputs& in);

/// Whether a worker's result or progress is for the window open now: posted by a job
/// of window generation @p job, while generation @p current is open (@p open).
bool post_is_current(std::uint64_t job, std::uint64_t current, bool open);

/// Whether to open the window by itself at startup: the user has not said no, and
/// nothing is set up yet -- no Gw2.dat open, no index open, no struct template loaded
/// (the loader's own verdict: a file it cannot read does not count).
bool should_offer_at_startup(bool dismissed, bool dat_open, bool index_open, bool template_loaded);

} // namespace castlemist::ui::setup
