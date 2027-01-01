/// @file
/// @brief Tools > Set up castlemist: finding the game folder, where generated files
///        go, each step's state and what "Do everything" runs next (detail/setup_wizard.h).

#include "test_framework.h"

#include "detail/app_state.h"  // names_stamp_applies
#include "detail/setup_wizard.h"

#include <algorithm>
#include <cwctype>
#include <memory>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::ui::setup;
using castlemist::db::Freshness;
namespace fs = std::filesystem;

namespace {

std::wstring key(const fs::path& p) {
    std::wstring s = p.lexically_normal().wstring();
    for (wchar_t& c : s) c = static_cast<wchar_t>(std::towlower(c));
    return s;
}

// A made-up disk: these paths (files or folders) exist, nothing else does.
Exists disk(std::vector<fs::path> paths) {
    auto set = std::make_shared<std::set<std::wstring>>();
    for (const fs::path& p : paths) set->insert(key(p));
    return [set](const fs::path& p) { return set->count(key(p)) != 0; };
}

const fs::path kGame = L"G:\\Games\\Guild Wars 2";

// Everything set up: each step Done.
Inputs all_done() {
    Inputs in;
    in.game = check_game_folder(kGame, disk({kGame / L"Gw2.dat", kGame / L"Gw2-64.exe"}));
    in.dat_row = Freshness::Ok;
    in.dat_open_path = (kGame / L"Gw2.dat").wstring();
    in.template_row = Freshness::Ok;
    in.index_row = Freshness::Ok;
    in.cmap_row = Freshness::Ok;
    in.names_row = Freshness::Ok;
    return in;
}

std::array<bool, kStepCount> none_tried() { return {false, false, false, false}; }

} // namespace

// ---- the game folder

CM_TEST(setup_wizard, game_folder_reports_what_it_holds) {
    GameFolder g = check_game_folder(kGame, disk({kGame / L"Gw2.dat", kGame / L"bin64" / L"bink2w64.dll"}));
    CHECK(g.has_dat);
    CHECK_FALSE(g.has_exe);
    CHECK_FALSE(g.valid());
    CHECK(key(g.bink) == key(kGame / L"bin64" / L"bink2w64.dll"));
    CHECK(key(g.exe()) == key(kGame / L"Gw2-64.exe"));
}

CM_TEST(setup_wizard, empty_folder_holds_nothing) {
    GameFolder g = check_game_folder({}, disk({L"Gw2.dat"}));
    CHECK_FALSE(g.has_dat);
    CHECK_FALSE(g.has_exe);
}

CM_TEST(setup_wizard, registry_values_name_the_client_folder) {
    // HKLM\SOFTWARE\ArenaNet\Guild Wars 2 "Path"
    CHECK(key(folder_from_registry_value(L"G:\\Games\\Guild Wars 2\\Gw2-64.exe")) == key(kGame));
    // Uninstall DisplayIcon and UninstallString
    CHECK(key(folder_from_registry_value(L"G:\\Games\\Guild Wars 2\\Gw2-64.exe,0")) == key(kGame));
    CHECK(key(folder_from_registry_value(L"\"G:\\Games\\Guild Wars 2\\Gw2-64.exe\" -uninstall")) == key(kGame));
    // InstallLocation: a folder, with or without its trailing backslash
    CHECK(key(folder_from_registry_value(L"  G:\\Games\\Guild Wars 2\\ ")) == key(kGame));
    CHECK(folder_from_registry_value(L"").empty());
    CHECK(folder_from_registry_value(L"\"\"").empty());
    // Unquoted, with arguments (review R27 L1).
    CHECK(key(folder_from_registry_value(L"G:\\Games\\Guild Wars 2\\Gw2-64.exe -uninstall")) == key(kGame));
    CHECK(key(folder_from_registry_value(L"G:\\Games\\Guild Wars 2\\Gw2-64.exe /S")) == key(kGame));
    // ".exe" inside a folder name is not where the path ends.
    CHECK(key(folder_from_registry_value(L"D:\\my.exe tools\\Guild Wars 2")) == key(L"D:\\my.exe tools\\Guild Wars 2"));
    CHECK(key(folder_from_registry_value(L"D:\\my.exe tools\\Guild Wars 2\\Gw2-64.exe,0")) ==
          key(L"D:\\my.exe tools\\Guild Wars 2"));
    CHECK(key(folder_from_registry_value(L"D:\\x.exe\\Guild Wars 2\\Gw2-64.exe")) == key(L"D:\\x.exe\\Guild Wars 2"));
}

