/// @file
/// @brief Another Gw2.dat while Castlemist is open, and back again: the index of the open archive
///        is the one in use, and an open tool shows the open archive (detail/background_open.h,
///        ToolWorker::on_archive).

#include "test_framework.h"
#include "small_archive_fixture.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_world_map.h"
#include "detail/app_state.h"
#include "detail/background_open.h"
#include "detail/tool_worker.h"

#include <sqlite3.h>

#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ui = castlemist::ui;
namespace sh = castlemist::ui::shell;
namespace db = castlemist::db;
namespace npc = castlemist::npc;

namespace {

/// The app without windows, as the browser shell runs it, with nobody at work on the index's dates.
struct App {
    std::unique_ptr<ui::AppState> state = std::make_unique<ui::AppState>();
    App() {
        ui::bind_app_state(state.get());
        state->embedded = true;
        ui::finish_asset_ages_on_shutdown();   // for good: no test needs the dates of an index
    }
    ~App() {
        ui::settle_background_reads();
        db::close();
        db::bind_archive({});
        ui::bind_app_state(nullptr);
    }
    ui::AppState* operator->() const { return state.get(); }
};

/// File > Open, to its end.
void open(const std::string& path) {
    Gw2Dat fresh;
    load_dat_file(fresh, path);
    ui::install_loaded_dat(nullptr, std::move(fresh), std::filesystem::path(path).c_str());
    ui::settle_background_reads();
}

std::string revision_of(const std::string& path) {
    Gw2Dat dat;
    load_dat_file(dat, path);
    return db::archive_identity_of(dat).to_string();
}

const std::vector<small_archive::Bytes>& three_files() {
    static const std::vector<small_archive::Bytes> files(3, small_archive::Bytes(100, 7));
    return files;
}

/// A complete index of the archive at a path.
struct Index {
    std::filesystem::path path;
    explicit Index(const char* name)
        : path(std::filesystem::temp_directory_path() / (std::string("cm_again_") + name + "_" + std::to_string(GetCurrentProcessId()) + ".db")) {}
    ~Index() {
        db::close();
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    Index(const Index&) = delete;
    Index& operator=(const Index&) = delete;
    void write(const std::string& dat) const {
        std::filesystem::remove(path);
        const std::string sql =
            "CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT);"
            "CREATE TABLE entries (base_id INTEGER PRIMARY KEY, type TEXT, container TEXT, error TEXT, magic TEXT,"
            " size INTEGER, size_stripped INTEGER, size_final INTEGER, uncompressed_size INTEGER, comp_flag INTEGER,"
            " actually_compressed INTEGER);"
            "CREATE TABLE file_ids (file_id INTEGER, base_id INTEGER);"
            "CREATE TABLE chunks (base_id INTEGER, seq INTEGER, fourcc TEXT, version INTEGER, struct_variant TEXT);"
            "INSERT INTO entries VALUES (4,'text','','','',100,100,100,100,0,0);"
            "INSERT INTO meta VALUES ('schema_version','" + std::string(db::kIndexSchemaVersion) + "'),('generation_state','complete'),('generation_id','made-up'),('archive_revision','" +
            revision_of(dat) + "'),('dat_path','" + dat + "');";
        sqlite3* h = nullptr;
        CHECK_EQ(sqlite3_open(path.string().c_str(), &h), SQLITE_OK);
        CHECK_EQ(sqlite3_exec(h, sql.c_str(), nullptr, nullptr, nullptr), SQLITE_OK);
        sqlite3_close(h);
    }
};

/// Runs this thread's messages until @p done; false after 60 s.
bool until(const std::function<bool()>& done) {
    for (const ULONGLONG start = GetTickCount64();;) {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        if (done()) return true;
        if (GetTickCount64() - start > 60000) return false;
        Sleep(5);
    }
}
void messages() {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
}

} // namespace

CM_TEST(archive_again, the_index_comes_back_with_its_archive) {
    App app;
    const small_archive::File first("again_first"), second("again_second");
    first.write(small_archive::archive(three_files(), 1000), 60);
    second.write(small_archive::archive(three_files(), 5000), 60);
    const Index index("of_first");
    index.write(first.name());

    open(first.name());
    CHECK(ui::load_index_path(nullptr, index.path.c_str()));
    CHECK(app->index_loaded);
    open(second.name());
    CHECK_FALSE(app->index_loaded);
    CHECK_FALSE(db::is_open());
    open(first.name());
    CHECK(app->index_loaded);
    CHECK(db::usable_for_archive());
    CHECK(std::filesystem::path(db::path()) == index.path);

    // Another program replaces the file: nobody opens it until that is over.
    ui::hold_index(true);
    open(second.name());
    open(first.name());
    CHECK_FALSE(db::is_open());
    ui::hold_index(false);
    ui::open_index_of_archive(nullptr);
    ui::settle_background_reads();
    CHECK(app->index_loaded);
}

CM_TEST(archive_again, each_archive_has_its_own_index) {
    App app;
    const small_archive::File first("again_one"), second("again_two");
    first.write(small_archive::archive(three_files(), 1000), 60);
    second.write(small_archive::archive(three_files(), 5000), 60);
    const Index one("one"), two("two");
    one.write(first.name());
    two.write(second.name());
    open(first.name());
    CHECK(ui::load_index_path(nullptr, one.path.c_str()));
    open(second.name());
    CHECK(ui::load_index_path(nullptr, two.path.c_str()));
    for (int round = 0; round < 2; ++round) {
        open(first.name());
        CHECK(app->index_loaded && std::filesystem::path(db::path()) == one.path);
        open(second.name());
        CHECK(app->index_loaded && std::filesystem::path(db::path()) == two.path);
    }
    // Opened quickly one after the other: the last one counts.
    for (const std::string& path : {first.name(), second.name(), first.name()}) {
        Gw2Dat fresh;
        load_dat_file(fresh, path);
        ui::install_loaded_dat(nullptr, std::move(fresh), std::filesystem::path(path).c_str());
    }
    ui::settle_background_reads();
    CHECK(app->index_loaded && std::filesystem::path(db::path()) == one.path);
}

CM_TEST(archive_again, the_game_changed_its_file) {
    App app;
    const small_archive::File file("again_updated"), other("again_other");
    file.write(small_archive::archive(three_files(), 1000), 60);
    other.write(small_archive::archive(three_files(), 5000), 60);
    const Index index("of_updated"), others("of_other");
    index.write(file.name());
    others.write(other.name());
    open(file.name());
    CHECK(ui::load_index_path(nullptr, index.path.c_str()));

    // The same file opened again, with nothing changed: its index stays.
    open(file.name());
    CHECK(app->index_loaded);

    // The same path, other tables: this index does not answer for it.
    file.write(small_archive::archive(three_files(), 2000), 30);
    open(file.name());
    CHECK_FALSE(app->index_loaded);
    CHECK(std::filesystem::path(app->rejected_index_path) == index.path);

    // By way of another archive with an index of its own, "Update the index" still means this one.
    open(other.name());
    CHECK(ui::load_index_path(nullptr, others.path.c_str()));
    open(file.name());
    CHECK_FALSE(app->index_loaded);
    CHECK(std::filesystem::path(app->rejected_index_path) == index.path);
    CHECK_FALSE(app->rejected_index_reason.empty());

    // The index was brought up to date (gw2index, say): it is in use at the next open.
    index.write(file.name());
    open(file.name());
    CHECK(app->index_loaded);
    CHECK(app->rejected_index_path.empty());
}

CM_TEST(archive_again, a_tool_hears_of_the_archive_and_of_its_index) {
    App app;
    const small_archive::File first("again_heard"), second("again_heard_too");
    first.write(small_archive::archive(three_files(), 1000), 60);
    second.write(small_archive::archive(three_files(), 5000), 60);
    const Index index("of_heard");
    index.write(first.name());
    open(first.name());
    ui::ToolWorker tool;
    std::vector<bool> heard;
    tool.on_archive = [&](bool another) { heard.push_back(another); };
    ui::tell_archive_now();
    messages();
    CHECK(heard.empty());   // nothing changed
    CHECK(ui::load_index_path(nullptr, index.path.c_str()));
    messages();
    CHECK(heard == std::vector<bool>{false});
    heard.clear();
    open(second.name());
    messages();
    CHECK(heard == std::vector<bool>{true});
    heard.clear();
    open(first.name());   // its index is there before the message is read
    messages();
    CHECK(heard == std::vector<bool>{true});
    CHECK(ui::archive_now().index != 0);
}

CM_TEST(archive_again, the_npc_window_starts_over_and_keeps_what_was_picked) {
    App app;
    const small_archive::File first("again_npc"), second("again_npc_too");
    first.write(small_archive::archive(three_files(), 1000), 60);
    second.write(small_archive::archive(three_files(), 5000), 60);
    open(first.name());
    const auto creatures = [] {
        npc::Catalogue c;
        for (const uint32_t id : {10u, 20u, 30u, 40u}) {
            npc::NpcRecord n;
            n.id = id;
            n.model = id < 30 ? 100 : 200;
            n.race = "bear";
            n.codename = "b" + std::to_string(id);
            c.npcs.push_back(n);
        }
        return c;
    };
    sh::NpcTool t(nullptr);
    t.set_catalogue(creatures());
    t.set_filter("bear");
    CHECK_EQ(t.npc_count(), size_t(4));
    t.select_npc(2, true);
    CHECK(t.current() != nullptr);
    const uint32_t picked = t.current()->id;

    open(second.name());
    messages();
    CHECK_EQ(t.npc_count(), size_t(0));   // nothing of the other archive
    CHECK(t.current() == nullptr);
    CHECK_EQ(t.typed(), std::string("bear"));
    CHECK_FALSE(t.status().empty());

    open(first.name());
    messages();
    int shown = -1;
    t.on_shown = [&](int row) { shown = row; };
    t.set_catalogue(creatures());   // as the read of it ends
    CHECK_EQ(t.npc_count(), size_t(4));
    CHECK(t.current() && t.current()->id == picked);
    CHECK_EQ(shown, t.npc());
}

CM_TEST(archive_again, the_world_map_reads_the_archive_that_is_open) {
    const small_archive::File small("again_world");
    small.write(small_archive::archive(three_files(), 1000), 60);
    std::string path;
    uint64_t archive = 0;
    sh::WorldMapTool::Host host;
    host.dat_path = [&] { return path; };
    host.archive = [&] { return archive; };
    host.picture = [](Gw2Dat&, uint32_t, int) { return sh::WorldMapTool::Picture(); };
    host.tile = [](std::vector<uint8_t>&&) -> std::shared_ptr<void> { return std::make_shared<int>(0); };
    sh::WorldMapTool tool(host);
    unsigned changed = 0;
    tool.on_change = [&](unsigned c) { changed |= c; };
    const auto wait = [&] {
        for (int i = 0; i < 6000; ++i) {
            tool.tick();
            if (!tool.reading()) return true;
            Sleep(10);
        }
        return false;
    };
    tool.resize(800, 600, 1);
    tool.start();
    CHECK_EQ(tool.status(), std::string("Open Gw2.dat first: the world map comes from it."));

    path = small.name();
    archive = 1;
    CHECK(wait());
    CHECK((changed & sh::WorldMapTool::Archive) != 0);
    CHECK(tool.map() == nullptr);   // there is no world in it
    CHECK_FALSE(tool.status().empty());
    CHECK(tool.status().find("Open Gw2.dat first") == std::string::npos);
    changed = 0;
    CHECK(wait());
    CHECK((changed & sh::WorldMapTool::Archive) == 0);   // once

    // With the game's own file: away and back, to the same spot, the search still there.
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* game = std::getenv("GW2_TEST_DAT");
    if (!game || !std::filesystem::exists(game)) SKIP_NO_DATA("set GW2_TEST_DAT");
    path = game;
    archive = 2;
    CHECK(wait());
    CHECK(tool.map() != nullptr);
    CHECK(tool.floor() >= 0 && !tool.worlds().empty());
    const auto& floors = tool.worlds()[0].floors;
    CHECK(floors.size() > 2);
    tool.pick_floor(static_cast<int>(floors[1].index));
    tool.look_at(40000, 30000, 4);
    tool.search("queen");
    CHECK_FALSE(tool.found().empty());
    const int floor = tool.floor();
    const sh::WorldView view = tool.view();
    const size_t found = tool.found().size();

    path = small.name();
    archive = 3;
    CHECK(wait());
    CHECK(tool.map() == nullptr && tool.found().empty() && tool.tiles().empty() && tool.texts().empty() && tool.icons().empty());
    path = game;
    archive = 4;
    CHECK(wait());
    CHECK_EQ(tool.floor(), floor);
    CHECK_NEAR(tool.view().x, view.x, 1e-6);
    CHECK_NEAR(tool.view().y, view.y, 1e-6);
    CHECK_NEAR(tool.view().scale, view.scale, 1e-9);
    CHECK_EQ(tool.found().size(), found);
}
