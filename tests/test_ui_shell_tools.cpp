/// @file
/// @brief Tests of the shell's tool windows in the ui layer: the control mapping
///        (castlemist/ui/shell_tools.h) against the classic dialogs' sources and
///        ui/tools.slint, the openers, the NPC catalogue's lists and preview rest
///        (shell_npc.h), the Character Ripper and its key manager on a fixture
///        account and a scratch key store (shell_character.h), and the preview
///        surface (model_surface.h).
///
/// No Slint, no archive, no network: the account is tests/data/character.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/npc/browse.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/render/model_view.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_tools.h"
#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace anchor = castlemist::ui::anchor;

#define TOOLS_CHECK_MSG(expr, msg)                                                  \
    do {                                                                            \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

std::string read_source(const std::filesystem::path& relative) {
    std::ifstream f(std::filesystem::path(CM_TEST_DATA_DIR) / ".." / ".." / relative, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

/// The block of ui/tools.slint that declares @p component.
std::string component_block(const std::string& slint, const std::string& component) {
    const size_t at = slint.find("export component " + component + " ");
    if (at == std::string::npos) return {};
    const size_t end = slint.find("\nexport component ", at + 1);
    return slint.substr(at, end == std::string::npos ? std::string::npos : end - at);
}

/// Runs the thread's messages until @p done or @p budget_ms: the tools' results
/// and timers arrive as messages.
template <typename F>
bool pump_until(F done, int budget_ms = 10000) {
    const DWORD start = GetTickCount();
    for (;;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        if (done()) return true;
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        Sleep(2);
    }
}

HWND hidden_window() {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"cm_test_shell_tools";
    RegisterClassW(&wc);   // fails harmlessly when already registered
    return CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 0, 0, 480, 360, nullptr, nullptr, wc.hInstance,
                           nullptr);
}

/// A key store of its own for a test: CASTLEMIST_KEY_DIR at a fresh folder, gone afterwards.
struct ScratchKeys {
    std::filesystem::path dir;
    ScratchKeys() {
        dir = std::filesystem::temp_directory_path() / ("cm_test_shell_tools_" + std::to_string(GetCurrentProcessId()));
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", dir.wstring().c_str());
    }
    ~ScratchKeys() {
        SetEnvironmentVariableW(L"CASTLEMIST_KEY_DIR", nullptr);
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

castlemist::npc::NpcRecord npc_record(uint32_t id, uint32_t model, const char* race, bool look = false) {
    castlemist::npc::NpcRecord r;
    r.id = id;
    r.model = model;
    r.race = race;
    r.codename = "npc_" + std::to_string(id);
    if (look) r.looks.push_back(castlemist::npc::NpcLook{race, 1});
    return r;
}

castlemist::npc::Catalogue small_catalogue() {
    castlemist::npc::Catalogue c;
    c.npcs = {npc_record(1, 100, "bear"), npc_record(2, 100, "bear"), npc_record(3, 100, "bear"), npc_record(4, 200, "wolf"),
              npc_record(5, 200, "wolf"), npc_record(6, 0, "norn", true), npc_record(7, 0, "")};
    return c;
}

int group_row(const shell::NpcTool& t, const std::string& label) {
    for (size_t i = 0; i < t.groups().size(); ++i)
        if (t.groups()[i].label == label) return static_cast<int>(i);
    return -1;
}

std::vector<uint32_t> group_keys(const shell::NpcTool& t) {
    std::vector<uint32_t> k;
    for (const auto& g : t.groups()) k.push_back(g.key);
    return k;
}

} // namespace

CM_TEST(shell_tools, unity_shutdown_drains_tasks_and_queued_jobs_without_ui_callbacks) {
    using namespace castlemist::ui;
    auto& worker = unity_worker();
    std::promise<void> release;
    const auto ready = release.get_future().share();
    std::atomic<int> finished{0};
    auto task = [&]() -> ToolWorker::Done {
        ready.wait();
        ++finished;
        return [] {};  // queued to a UI thread that has already stopped pumping
    };
    worker.run(task);  // model / avatar
    worker.post(0, {}, [&](Gw2Dat*) { return task(); });  // NPC
    worker.post(0, {}, [&](Gw2Dat*) { return task(); });
    const int pending = worker.pending();
    release.set_value();
    wait_unity_export();
    CHECK_EQ(pending, 3);
    CHECK_EQ(finished.load(), 3);
    CHECK_EQ(worker.pending(), 0);
}

// ---- the control mapping ---------------------------------------------------------------

// Every control id a classic dialog's source uses is in the dialog's table, the table
// names no control the dialog does not have, and what stands for it is a callback or a
// property the Slint window really declares.
CM_TEST(shell_tools, every_classic_control_has_its_slint_counterpart) {
    const std::string slint = read_source("src/shell/ui/tools.slint");
    CHECK(slint.size() > 1000);
    CHECK_EQ(shell::ported_dialogs().size(), size_t(4));
    for (const shell::DialogMap& d : shell::ported_dialogs()) {
        const std::string source = read_source(std::filesystem::path("src/ui") / d.classic_source);
        TOOLS_CHECK_MSG(source.size() > 1000, std::string(d.classic_source) + " was not found");
        std::set<std::string> used;
        const std::regex id(std::string("\\b") + d.id_prefix + "[A-Z0-9_]+\\b");
        for (std::sregex_iterator it(source.begin(), source.end(), id), end; it != end; ++it) used.insert(it->str());
        TOOLS_CHECK_MSG(!used.empty(), std::string(d.classic_source) + " uses no " + d.id_prefix + " id");

        const std::string block = component_block(slint, d.component);
        TOOLS_CHECK_MSG(!block.empty(), std::string("tools.slint exports no ") + d.component);
        std::set<std::string> mapped;
        for (const shell::ControlMap& c : d.controls) {
            TOOLS_CHECK_MSG(mapped.insert(c.classic_id).second, std::string(c.classic_id) + " is mapped twice");
            TOOLS_CHECK_MSG(c.classic && *c.classic && c.note, std::string(c.classic_id) + " has no description");
            TOOLS_CHECK_MSG(used.count(c.classic_id) == 1,
                            std::string(c.classic_id) + " is not a control of " + d.classic_source);
            const std::regex declared("(callback\\s+|property\\s*<[^>]+>\\s*)" + std::string(c.slint) + "\\b");
            TOOLS_CHECK_MSG(std::regex_search(block, declared),
                            std::string(d.component) + " declares no \"" + c.slint + "\" (for " + c.classic_id + ")");
        }
        for (const std::string& u : used)
            TOOLS_CHECK_MSG(mapped.count(u) == 1, u + " of " + d.classic_source + " has no Slint counterpart");
    }
}

// With an opener registered the classic entry points hand over; nothing is created here.
CM_TEST(shell_tools, registered_openers_take_the_classic_dialogs_place) {
    int character = 0, npc = 0, keys = 0, changed = 0;
    HWND seen = nullptr;
    shell::ToolOpeners o;
    o.character = [&](HWND owner) { ++character, seen = owner; };
    o.npc = [&](HWND owner) { ++npc, seen = owner; };
    o.keys = [&](HWND owner, std::function<void()> on_changed) {
        ++keys, seen = owner;
        if (on_changed) on_changed();
    };
    shell::set_tool_openers(o);
    const HWND owner = reinterpret_cast<HWND>(static_cast<uintptr_t>(0x1234));
    castlemist::ui::open_character_dialog(owner);
    CHECK_EQ(character, 1);
    castlemist::ui::open_npc_catalogue(owner);
    CHECK_EQ(npc, 1);
    castlemist::ui::open_character_keys_dialog(owner, [&] { ++changed; });
    CHECK_EQ(keys, 1);
    CHECK_EQ(changed, 1);
    CHECK(seen == owner);
    shell::set_tool_openers({});
    CHECK(!shell::tool_openers().character && !shell::tool_openers().npc && !shell::tool_openers().keys);
}

CM_TEST(shell_tools, file_names_lose_what_a_path_cannot_hold) {
    CHECK(shell::file_safe_name(L"A: b/c\\d*?\"<>|") == L"A_ b_c_d______");
    CHECK(shell::file_safe_name(L"Test Character") == L"Test Character");
}

// ---- the NPC catalogue -----------------------------------------------------------------

CM_TEST(shell_npc, lists_the_catalogue_by_body_and_selects_the_first) {
    shell::NpcTool t(nullptr);
    unsigned seen = 0;
    t.on_change = [&](unsigned c) { seen |= c; };
    t.fetch_names();
    CHECK_EQ(t.status(), std::string("No catalogue loaded yet."));
    t.set_catalogue(small_catalogue());
    CHECK((seen & shell::NpcTool::Groups) && (seen & shell::NpcTool::Npcs) && (seen & shell::NpcTool::Status));
    CHECK_EQ(t.groups().size(), size_t(5));
    CHECK_EQ(t.groups()[0].label, std::string("All bodies"));
    CHECK_EQ(t.groups()[0].npcs, 7);
    CHECK_EQ(t.groups()[1].label, std::string("model 100"));   // the body most NPCs share
    CHECK_EQ(t.groups()[1].npcs, 3);
    CHECK_EQ(t.group(), 0);
    CHECK_EQ(t.npc(), 0);
    CHECK_EQ(t.npc_count(), size_t(7));
    CHECK(t.current() && t.current()->id == 1);
    CHECK(t.status().find("7 NPCs") == 0);
    CHECK(!t.busy());
    CHECK(t.whole_body());   // exports keep the body under armor unless told not to
    seen = 0;
    t.set_whole_body(false);
    CHECK(!t.whole_body() && (seen & shell::NpcTool::Status));
}

namespace {

double ms_of(const std::function<void()>& f) {
    const auto t0 = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

// The real catalogue's names, search, uses and voices, and what a search costs the window.
void real_names_uses_and_voices(shell::NpcTool& t) {
    CHECK(pump_until([&] { return !t.reading(); }, 600000));
    std::fprintf(stderr, "  %s\n", t.status().c_str());
    CHECK(t.languages().size() >= 4);
    const size_t all = t.npc_count();
    CHECK(all > 20000);
    for (const char* query : {"q", "qu", "que", "queen", "198298", "e", ""}) {
        const double ms = ms_of([&] { t.set_filter(query); });
        std::fprintf(stderr, "  search \"%s\": %zu NPCs in %.1f ms\n", query, t.npc_count(), ms);
        CHECK(ms < 1000);
    }
    CHECK_EQ(t.npc_count(), all);
    t.set_named_only(true);
    const size_t named = t.npc_count();
    std::fprintf(stderr, "  named only: %zu\n", named);
    CHECK(named > 500 && named < all);
    for (int i = 0; i < static_cast<int>(named); ++i) CHECK(t.npc_row(i).named);
    const std::string first = t.npc_row(0).name;
    t.set_language(1);
    CHECK(pump_until([&] { return !t.reading(); }, 120000));
    size_t other = 0;
    for (int i = 0; i < static_cast<int>(t.npc_count()); ++i) other += t.npc_row(i).named;
    CHECK(other > 500);
    t.set_language(0);
    CHECK(pump_until([&] { return !t.reading(); }, 120000));
    CHECK_EQ(t.npc_row(0).name, first);
    t.set_named_only(false);

    // The first NPCs that speak: their lines are checked, and one that plays is decoded (into
    // this test's own player: nothing sounds).
    size_t heard = 0;
    t.play_sound = [&](castlemist::snd::Pcm&& pcm) {
        heard = pcm.samples.size();
        return false;
    };
    int tried = 0;
    for (int i = 0; i < static_cast<int>(all) && !heard && tried < 20; ++i) {
        if (!t.npc_row(i).lines) continue;
        ++tried;
        t.select_npc(i, true);
        CHECK(!t.uses().empty());
        CHECK(!t.lines().empty());
        CHECK(pump_until([&] { return t.lines().empty() || std::all_of(t.lines().begin(), t.lines().end(), [](const auto& l) { return l.checked; }); }, 60000));
        for (int l = 0; l < static_cast<int>(t.lines().size()) && !heard; ++l) {
            if (t.lines()[static_cast<size_t>(l)].state != shell::PackVoice::Play) continue;
            t.play_line(l);
            CHECK_EQ(t.line(), l);
            CHECK(pump_until([&] { return t.line() < 0; }, 30000));
            std::fprintf(stderr, "  NPC %u: %zu uses, %zu lines, one of %zu samples\n", t.preview_id(), t.uses().size(), t.lines().size(), heard);
        }
    }
    CHECK(heard > 0);
}

// The pages of known creatures, the filters with every creature in the list, and a skill's icon.
void real_creature_pages(shell::NpcTool& t) {
    const size_t all = t.npc_count();
    const auto about = [&](const std::string& what) {
        for (const auto& r : t.about())
            if (r.what == what) return r.value;
        return std::string();
    };
    const auto timed = [&](const char* what, const std::function<void()>& act) {
        const double ms = ms_of(act);
        std::fprintf(stderr, "  %s: %zu NPCs in %.1f ms\n", what, t.npc_count(), ms);
        CHECK(ms < 1000);
        return t.npc_count();
    };
    size_t ranks = 0;
    for (int r = 0; r < castlemist::npc::kRanks; ++r)
        ranks += timed(castlemist::npc::rank_name(static_cast<castlemist::npc::Rank>(r)), [&] { t.set_rank(r); });
    CHECK_EQ(ranks, all);
    t.set_rank(-1);
    CHECK(timed("has skills", [&] { t.set_has_skills(true); }) > 20000);
    t.set_has_skills(false);
    CHECK(timed("has a body", [&] { t.set_has_model(true); }) > 13000);
    t.set_has_model(false);
    timed("families", [&] { t.set_by_family(true); });
    CHECK(t.families_shown() && t.groups().size() > 100);
    CHECK_EQ(t.groups().back().label, std::string("Family not known"));
    int in_families = 0;
    for (size_t g = 1; g < t.groups().size(); ++g) in_families += t.groups()[g].npcs;
    CHECK_EQ(static_cast<size_t>(in_families), all);

    t.set_filter("17094");   // a boss with a readable name
    t.select_npc(0, true);
    CHECK_EQ(about("Name"), std::string("Cairn the Queenslayer"));
    CHECK_EQ(about("Rank"), std::string("Legendary"));
    CHECK(t.skills().size() == 8 && about("Break bar") == "Yes");
    CHECK(pump_until([&] { return t.skill_icon(0) != nullptr; }, 60000));
    size_t icons = 0;
    pump_until([&] { return t.skill_icon(static_cast<int>(t.skills().size()) - 1) != nullptr; }, 60000);
    for (int i = 0; i < static_cast<int>(t.skills().size()); ++i) icons += t.skill_icon(i) && t.skill_icon(i)->width > 0;
    std::fprintf(stderr, "  the boss: %zu rows on its page, %zu skills, %zu with an icon\n", t.about().size(), t.skills().size(), icons);
    CHECK(icons > 0);
    t.set_filter("20968");
    t.select_npc(0, true);
    CHECK_EQ(about("Name"), std::string("Polar Bear"));
    CHECK_EQ(about("Family"), std::string("Bear"));
    t.set_filter("");
    t.set_by_family(false);
}

} // namespace

// The list as the window makes it from the real archive. Its table of file kinds once held the
// bodies only, and then no NPC had a weapon model.
CM_TEST(shell_npc, the_windows_own_list_has_the_weapon_models_dat) {
    using namespace castlemist;
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index of it");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");

    const std::filesystem::path map = ui::cmap_cache_path();
    const std::filesystem::path list = std::filesystem::path(map).replace_filename(L"npc_catalogue.json");
    const std::filesystem::path facts = std::filesystem::path(map).replace_filename(L"npc_facts.bin");
    const std::filesystem::path book = std::filesystem::path(map).replace_filename(L"npc_book.bin");
    std::filesystem::remove(list);
    std::filesystem::remove(facts);
    std::filesystem::remove(book);
    auto app = std::make_unique<ui::AppState>();
    ui::bind_app_state(app.get());
    struct Restore {
        std::filesystem::path map, list, facts, book;
        ~Restore() {
            std::error_code ec;
            ui::bind_app_state(nullptr);
            db::close();
            cmap::clear();
            std::filesystem::remove(map, ec);
            std::filesystem::remove(list, ec);
            std::filesystem::remove(facts, ec);
            std::filesystem::remove(book, ec);
        }
    } restore{map, list, facts, book};
    load_dat_file(app->data_gw2, dat_path);
    std::string error;
    if (!db::open(std::filesystem::path(index_path).wstring(), error)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + error);
    db::bind_archive(db::archive_identity_of(app->data_gw2).to_string());
    if (!db::usable_for_archive(nullptr)) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not for this Gw2.dat");
    app->dat_loaded = app->index_loaded = true;

    {
        shell::NpcTool t(nullptr);
        t.start();
        CHECK(pump_until([&] { return !t.busy() && !t.groups().empty(); }, 300000));
        real_names_uses_and_voices(t);
    }
    {   // only the book is gone, as after an update of this program: it is read again, and the facts stand
        CHECK(std::filesystem::remove(book));
        const auto written = std::filesystem::last_write_time(facts);
        shell::NpcTool t(nullptr);
        t.start();
        CHECK(pump_until([&] { return !t.busy() && !t.groups().empty() && !t.reading(); }, 300000));
        CHECK(std::filesystem::exists(book));
        CHECK(std::filesystem::last_write_time(facts) == written);
        real_creature_pages(t);
    }
    {   // the second time everything comes from the caches
        shell::NpcTool t(nullptr);
        const DWORD start = GetTickCount();
        DWORD listed = 0;
        double held = ms_of([&] { t.start(); });   // the longest the window could not move
        while (GetTickCount() - start < 180000 && (t.busy() || t.reading() || t.groups().empty())) {
            if (!listed && !t.groups().empty()) listed = GetTickCount() - start;
            held = std::max(held, ms_of([] {
                                MSG m;
                                if (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
                            }));
            Sleep(1);
        }
        CHECK(!t.reading() && !t.groups().empty());
        std::fprintf(stderr, "  opened from the caches: the list after %lu ms, names and lines after %lu ms; the window held for %.0f ms at most\n",
                     listed, GetTickCount() - start, held);
    }
    while (ui::content_map_worker_running()) Sleep(5);

    std::optional<npc::Catalogue> cat;
    const double read_ms = ms_of([&] { cat = npc::load(list, db::bound_archive()); });
    CHECK(cat.has_value());
    if (!cat) return;
    const auto skill = [](uint32_t id) { return ui::content_name_copy(64, id).value_or(std::string()); };
    std::fprintf(stderr, "  the classic list: read in %.0f ms, listed in %.1f ms, searched for \"queen\" in %.1f ms\n", read_ms,
                 ms_of([&] { npc::group_creatures(*cat, "", skill); }), ms_of([&] { npc::group_creatures(*cat, "queen", skill); }));
    size_t skins = 0, models = 0, holders = 0;
    std::set<uint32_t> without, files;   // skins; the files taken for models
    for (const npc::NpcRecord& n : cat->npcs) {
        bool any = false;
        for (const npc::Weapon& w : n.weapons) {
            if (!w.skin) continue;
            ++skins;
            if (w.model) ++models, any = true, files.insert(w.model);
            else without.insert(w.skin);
        }
        holders += any;
    }
    std::fprintf(stderr, "  %zu weapons with a skin, %zu with a model, on %zu NPCs; %zu skins without one\n", skins, models,
                 holders, without.size());
    CHECK(models > 15000);
    CHECK(!without.empty() && without.size() < 100);
    CHECK(without.contains(3272) && without.contains(3308));   // only an icon
    size_t not_models = 0;
    for (uint32_t fid : files) not_models += db::lookup(get_by_base_id(app->data_gw2, fid)).container != "MODL";
    CHECK_EQ(not_models, size_t(0));
    for (uint32_t skin : without)   // every one of them holds files that are known, and none is a model
        for (uint32_t fid : cmap::resolve_all(cmap::CONTENT_TYPE_SKIN, skin)) {
            const uint32_t b = get_by_base_id(app->data_gw2, fid);
            CHECK(b == 0 || db::lookup(b).container != "MODL");
        }
}

// A new filter moves rows; the creature and the NPC selected stay selected at their new
// rows, the view stays on them (castlemist::ui::anchor), and an entry the filter dropped
// gives way to the first row at the top.
CM_TEST(shell_npc, a_filter_keeps_the_selection_and_the_view_on_their_entries) {
    shell::NpcTool t(nullptr);
    anchor::View creature_view{26, 26, 52}, npc_view{0, 26, 104};
    int asked[2] = {0, 0};
    t.view_of = [&](shell::NpcTool::List l) {
        ++asked[l];
        return l == shell::NpcTool::Creatures ? creature_view : npc_view;
    };
    t.set_catalogue(small_catalogue());
    const int wolf = group_row(t, "model 200");
    CHECK(wolf > 0);
    t.select_group(wolf);
    t.select_npc(1, true);
    CHECK(t.current() && t.current()->id == 5);
    const uint32_t wolf_key = t.groups()[static_cast<size_t>(wolf)].key;

    const std::vector<uint32_t> before = group_keys(t);
    asked[0] = asked[1] = 0;
    t.set_filter("5");   // NPC 5 alone matches: its creature moves to the first row
    CHECK(asked[0] > 0 && asked[1] > 0);
    CHECK_EQ(t.groups().size(), size_t(2));   // "All bodies" and it
    CHECK_EQ(t.group(), 1);
    CHECK_EQ(t.groups()[1].key, wolf_key);
    CHECK(t.current() && t.current()->id == 5);
    const anchor::Result want = anchor::reanchor(before, group_keys(t), wolf_key, creature_view);
    CHECK_EQ(want.selected_row, 1);
    CHECK_EQ(t.scroll(shell::NpcTool::Creatures), want.scroll);

    t.set_filter("");    // everything back: the same creature and NPC, wherever they are now
    CHECK_EQ(t.groups().size(), size_t(5));
    CHECK_EQ(t.group(), group_row(t, "model 200"));
    CHECK(t.current() && t.current()->id == 5);
    CHECK_EQ(t.npc(), 1);

    t.set_filter("norn");   // the selected creature is gone: the first one, from the top
    CHECK_EQ(t.groups().size(), size_t(2));
    CHECK_EQ(t.group(), 0);
    CHECK_EQ(t.scroll(shell::NpcTool::Creatures), int64_t(0));
    CHECK_EQ(t.scroll(shell::NpcTool::Npcs_), int64_t(0));
    CHECK(t.current() && t.current()->id == 6);
}

// A click previews at once; the keyboard's selection rests kRestMs first, and only the
// entry it rests on is loaded.
CM_TEST(shell_npc, the_preview_waits_for_the_selection_to_rest) {
    shell::NpcTool t(nullptr);
    int previews = 0;
    t.on_change = [&](unsigned c) {
        if (c & shell::NpcTool::Preview) ++previews;
    };
    t.set_catalogue(small_catalogue());
    CHECK_EQ(t.preview_id(), uint32_t(0));   // the first row was selected by the list, not opened yet
    t.select_npc(1, true);
    CHECK_EQ(t.preview_id(), uint32_t(2));
    CHECK(!t.preview_busy());                // no 3D view in this test: nothing to wait for
    CHECK(t.preview_note().find("No preview") == 0);

    const int before = previews;
    const DWORD start = GetTickCount();
    t.select_npc(2, false);
    t.select_npc(0, false);
    t.select_npc(2, false);
    CHECK_EQ(t.preview_id(), uint32_t(2));   // still the entry on show
    CHECK_EQ(previews, before);
    CHECK(pump_until([&] { return t.preview_id() == 3; }, 3000));
    CHECK(GetTickCount() - start >= shell::NpcTool::kRestMs - 20);
    CHECK_EQ(previews, before + 1);          // one load, for the entry the keys rested on

    // An NPC with neither a body file nor a look says so, and Export says what it needs.
    t.select_group(group_row(t, "(no body)"));
    t.select_npc(0, true);
    CHECK_EQ(t.preview_note(), std::string("This NPC has no body model."));
    t.open_model();
    CHECK_EQ(t.status(), std::string("This NPC has no body model."));
    CHECK(t.export_blocker().find("Open Gw2.dat first") == 0);
}

// ---- the key manager and the Ripper ----------------------------------------------------

// Add, rename and remove through the app's key store, in a scratch folder. The key itself
// only ever stands in the native field.
CM_TEST(shell_character, the_key_manager_edits_the_store) {
    ScratchKeys scratch;
    const HWND parent = hidden_window();
    CHECK(parent != nullptr);
    CHECK(shell::KeysTool::prepare(nullptr));
    {
        shell::KeysTool keys(parent);
        int stored = 0;
        keys.on_keys_changed = [&] { ++stored; };
        CHECK(keys.field() != nullptr);
        CHECK(keys.names().empty());
        keys.save();
        CHECK_EQ(keys.message(), std::string("Enter both a name and an API key."));
        keys.set_name("  Main  ");
        keys.set_field_text(L"  NOT-A-REAL-KEY-0001 ");
        keys.save();
        CHECK_EQ(stored, 1);
        CHECK_EQ(keys.names().size(), size_t(1));
        CHECK_EQ(keys.names()[0], std::string("Main"));
        CHECK_EQ(keys.selected(), 0);

        keys.set_name("Alt");
        keys.rename();
        CHECK_EQ(keys.names()[0], std::string("Alt"));
        CHECK_EQ(stored, 2);

        keys.remove();                        // asks first
        CHECK_EQ(keys.names().size(), size_t(1));
        CHECK(keys.message().find("Remove the key \"Alt\"?") == 0);
        keys.remove();
        CHECK(keys.names().empty());
        CHECK_EQ(stored, 3);
        CHECK_EQ(GetWindowTextLengthW(keys.field()), 0);
    }
    DestroyWindow(parent);
}

// The whole flow on the fixture account: the key from the store, the characters, one
// character's pieces and tabs, the look editor's state, and the options the exports and
// the preview share.
CM_TEST(shell_character, a_fixture_account_is_ripped_without_going_online) {
    ScratchKeys scratch;
    const HWND parent = hidden_window();
    CHECK(shell::KeysTool::prepare(nullptr));
    {
        shell::KeysTool keys(parent);
        keys.set_name("Fixture");
        keys.set_field_text(L"NOT-A-REAL-KEY-0002");
        keys.save();
        CHECK_EQ(keys.names().size(), size_t(1));
    }
    shell::use_ripper_fixture(CM_TEST_DATA_DIR "/character");
    {
        shell::RipperTool t(nullptr);
        unsigned seen = 0;
        t.on_change = [&](unsigned c) { seen |= c; };
        t.start(nullptr);
        CHECK_EQ(t.keys().size(), size_t(1));
        CHECK_EQ(t.key(), 0);
        CHECK(!t.has_character());
        CHECK_EQ(t.export_blocker(), std::string("Fetch a character first."));

        t.fetch_characters();
        CHECK(t.busy());
        CHECK(pump_until([&] { return !t.busy(); }));
        const auto& names = t.characters();
        const auto it = std::find(names.begin(), names.end(), std::string("Test Character"));
        CHECK(it != names.end());
        CHECK(t.status().find("characters - pick one.") != std::string::npos);

        t.select_character(static_cast<int>(it - names.begin()));
        CHECK(pump_until([&] { return !t.busy(); }));
        CHECK(t.has_character());
        CHECK(t.title().find("Test Character - ") == 0);
        CHECK(!t.pieces().empty());
        CHECK(!t.tabs().empty());
        CHECK(t.tab() >= 0);
        CHECK(t.status().find("Content map not built") != std::string::npos);   // no archive here
        CHECK((seen & shell::RipperTool::Pieces) && (seen & shell::RipperTool::Look) && (seen & shell::RipperTool::Preview));
        CHECK(t.preview_note().find("No preview") == 0);   // no 3D view in this test
        CHECK(t.export_blocker().find("Open Gw2.dat first") == 0);
        CHECK(t.file_name() == L"Test Character");

        // The View page: armor off leaves the preview's manifest only; the export's keeps it.
        const size_t worn = t.preview_manifest().pieces.size();
        seen = 0;
        t.set_armor_shown(2, false);
        CHECK(seen & shell::RipperTool::View);
        CHECK_EQ(t.preview_manifest().pieces.size(), worn - 1);
        CHECK_EQ(t.pieces().size(), worn);
        t.set_all_armor(true);
        CHECK_EQ(t.preview_manifest().pieces.size(), worn);
        castlemist::ui::preview::Light light;
        light.brightness = 2.0f;
        t.set_light(light);
        CHECK_EQ(t.light().brightness, 2.0f);
        t.play_clip(5);   // no clips here: stays at rest
        CHECK(t.pose().kind == castlemist::ui::preview::Pose::Kind::Bind);

        // The look editor: what is on show is what the exports and the preview are given.
        CHECK(!t.look_dirty());
        CHECK_EQ(t.colours().size(), size_t(shell::RipperTool::kColours));
        CHECK_EQ(t.physiques().front(), std::string("Not set"));
        t.set_look_tab(shell::RipperTool::kFaceDetailsTab);
        CHECK_EQ(t.look_tab(), shell::RipperTool::kFaceDetailsTab);
        CHECK(t.face_sliders().empty());   // they are the game's: none without its data
        t.set_face_slider(0, 80);          // and nothing to move
        CHECK(t.assembly_options(false).face_sliders.empty());
        t.set_glow(40);
        CHECK_EQ(t.glow_percent(), 40);
        CHECK(!t.glow_note().empty());                       // no colours here: the slider says why
        CHECK(t.look_dirty());
        CHECK(t.status().find("Save look to keep it.") != std::string::npos);
        const auto character = t.assembly_options(false), avatar = t.assembly_options(true);
        CHECK(character.weapons == castlemist::ripper::WeaponPlacement::Stowed);
        CHECK(avatar.weapons == castlemist::ripper::WeaponPlacement::None);
        CHECK_EQ(character.face, avatar.face);
        CHECK_EQ(character.hair, avatar.hair);
        CHECK(!character.research && !character.vrchat);   // nothing the classic exports do not set
        CHECK(!t.hide_covered() && !character.hide_covered_body);   // the whole body unless asked
        t.set_hide_covered(true);
        CHECK(t.hide_covered() && t.assembly_options(false).hide_covered_body);
    }
    shell::set_ripper_http({});
    DestroyWindow(parent);
}

// The picture leaves out what armor covers; the parts list says what the file does with it.
CM_TEST(shell_character, the_parts_list_says_what_the_file_holds) {
    castlemist::ripper::AssemblyPart chest;
    chest.name = "body chest";
    chest.status = "hidden";
    chest.reason = "under the Coat";
    chest.covered_by = {"Coat"};
    shell::RipperTool::PartRow row = shell::RipperTool::part_row(chest, false);
    CHECK_EQ(row.status, std::string("used"));
    CHECK_EQ(row.reason, std::string("in the file; the picture hides it under the Coat"));
    row = shell::RipperTool::part_row(chest, true);   // "Hide body under armor": out of both
    CHECK_EQ(row.status, std::string("hidden"));
    CHECK_EQ(row.reason, std::string("under the Coat"));

    castlemist::ripper::AssemblyPart gloves;   // a piece another piece hides is in neither
    gloves.name = "Gloves";
    gloves.status = "hidden";
    CHECK_EQ(shell::RipperTool::part_row(gloves, false).status, std::string("hidden"));
}

// ---- the preview surface ---------------------------------------------------------------

// A composed model comes with the default bounds (a unit sphere at the origin), which
// would put the preview's camera inside it: the bounds are taken from its vertices. A
// model whose sphere already holds it keeps its own.
CM_TEST(model_surface, a_model_without_bounds_gets_them_from_its_vertices) {
    ModelPreview model;
    ModelMeshCPU mesh;
    const float pts[4][3] = {{-16, -6, -78}, {16, 7, 0}, {0, 0, -40}, {3, -2, -10}};
    for (const auto& p : pts) {
        GVertex v{};
        v.px = p[0];
        v.py = p[1];
        v.pz = p[2];
        mesh.vertices.push_back(v);
    }
    model.meshes.push_back(mesh);
    CHECK(castlemist::ui::fit_model_bounds(model));
    CHECK(std::fabs(model.center[0] - 0.0f) < 1e-4f);
    CHECK(std::fabs(model.center[1] - 0.5f) < 1e-4f);
    CHECK(std::fabs(model.center[2] + 39.0f) < 1e-4f);
    CHECK(std::fabs(model.radius - 0.5f * std::sqrt(32.0f * 32 + 13.0f * 13 + 78.0f * 78)) < 1e-3f);
    const float radius = model.radius;
    CHECK(!castlemist::ui::fit_model_bounds(model));      // its sphere holds it now
    CHECK_EQ(model.radius, radius);

    ModelPreview read;                                     // as read from the archive: bounds of its own
    read.meshes.push_back(mesh);
    read.center[2] = -39.0f;
    read.radius = 60.0f;
    CHECK(!castlemist::ui::fit_model_bounds(read));
    CHECK_EQ(read.radius, 60.0f);

    ModelPreview empty;
    CHECK(!castlemist::ui::fit_model_bounds(empty));
    CHECK_EQ(empty.radius, 1.0f);
}

// Play left on with a clip that moves nothing paints no frames; one that does paints on.
CM_TEST(model_surface, repaints_only_while_something_moves) {
    const HWND parent = hidden_window();
    std::unique_ptr<castlemist::ui::ModelSurface> s = castlemist::ui::ModelSurface::create(parent);
    if (!s) {
        DestroyWindow(parent);
        SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    }
    auto model = std::make_shared<ModelPreview>();
    ModelMeshCPU mesh;
    mesh.vertices.resize(3);
    mesh.vertices[1].px = mesh.vertices[2].py = 1.0f;
    mesh.indices = {0, 1, 2};
    mesh.vertexCount = 3;
    mesh.visBone = 7;
    model->meshes.push_back(std::move(mesh));
    model->radius = 1.5f;
    castlemist::granny::Anim still, blink;
    still.name = "still";
    blink.name = "blink";
    still.valid = blink.valid = true;
    still.duration = blink.duration = 60.0f;
    model->animClips = {still, blink};
    model->animClipVis = {{}, {{7, {0.5f, 30.0f}}}};
    s->set_model(model);
    ShowWindow(parent, SW_SHOWNOACTIVATE);
    s->place(RECT{10, 10, 210, 160});
    const auto frames_in = [&](DWORD ms) {
        UpdateWindow(s->window());
        const unsigned long long before = s->frames();
        const ULONGLONG end = GetTickCount64() + ms;
        MSG m;
        while (GetTickCount64() < end) {
            while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Sleep(1);
        }
        return s->frames() - before;
    };
    s->play_clip(0);
    const unsigned long long idle = frames_in(500);
    s->play_clip(1);
    const unsigned long long moving = frames_in(500);
    s->play_clip(0);   // and it stops again
    const unsigned long long after = frames_in(500);
    std::printf("  frames in 0.5 s: %llu still, %llu moving, %llu still again\n", idle, moving, after);
    CHECK(idle <= 1);
    CHECK(moving >= 8);
    CHECK(after <= 1);
    s->hide();
    s.reset();
    DestroyWindow(parent);
}

// A surface draws its model on its own view of the renderer and leaves the main view alone.
CM_TEST(model_surface, draws_on_a_view_of_its_own) {
    namespace r = castlemist::render;
    const HWND parent = hidden_window();
    CHECK(parent != nullptr);
    std::unique_ptr<castlemist::ui::ModelSurface> s = castlemist::ui::ModelSurface::create(parent);
    if (!s) {
        DestroyWindow(parent);
        SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    }
    CHECK(r::current_view() == nullptr);
    CHECK_EQ(r::submesh_count(), 0);
    CHECK(!s->has_model());
    CHECK(!s->shader_available());

    auto model = std::make_shared<ModelPreview>();
    ModelMeshCPU mesh;
    const float xy[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (const auto& p : xy) {
        GVertex v{};
        v.px = p[0];
        v.py = p[1];
        v.nz = -1.0f;
        mesh.vertices.push_back(v);
    }
    mesh.indices = {0, 1, 2, 0, 2, 3};
    mesh.vertexCount = 4;
    model->meshes.push_back(std::move(mesh));
    model->radius = 1.5f;
    s->set_model(model);
    CHECK(s->has_model());
    CHECK_EQ(s->stats().meshes, 1);
    CHECK_EQ(s->stats().triangles, 2);
    CHECK_EQ(r::submesh_count(), 0);          // the main view has no model: the surface's is its own
    CHECK(r::current_view() == nullptr);

    s->set_mode(castlemist::ui::ModelSurface::Mode::Wireframe);
    CHECK(s->mode() == castlemist::ui::ModelSurface::Mode::Wireframe);
    s->set_mode(castlemist::ui::ModelSurface::Mode::Shader);   // no game materials: refused
    CHECK(s->mode() == castlemist::ui::ModelSurface::Mode::Wireframe);
    s->set_grid(false);
    CHECK(!s->grid());
    CHECK(r::show_grid());                    // the main view's grid is as it was
    CHECK_EQ(s->clip_count(), 0);

    ShowWindow(parent, SW_SHOWNOACTIVATE);
    s->place(RECT{10, 10, 210, 160});
    UpdateWindow(s->window());
    CHECK(s->frames() > 0);
    RECT on_screen{};
    const std::filesystem::path bmp =
        std::filesystem::temp_directory_path() / ("cm_test_surface_" + std::to_string(GetCurrentProcessId()) + ".bmp");
    CHECK(s->save_frame(bmp.string(), on_screen));
    CHECK_EQ(on_screen.right - on_screen.left, LONG(200));
    CHECK(std::filesystem::exists(bmp) && std::filesystem::file_size(bmp) > 54);
    std::error_code ec;
    std::filesystem::remove(bmp, ec);
    s->hide();
    s.reset();
    CHECK(r::current_view() == nullptr);
    DestroyWindow(parent);
}

// Blend shapes are drawn: at their default weights as a model comes, and as they are mixed anew.
CM_TEST(model_surface, draws_blend_shapes_and_their_new_mix) {
    const HWND parent = hidden_window();
    CHECK(parent != nullptr);
    std::unique_ptr<castlemist::ui::ModelSurface> s = castlemist::ui::ModelSurface::create(parent);
    if (!s) {
        DestroyWindow(parent);
        SKIP_NO_DEVICE("no D3D11 device for the preview surface");
    }
    ShowWindow(parent, SW_SHOWNOACTIVATE);
    s->place(RECT{0, 0, 200, 200});
    s->set_grid(false);
    const auto frame = [&] {
        InvalidateRect(s->window(), nullptr, FALSE);
        UpdateWindow(s->window());
        RECT at{};
        const std::filesystem::path bmp =
            std::filesystem::temp_directory_path() / ("cm_test_shapes_" + std::to_string(GetCurrentProcessId()) + ".bmp");
        CHECK(s->save_frame(bmp.string(), at));
        std::string bytes;
        {
            std::ifstream f(bmp, std::ios::binary);
            bytes.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
        }
        std::error_code ec;
        std::filesystem::remove(bmp, ec);
        CHECK(bytes.size() > 54);
        return bytes;
    };
    // Two squares side by side, facing the preview's camera; the second one grows with its shape.
    const auto model = [](float weight) {
        auto m = std::make_shared<ModelPreview>();
        for (const float x0 : {-2.0f, 1.0f}) {
            ModelMeshCPU mesh;
            for (const auto& p : {std::pair{0.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}}) {
                GVertex v{};
                v.px = x0 + p.first;
                v.pz = p.second;
                v.ny = -1.0f;
                mesh.vertices.push_back(v);
            }
            mesh.indices = {0, 1, 2, 0, 2, 3, 2, 1, 0, 3, 2, 0};
            m->meshes.push_back(std::move(mesh));
        }
        m->meshes[1].morphs.push_back(MorphTargetCPU{"Tall+", {0, 0, -1, 0, 0, -1, 0, 0, 1, 0, 0, 1}, weight});
        m->radius = 3.0f;
        return m;
    };
    s->set_model(model(0.0f));
    const std::string low = frame();
    CHECK(low == frame());
    const auto shown = model(1.0f);
    s->set_model(shown, true);
    const std::string tall = frame();
    CHECK(low != tall);

    // The same two pictures from new vertices for the one mesh; twice, as a drag goes on.
    using Mesh = castlemist::ui::ModelSurface::MeshVertices;
    const std::vector<float> none{0.0f}, half{0.5f}, full{1.0f};
    CHECK(s->update_vertices({Mesh{1, shaped_vertices(shown->meshes[1], &none)}}));
    CHECK(frame() == low);
    CHECK(s->update_vertices({Mesh{1, shaped_vertices(shown->meshes[1], &half)}}));
    const std::string mid = frame();
    CHECK(mid != low && mid != tall);
    CHECK(s->update_vertices({Mesh{1, shaped_vertices(shown->meshes[1], &full)}}));
    CHECK(frame() == tall);
    // What does not fit the model on show changes nothing.
    CHECK(!s->update_vertices({Mesh{2, {}}}));
    CHECK(!s->update_vertices({Mesh{1, std::vector<GVertex>(3)}}));
    CHECK(frame() == tall);
    s->set_model(nullptr);
    CHECK(!s->update_vertices({}));
    s.reset();
    DestroyWindow(parent);
}