CM_TEST(setup_wizard, steam_library_folders_come_from_their_path_keys) {
    const std::string vdf =
        "\"libraryfolders\"\n{\n"
        "\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n\t\t\"label\"\t\t\"\"\n"
        "\t\t\"apps\"\n\t\t{\n\t\t\t\"1284210\"\t\t\"123\"\n\t\t}\n\t}\n"
        "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\SteamLibrary\"\n\t}\n}\n";
    const std::vector<fs::path> libs = steam_library_folders(vdf);
    CHECK_EQ(libs.size(), size_t{2});
    if (libs.size() == 2) {
        CHECK(libs[0].wstring() == L"C:\\Program Files (x86)\\Steam");
        CHECK(libs[1].wstring() == L"D:\\SteamLibrary");
    }
    CHECK(steam_library_folders("").empty());
    CHECK(steam_library_folders("\"path\"\n\"not on the same line\"").empty());
}

CM_TEST(setup_wizard, steam_library_folders_read_the_vdf_structure) {
    // Review R27 L1. Older Steam: numbered strings beside other keys.
    const std::string legacy =
        "\"LibraryFolders\"\n{\n\t\"TimeNextStatsReport\"\t\"1700000000\"\n\t\"ContentStatsID\"\t\"-1\"\n"
        "\t\"1\"\t\t\"D:\\\\SteamLibrary\"\n\t\"2\"\t\"G:\\\\Games\\\\Steam\"\n}\n";
    std::vector<fs::path> libs = steam_library_folders(legacy);
    CHECK_EQ(libs.size(), size_t{2});
    if (libs.size() == 2) {
        CHECK(libs[0].wstring() == L"D:\\SteamLibrary");
        CHECK(libs[1].wstring() == L"G:\\Games\\Steam");
    }
    // Comments, a "path" key outside the library list and one nested in an entry's
    // sub-object do not count; the value may sit on the next line.
    const std::string nested =
        "// written by Steam\n\"other\" { \"path\" \"X:\\\\nope\" }\n"
        "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"apps\" { \"path\" \"Y:\\\\nope\" }\n"
        "\t\t\"path\"\n\t\t\"C:\\\\Steam\" // the library\n\t}\n}\n";
    libs = steam_library_folders(nested);
    CHECK_EQ(libs.size(), size_t{1});
    if (libs.size() == 1) CHECK(libs[0].wstring() == L"C:\\Steam");
    // Escapes: \\ and \" are undone, any other backslash is kept.
    libs = steam_library_folders("\"libraryfolders\" { \"0\" { \"path\" \"C:\\\\a\\\"b\\qc\" } }");
    CHECK_EQ(libs.size(), size_t{1});
    if (libs.size() == 1) CHECK(libs[0].wstring() == L"C:\\a\"b\\qc");
    // A path that is not UTF-8 is skipped, not thrown out of the UI thread, and the rest
    // still count; so is a truncated file.
    const std::string bad = "\"libraryfolders\" { \"0\" { \"path\" \"C:\\\\\xff\xfe\" } "
                            "\"1\" { \"path\" \"D:\\\\Good\" } \"2\" { \"path\" \"E:\\\\Cut";
    libs = steam_library_folders(bad);
    CHECK_EQ(libs.size(), size_t{1});
    if (libs.size() == 1) CHECK(libs[0].wstring() == L"D:\\Good");
}

CM_TEST(setup_wizard, candidates_are_ordered_and_deduplicated) {
    FolderHints h;
    h.open_dat = L"F:\\Copy\\Gw2.dat";
    h.remembered = L"g:\\games\\guild wars 2\\";
    h.registry = {L"G:\\Games\\Guild Wars 2\\Gw2-64.exe", L""};
    h.steam_libraries = {L"C:\\Steam", L"c:\\steam"};
    h.program_files = {L"C:\\Program Files"};
    const std::vector<fs::path> c = game_folder_candidates(h);
    CHECK_EQ(c.size(), size_t{4});
    if (c.size() == 4) {
        CHECK(key(c[0]) == key(L"F:\\Copy"));
        CHECK(key(c[1]) == key(L"g:\\games\\guild wars 2\\"));  // the registry's repeat is dropped
        CHECK(key(c[2]) == key(L"C:\\Steam\\steamapps\\common\\Guild Wars 2"));
        CHECK(key(c[3]) == key(L"C:\\Program Files\\Guild Wars 2"));
    }
}

CM_TEST(setup_wizard, detection_prefers_a_complete_install) {
    const fs::path a = L"C:\\A", b = L"C:\\B";
    // a has only the dat; b has both: b wins.
    auto found = detect_game_folder({a, b}, disk({a / L"Gw2.dat", b / L"Gw2.dat", b / L"Gw2-64.exe"}));
    CHECK(found.has_value());
    if (found) CHECK(key(found->folder) == key(b));
    // Only a dat anywhere: that folder, flagged as missing the exe.
    found = detect_game_folder({a, b}, disk({a / L"Gw2.dat"}));
    CHECK(found.has_value());
    if (found) {
        CHECK(key(found->folder) == key(a));
        CHECK_FALSE(found->has_exe);
    }
    CHECK_FALSE(detect_game_folder({a, b}, disk({a / L"Gw2-64.exe"})).has_value());
}

// ---- where generated files go

CM_TEST(setup_wizard, output_replaces_the_file_in_use) {
    const fs::path in_use = L"D:\\mine\\gw2_index.db";
    CHECK(choose_output(in_use, {L"C:\\bin\\gw2_index.db"}, disk({})) == in_use);
}

CM_TEST(setup_wizard, output_is_the_file_the_loader_finds_first) {
    const fs::path bin = L"C:\\cm\\build\\debug\\bin";
    const std::vector<fs::path> cands = {bin / L"gw2_packfile.json",
                                         bin / L"..\\..\\..\\dumps\\packfile\\gw2_packfile.json",
                                         bin / L"..\\..\\dumps\\packfile\\gw2_packfile.json"};
    // An existing template is replaced where it is, so the next start loads the new one.
    CHECK(key(choose_output({}, cands, disk({L"C:\\cm\\build\\dumps\\packfile\\gw2_packfile.json",
                                             L"C:\\cm\\dumps"}))) ==
          key(L"C:\\cm\\build\\dumps\\packfile\\gw2_packfile.json"));
    // None yet: inside the checkout's dumps folder when there is one ...
    CHECK(key(choose_output({}, cands, disk({L"C:\\cm\\dumps"}))) ==
          key(L"C:\\cm\\dumps\\packfile\\gw2_packfile.json"));
    // ... else beside the exe.
    CHECK(key(choose_output({}, cands, disk({}))) == key(bin / L"gw2_packfile.json"));
    CHECK(choose_output({}, {}, disk({})).empty());
}

// ---- step states

CM_TEST(setup_wizard, everything_set_up_is_all_done) {
    const auto v = evaluate(all_done());
    for (const StepView& s : v) CHECK(s.state == State::Done);
    CHECK(next_auto_step(v, none_tried(), false).kind == AutoKind::Finished);
}

CM_TEST(setup_wizard, first_run_with_no_folder_cannot_open_the_dat) {
    Inputs in;
    const auto v = evaluate(in);
    CHECK(v[0].state == State::Missing);
    CHECK_FALSE(v[0].can_run);
    CHECK(std::wstring(state_label(v[0])) == L"Missing");
    CHECK(v[0].detail.find(L"Browse") != std::wstring::npos);
    // Nothing checked yet: the later steps wait for Data status.
    CHECK(v[1].state == State::Checking);
    CHECK(v[2].state == State::Checking);
    CHECK_FALSE(v[1].can_run);  // no Gw2-64.exe known
    const AutoNext n = next_auto_step(v, none_tried(), false);
    CHECK(n.kind == AutoKind::Stopped);
    CHECK(n.step == Step::Game);
}

CM_TEST(setup_wizard, a_found_folder_can_be_opened) {
    Inputs in;
    in.game = check_game_folder(kGame, disk({kGame / L"Gw2.dat", kGame / L"Gw2-64.exe"}));
    const auto v = evaluate(in);
    CHECK(v[0].state == State::Missing);
    CHECK(v[0].can_run);
    CHECK(std::wstring(state_label(v[0])) == L"Not open yet");   // it is there
    CHECK(v[0].action == L"Open Gw2.dat");
    CHECK(v[0].detail.find(L"Gw2-64.exe found") != std::wstring::npos);
    CHECK(v[1].can_run);  // the exe is there
    const AutoNext n = next_auto_step(v, none_tried(), false);
    CHECK(n.kind == AutoKind::Run);
    CHECK(n.step == Step::Game);
}

CM_TEST(setup_wizard, dat_states) {
    Inputs in = all_done();
    in.dat_row = Freshness::Stale;
    CHECK(evaluate(in)[0].state == State::Stale);
    CHECK(evaluate(in)[0].can_run);
    in = all_done();
    in.dat_open_path.clear();
    in.dat_loading = true;
    CHECK(evaluate(in)[0].state == State::Running);
    in.dat_loading = false;
    in.dat_error = L"Could not open it.";
    CHECK(evaluate(in)[0].state == State::Failed);
    CHECK(evaluate(in)[0].action == L"Try again");
}

CM_TEST(setup_wizard, another_folder_can_replace_the_open_dat) {
    Inputs in = all_done();
    CHECK(evaluate(in)[0].action.empty());  // the folder's own Gw2.dat is open: nothing to do
    // Review R27 M2: the folder picked (whose Gw2-64.exe step 2 reads) is not the open
    // archive's. That is step 1's work, so Do everything opens it before anything else
    // instead of mixing two installs.
    in.dat_open_path = L"F:\\Copy\\Gw2.dat";
    const auto v = evaluate(in);
    CHECK(v[0].state == State::Missing);
    CHECK(v[0].can_run);
    CHECK(v[0].action == L"Open this folder's Gw2.dat");
    CHECK(v[0].detail.find(L"F:\\Copy\\Gw2.dat") != std::wstring::npos);
    const AutoNext n = next_auto_step(v, none_tried(), false);
    CHECK(n.kind == AutoKind::Run);
    CHECK(n.step == Step::Game);
    // The same folder written differently is the same install.
    in.dat_open_path = L"g:/games/guild wars 2/GW2.DAT";
    CHECK(evaluate(in)[0].state == State::Done);
}

CM_TEST(setup_wizard, same_install_compares_the_dat_folder) {
    CHECK(same_install(kGame, kGame / L"Gw2.dat"));
    CHECK(same_install(L"g:\\games\\guild wars 2\\", L"G:\\Games\\Guild Wars 2\\Gw2.dat"));
    CHECK_FALSE(same_install(kGame, L"F:\\Copy\\Gw2.dat"));
    CHECK_FALSE(same_install({}, kGame / L"Gw2.dat"));
    CHECK_FALSE(same_install(kGame, {}));
}

CM_TEST(setup_wizard, a_closed_windows_read_shows_as_finishing) {
    // Review R27 M1: the window reopened while the last one's read still runs. Its result
    // is dropped; until it ends, step 1 is busy (no button) and the run waits rather than
    // spending its one try on a start that would be refused.
    Inputs in;
    in.game = check_game_folder(kGame, disk({kGame / L"Gw2.dat", kGame / L"Gw2-64.exe"}));
    in.dat_retiring = true;
    const auto v = evaluate(in);
    CHECK(v[0].state == State::Running);
    CHECK_FALSE(v[0].can_run);
    CHECK(v[0].action.empty());
    CHECK(next_auto_step(v, none_tried(), false).kind == AutoKind::Wait);
}

CM_TEST(setup_wizard, template_states) {
    Inputs in = all_done();
    in.template_row = Freshness::Unknown;  // present, not provable: usable
    CHECK(evaluate(in)[1].state == State::Done);

    in.template_row = Freshness::Missing;
    auto v = evaluate(in);
    CHECK(v[1].state == State::Missing);
    CHECK(v[1].can_run);

    in.template_row = Freshness::Stale;
    in.template_detail = L"Generated from a different Gw2-64.exe build than the one installed.";
    v = evaluate(in);
    CHECK(v[1].state == State::Stale);
    CHECK(v[1].detail.find(L"different Gw2-64.exe") != std::wstring::npos);

    in.template_running = true;
    in.template_progress = 0.25f;
    v = evaluate(in);
    CHECK(v[1].state == State::Running);
    CHECK(v[1].cancellable);
    CHECK_EQ(v[1].progress, 250);

    // Review R27 M1: a closed window's generator still stopping: busy, not cancellable
    // from here (it was cancelled when its window closed), and the run waits for it.
    in.template_running = false;
    in.template_retiring = true;
    in.template_row = Freshness::Missing;
    v = evaluate(in);
    CHECK(v[1].state == State::Running);
    CHECK_FALSE(v[1].can_run);
    CHECK_FALSE(v[1].cancellable);
    const AutoNext n = next_auto_step(v, none_tried(), false);
    CHECK(n.kind == AutoKind::Wait);
    CHECK(n.step == Step::Template);
}

CM_TEST(setup_wizard, template_failure_points_to_a_file_of_ones_own) {
    Inputs in = all_done();
    in.template_row = Freshness::Missing;
    in.template_error = L"The struct template generator is not built into this version yet.";
    auto v = evaluate(in);
    CHECK(v[1].state == State::Failed);
    CHECK(v[1].detail.find(L"not built into this version") != std::wstring::npos);
    CHECK(v[1].detail.find(L"docs/") == std::wstring::npos);   // the program comes without these pages
    CHECK(v[1].detail.find(L"Load JSON") != std::wstring::npos);
    // A template loaded by hand afterwards wins over the old failure.
    in.template_row = Freshness::Ok;
    CHECK(evaluate(in)[1].state == State::Done);
}

CM_TEST(setup_wizard, index_states) {
    Inputs in = all_done();
    in.index_row = Freshness::Unknown;  // not stamped complete: not trusted
    CHECK(evaluate(in)[2].state == State::Stale);

    in.index_row = Freshness::Missing;
    auto v = evaluate(in);
    CHECK(v[2].state == State::Missing);
    CHECK(v[2].action == L"Build index");
    CHECK(v[2].can_run);

    in.index_unopened = L"C:\\cm\\dumps\\index\\gw2_index.db";
    v = evaluate(in);
    CHECK(v[2].action == L"Open index");
    CHECK(v[2].can_run);
    // Not before step 1: opening it would read its Gw2.dat on the UI thread.
    in.dat_open_path.clear();
    v = evaluate(in);
    CHECK(v[2].action == L"Open index");
    CHECK_FALSE(v[2].can_run);
    in.dat_open_path = all_done().dat_open_path;

    in.index_unopened.clear();
    in.dat_open_path.clear();
    v = evaluate(in);
    CHECK_FALSE(v[2].can_run);
    CHECK(v[2].detail.find(L"Open Gw2.dat first") != std::wstring::npos);

    in = all_done();
    in.index_running = true;
    in.index_done = 50;
    in.index_total = 200;
    v = evaluate(in);
    CHECK(v[2].state == State::Running);
    CHECK_EQ(v[2].progress, 250);
    CHECK(v[2].detail.find(L"25%") != std::wstring::npos);
    CHECK(v[2].cancellable);

    // Review R27 M5: the worker has ended and its end is being handled (publication,
    // the open): still busy, but no Cancel that would be ignored.
    in.index_finishing = true;
    v = evaluate(in);
    CHECK(v[2].state == State::Running);
    CHECK_FALSE(v[2].cancellable);
    CHECK_FALSE(v[2].can_run);
    CHECK(v[2].action.empty());
    CHECK(next_auto_step(v, none_tried(), false).kind == AutoKind::Wait);
}

CM_TEST(setup_wizard, index_without_a_template_says_what_it_lacks) {
    Inputs in = all_done();
    in.index_row = Freshness::Missing;
    in.template_row = Freshness::Missing;
    CHECK(evaluate(in)[2].detail.find(L"Without a struct template") != std::wstring::npos);
}

CM_TEST(setup_wizard, extras_states) {
    Inputs in = all_done();
    in.names_row = Freshness::Optional;
    auto v = evaluate(in);
    CHECK(v[3].state == State::Optional);
    CHECK(v[3].action == L"Download names");

    in.cmap_row = Freshness::Stale;
    v = evaluate(in);
    CHECK(v[3].state == State::Stale);
    CHECK(v[3].action == L"Rebuild map and names");

    in.cmap_row = Freshness::Missing;
    in.index_row = Freshness::Stale;
    v = evaluate(in);
    CHECK_FALSE(v[3].can_run);

    in.cmap_running = true;
    CHECK(evaluate(in)[3].state == State::Running);
    CHECK_FALSE(evaluate(in)[3].cancellable);
}

CM_TEST(setup_wizard, an_unstamped_content_map_is_checked_not_left_waiting) {
    // Review R27 M3: a map on disk with no stamp (Unknown) used to read "not built" and
    // only download names, which left it unstamped: step 4 never finished.
    Inputs in = all_done();
    in.cmap_row = Freshness::Unknown;
    const auto v = evaluate(in);
    CHECK(v[3].state == State::Stale);
    CHECK(v[3].can_run);
    CHECK(v[3].action == L"Check map, download names");
    CHECK(next_auto_step(v, none_tried(), false).kind == AutoKind::Run);
    // Its button stamps it when it loads for this archive, and rebuilds it otherwise.
    CHECK(plan_extras(Freshness::Unknown, true) == ExtrasAction::StampMap);
    CHECK(plan_extras(Freshness::Unknown, false) == ExtrasAction::RebuildMap);
    CHECK(plan_extras(Freshness::Stale, true) == ExtrasAction::RebuildMap);
    CHECK(plan_extras(Freshness::Missing, false) == ExtrasAction::Download);
    CHECK(plan_extras(Freshness::Ok, false) == ExtrasAction::Download);
    CHECK(plan_extras(std::nullopt, false) == ExtrasAction::Download);
}

// ---- whose index a build replaces (review R27 H1)

CM_TEST(setup_wizard, an_index_of_this_archive_is_refreshed_without_asking) {
    const fs::path dat = kGame / L"Gw2.dat";
    CHECK(index_owner(false, "", dat) == IndexOwner::None);
    CHECK(index_owner(false, "F:\\Other\\Gw2.dat", dat) == IndexOwner::None);  // nothing there to replace
    CHECK(index_owner(true, "G:\\Games\\Guild Wars 2\\Gw2.dat", dat) == IndexOwner::ThisArchive);
    CHECK(index_owner(true, "g:/games/guild wars 2/gw2.dat", dat) == IndexOwner::ThisArchive);
}

CM_TEST(setup_wizard, an_index_of_another_archive_or_none_needs_asking) {
    const fs::path dat = kGame / L"Gw2.dat";
    // Every install's archive is Gw2.dat: the whole path decides.
    CHECK(index_owner(true, "F:\\Copy\\Gw2.dat", dat) == IndexOwner::OtherArchive);
    CHECK(index_owner(true, "", dat) == IndexOwner::Unidentified);      // no provenance
    CHECK(index_owner(true, "\xff\xfe", dat) == IndexOwner::Unidentified);  // not UTF-8
    CHECK(index_owner(true, "G:\\Games\\Guild Wars 2\\Gw2.dat", {}) == IndexOwner::Unidentified);
    // UTF-8 paths compare as paths.
    CHECK(index_owner(true, "D:\\Spiele\\Gr\xc3\xbcn\\Gw2.dat", L"D:\\Spiele\\Gr\u00fcn\\Gw2.dat") ==
          IndexOwner::ThisArchive);
}

// ---- a template generated while another archive was opened (review R27 M2)

CM_TEST(setup_wizard, a_template_from_another_install_is_not_loaded) {
    const fs::path other = L"F:\\Copy\\Gw2.dat";
    CHECK(load_generated_template(3, 3, kGame, other));           // nothing opened since it started
    CHECK(load_generated_template(3, 4, kGame, kGame / L"Gw2.dat"));  // reopened, same install
    CHECK_FALSE(load_generated_template(3, 4, kGame, other));     // another install's archive now
    CHECK_FALSE(load_generated_template(3, 4, kGame, {}));        // none open now
}

// ---- workers of a closed window (review R27 M1)

CM_TEST(setup_wizard, a_closed_windows_results_are_dropped) {
    // Window generation 1 starts a job, closes (2), the window reopens (3).
    CHECK(post_is_current(1, 1, true));
    CHECK_FALSE(post_is_current(1, 2, false));  // closed: nothing open
    CHECK_FALSE(post_is_current(1, 3, true));   // reopened: the job is the old window's
    CHECK(post_is_current(3, 3, true));
}

// ---- Do everything

CM_TEST(setup_wizard, do_everything_runs_the_first_needed_step) {
    Inputs in = all_done();
    in.template_row = Freshness::Missing;
    in.index_row = Freshness::Missing;
    AutoNext n = next_auto_step(evaluate(in), none_tried(), false);
    CHECK(n.kind == AutoKind::Run);
    CHECK(n.step == Step::Template);
    // While Data status catches up with a step that just ended, nothing starts.
    CHECK(next_auto_step(evaluate(in), none_tried(), true).kind == AutoKind::Wait);
}

CM_TEST(setup_wizard, do_everything_waits_for_a_running_step) {
    Inputs in = all_done();
    in.index_row = Freshness::Missing;
    in.index_running = true;
    const AutoNext n = next_auto_step(evaluate(in), none_tried(), false);
    CHECK(n.kind == AutoKind::Wait);
    CHECK(n.step == Step::Index);
}

CM_TEST(setup_wizard, do_everything_stops_at_a_failure) {
    Inputs in = all_done();
    in.template_row = Freshness::Missing;
    in.template_error = L"no reflection table";
    in.index_row = Freshness::Missing;
    const AutoNext n = next_auto_step(evaluate(in), none_tried(), false);
    CHECK(n.kind == AutoKind::Stopped);
    CHECK(n.step == Step::Template);
}

CM_TEST(setup_wizard, a_failed_check_stops_the_run_with_its_reason) {
    // Review R27 M4: a Data status check that throws leaves no rows. Without the error
    // the steps would read "Checking..." and the run would wait for good.
    Inputs in;
    in.game = check_game_folder(kGame, disk({kGame / L"Gw2.dat", kGame / L"Gw2-64.exe"}));
    in.dat_open_path = (kGame / L"Gw2.dat").wstring();
    in.status_error = L"sqlite: database is locked";
    const auto v = evaluate(in);
    CHECK(v[0].state == State::Done);  // the open archive needs no check to be open
    for (size_t i : {size_t{1}, size_t{2}, size_t{3}}) {
        CHECK(v[i].state == State::Failed);
        CHECK(v[i].recheck);
        CHECK(v[i].can_run);
        CHECK(v[i].action == L"Check again");
        CHECK(v[i].detail.find(L"database is locked") != std::wstring::npos);
    }
    const AutoNext n = next_auto_step(v, none_tried(), false);
    CHECK(n.kind == AutoKind::Stopped);
    CHECK(n.step == Step::Template);
    // Without one, absent rows are still being checked: wait.
    in.status_error.clear();
    const auto w = evaluate(in);
    CHECK(w[1].state == State::Checking);
    CHECK_FALSE(w[1].recheck);
    CHECK(next_auto_step(w, none_tried(), false).kind == AutoKind::Wait);
}

CM_TEST(setup_wizard, stop_cancels_only_what_the_run_started) {
    // Review R27 M6.
    Inputs in = all_done();
    in.index_row = Freshness::Missing;
    in.index_running = true;
    // A build from the File menu the run was waiting on: left alone, and said so.
    StopPlan p = plan_stop(RunJobs{}, in);
    CHECK_FALSE(p.cancel_index);
    CHECK(p.note.find(L"File menu") != std::wstring::npos);
    // The run's own build: cancelled.
    RunJobs mine;
    mine.index_build = true;
    p = plan_stop(mine, in);
    CHECK(p.cancel_index);
    CHECK(p.note.find(L"Cancelling the index build") != std::wstring::npos);
    // ... unless it is already past cancelling (M5).
    in.index_finishing = true;
    p = plan_stop(mine, in);
    CHECK_FALSE(p.cancel_index);
    CHECK(p.note.find(L"already finishing") != std::wstring::npos);
    // Jobs nothing can cancel are named as carrying on.
    in = all_done();
    in.template_running = true;
    in.cmap_running = true;
    in.dat_loading = true;
    RunJobs tpl;
    tpl.template_gen = true;
    p = plan_stop(tpl, in);
    CHECK(p.cancel_template);
    CHECK_FALSE(p.cancel_index);
    CHECK(p.note.find(L"content map") != std::wstring::npos);
    CHECK(p.note.find(L"Gw2.dat") != std::wstring::npos);
    p = plan_stop(RunJobs{}, in);
    CHECK_FALSE(p.cancel_template);
    CHECK(plan_stop(RunJobs{}, all_done()).note == L"Stopped.");
}

CM_TEST(setup_wizard, do_everything_tries_each_step_once) {
    // A step that is still not done after its one try: a second try in the same run
    // would loop, so the run stops.
    Inputs in = all_done();
    in.cmap_row = Freshness::Stale;
    std::array<bool, kStepCount> tried = none_tried();
    CHECK(next_auto_step(evaluate(in), tried, false).kind == AutoKind::Run);
    tried[static_cast<size_t>(Step::Extras)] = true;
    const AutoNext n = next_auto_step(evaluate(in), tried, false);
    CHECK(n.kind == AutoKind::Stopped);
    CHECK(n.step == Step::Extras);
}

CM_TEST(setup_wizard, missing_game_names_are_optional_not_a_failure) {
    // User report (v0.5.2): with the content map current, missing names showed a red
    // "Missing" and read as the reason exports lacked textures. Exports never read names.
    for (Freshness names : {Freshness::Optional, Freshness::Unknown, Freshness::Stale, Freshness::Missing}) {
        Inputs in = all_done();
        in.names_row = names;
        const auto v = evaluate(in);
        CHECK(v[3].state == State::Optional);
        CHECK(v[3].action == L"Download names");
        CHECK(v[3].can_run);
        CHECK(v[3].detail.find(L"Exports don't need them") != std::wstring::npos);
        // Do everything downloads them once, then finishes without flagging the step.
        std::array<bool, kStepCount> tried = none_tried();
        AutoNext n = next_auto_step(v, tried, false);
        CHECK(n.kind == AutoKind::Run);
        CHECK(n.step == Step::Extras);
        tried[static_cast<size_t>(Step::Extras)] = true;
        CHECK(next_auto_step(v, tried, false).kind == AutoKind::Finished);
    }
    // A failed download (offline) with the map current is still only optional.
    Inputs in = all_done();
    in.names_row = Freshness::Optional;
    in.extras_error = L"Could not reach api.guildwars2.com.";
    auto v = evaluate(in);
    CHECK(v[3].state == State::Optional);
    CHECK(v[3].detail.find(L"Could not reach") == 0);
    CHECK(v[3].detail.find(L"optional") != std::wstring::npos);
    std::array<bool, kStepCount> tried = none_tried();
    tried[static_cast<size_t>(Step::Extras)] = true;
    CHECK(next_auto_step(v, tried, false).kind == AutoKind::Finished);
    // Without a current index it cannot run, and is passed rather than stopping the run.
    in.extras_error.clear();
    in.cmap_row = Freshness::Ok;
    in.dat_open_path.clear();
    v = evaluate(in);
    CHECK(v[3].state == State::Optional);
    CHECK_FALSE(v[3].can_run);
    // A failed run with the map not current stays a failure.
    in = all_done();
    in.cmap_row = Freshness::Missing;
    in.names_row = Freshness::Optional;
    in.extras_error = L"Boom.";
    CHECK(evaluate(in)[3].state == State::Failed);
}

// ---- the names download's completion stamp (review R27 H2)

CM_TEST(setup_wizard, names_stamp_only_the_archive_they_were_listed_from) {
    CHECK(castlemist::ui::names_stamp_applies("cmrev1:a", "cmrev1:a"));
    CHECK_FALSE(castlemist::ui::names_stamp_applies("cmrev1:a", "cmrev1:b"));  // another Gw2.dat opened meanwhile
    CHECK_FALSE(castlemist::ui::names_stamp_applies("cmrev1:a", ""));
    CHECK_FALSE(castlemist::ui::names_stamp_applies("", ""));                  // never bound: not stamped
}

CM_TEST(setup_wizard, startup_offer_only_on_a_first_run) {
    CHECK(should_offer_at_startup(false, false, false, false));
    CHECK_FALSE(should_offer_at_startup(true, false, false, false));  // "don't open at startup"
    CHECK_FALSE(should_offer_at_startup(false, true, false, false));
    CHECK_FALSE(should_offer_at_startup(false, false, true, false));
    CHECK_FALSE(should_offer_at_startup(false, false, false, true));
}

CM_TEST(setup_wizard, every_state_has_a_label) {
    for (State s : {State::Checking, State::Done, State::Missing, State::Stale, State::Optional, State::Running,
                    State::Failed})
        CHECK(std::wstring(state_label(s)).size() > 0);
}
