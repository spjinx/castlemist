/// @file
/// @brief The star of the shell and the model of Tools > Favorites (ui/shell_favorites.h).

#include "test_framework.h"

#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_favorites.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>

namespace fs = std::filesystem;
using namespace castlemist::ui::shell;
using castlemist::character::kFavoritesList;

namespace {

bool pump_until(const std::function<bool()>& done) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::seconds(10)) return false;
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        Sleep(2);
    }
    return true;
}

/// An archive of a few files: base id -> its file ids.
struct Archive {
    uint64_t number = 1;
    std::map<uint32_t, std::vector<uint32_t>> files{{10, {100}}, {11, {101, 5101}}, {12, {}}, {13, {103}}};
    fs::path dir;

    explicit Archive(const char* test) : dir(fs::temp_directory_path() / (std::string("cm_ui_favorites_") + test)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Archive() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    Favorites::Host host() {
        Favorites::Host h;
        h.archive = [this] { return number; };
        h.base_of_file = [this](uint32_t file) {
            for (const auto& [base, ids] : files)
                for (const uint32_t id : ids)
                    if (id == file) return base;
            return 0u;
        };
        h.files_of_base = [this](uint32_t base) { return files.count(base) ? files[base] : std::vector<uint32_t>{}; };
        h.name_of_base = [](uint32_t base) { return base == 10 ? std::string("Dragon") : std::string(); };
        return h;
    }
    Favorites open() { return Favorites(dir / "favorites.json", host()); }
};

}  // namespace

CM_TEST(shell_favorites, a_star_follows_the_file_id_not_the_row) {
    Archive a("ids");
    Favorites f = a.open();
    CHECK_FALSE(f.file_thing(12).has_value());   // without a file id there is nothing to find it by
    int heard = 0;
    const int me = f.listen([&] { ++heard; });
    CHECK_EQ(f.toggle(*f.file_thing(11)), std::string("Added to Favorites."));
    CHECK_EQ(f.toggle(*f.file_thing(10)), std::string("Added to Favorites."));
    CHECK_EQ(heard, 2);
    CHECK(f.starred_file(11));
    CHECK_FALSE(f.starred_file(13));
    CHECK(f.starred("file:101"));
    CHECK((*f.starred_files() == std::vector<uint32_t>{10, 11}));

    // A game update: the rows move, one file is gone.
    a.files = {{20, {101, 6101}}, {11, {777}}};
    a.number = 2;
    CHECK_FALSE(f.starred_file(11));
    CHECK(f.starred_file(20));
    CHECK_EQ(f.starred_elsewhere(), size_t{1});
    CHECK_EQ(f.store().thing("file:100")->name, std::string("Dragon"));   // kept, with its name
    CHECK_EQ(f.toggle(*f.file_thing(20)), std::string("Taken out of Favorites."));
    CHECK_FALSE(f.starred_file(20));
    f.unlisten(me);
    CHECK_EQ(heard, 3);

    a.number = 0;   // no archive: nothing to show, nothing lost
    CHECK(f.starred_files()->empty());
    CHECK_EQ(f.store().lists()[0].keys.size(), size_t{1});
}

CM_TEST(shell_favorites, a_shared_second_id_is_the_same_file) {
    Archive a("second");
    Favorites f = a.open();
    std::string error;
    FavoriteThing t;
    t.kind = "file";
    t.id = 5101;
    CHECK(f.change([&](FavoritesStore& s, std::string& e) { return s.put(kFavoritesList, t, e); }, error));
    CHECK(f.starred_file(11));
    CHECK_EQ(f.toggle(*f.file_thing(11)), std::string("Taken out of Favorites."));   // not starred twice
    CHECK_FALSE(f.starred_file(11));
}

CM_TEST(shell_favorites, the_branch_lists_the_starred_rows_in_the_lists_order) {
    std::vector<CatalogInput> rows(5);
    for (uint32_t i = 0; i < 5; ++i) rows[i].base_id = 10 + i, rows[i].size = 100 - i;
    CHECK_EQ(build_catalog(rows, {}, false)->nodes.size(), size_t{1});
    const auto c = build_catalog(rows, {}, false, castlemist::db::kModelAnimationClueRevision, -1, true);
    CHECK_EQ(c->nodes.size(), size_t{2});
    CHECK_EQ(node_by_path(*c, "Favorites"), 1);
    CHECK(c->nodes[1].special == NodeSpecial::Favorites);
    CHECK_EQ(matching_node(*c, 1, *c), 1);
    const auto order = sort_rows(*c, SortColumn::Size, true, {});
    CHECK((pick_rows(*c, order, {13, 11, 11, 99}) == std::vector<uint32_t>{3, 1}));
    CHECK(pick_rows(*c, order, {}).empty());
    CHECK((filter_rows(*c, pick_rows(*c, order, {13, 11}), 0, "13", 0, {}) == std::vector<uint32_t>{3}));
}

CM_TEST(shell_favorites, kind_words) {
    CHECK_EQ(favorite_kind_word("mount-skin"), std::string("Mount skin"));
    FavoriteThing t;
    t.kind = "mini";
    t.id = 14;
    CHECK_EQ(favorite_number_name(t), std::string("Mini 14"));
}

CM_TEST(shell_favorites, the_window_keeps_orders_and_says_what_is_gone) {
    Archive a("window");
    Favorites f = a.open();
    for (const uint32_t base : {10u, 11u, 13u}) f.toggle(*f.file_thing(base));
    std::string opened;
    FavoritesTool::Host h;
    h.dat_path = [] { return std::string(); };
    h.facts = [](uint32_t base) { return FavoritesTool::FileFacts{base == 10 ? "Model" : "Texture", 1, 2, base != 10, base == 10}; };
    h.open = [&](const FavoriteThing& t, uint32_t base, std::string& why) {
        opened = t.key() + "@" + std::to_string(base);
        why = "no";
        return base != 13;
    };
    FavoritesTool t(f, std::move(h));
    unsigned told = 0;
    t.on_change = [&](unsigned c) { told |= c; };
    t.start();
    CHECK_EQ(t.row_count(), size_t{3});
    CHECK_EQ(t.picked_row(), 0);
    CHECK_EQ(t.row(0).name, std::string("Dragon"));
    CHECK_EQ(t.row(1).name, std::string("File 101"));
    CHECK_EQ(t.row(1).about, std::string("Texture"));
    CHECK_FALSE(t.picked().can_up);
    t.move(1);
    CHECK_EQ(t.picked_row(), 1);
    CHECK_EQ(t.row(1).name, std::string("Dragon"));
    t.open();
    CHECK_EQ(opened, std::string("file:100@10"));
    t.set_note("  big\none ");
    CHECK_EQ(t.row(1).note, std::string("big one"));

    // Collections.
    CHECK(t.create());
    CHECK(t.is_collection());
    CHECK_EQ(t.row_count(), size_t{0});
    const std::string id = t.list();
    CHECK(t.rename("Dragons"));
    CHECK_FALSE(t.rename("favorites"));
    CHECK(t.problem());
    CHECK(t.shared_text(false).empty());
    t.pick_list(kFavoritesList);
    CHECK_FALSE(t.problem());
    CHECK_FALSE(t.remove());   // never the favorites
    t.toggle_in(id);
    CHECK(t.picked().lists.size() == 1 && t.picked().lists[0].in);
    t.pick_list(id);
    CHECK_EQ(t.row_count(), size_t{1});
    const std::string text = t.shared_text(false);
    CHECK(t.add_shared(text));
    CHECK_EQ(t.list_name(), std::string("Dragons (2)"));
    CHECK_FALSE(t.add_shared("nonsense"));
    CHECK(t.problem());
    CHECK_EQ(t.list_name(), std::string("Dragons (2)"));
    CHECK(t.remove());
    CHECK_EQ(t.list(), std::string(kFavoritesList));

    // A star set in the main window shows here.
    told = 0;
    f.toggle(*f.file_thing(13));
    CHECK((told & FavoritesTool::Rows) != 0);
    CHECK_EQ(t.row_count(), size_t{2});
    // An update that takes a file away.
    a.files.erase(10);
    a.number = 2;
    f.read_again();
    CHECK(t.status().find("1 not in your game files") != std::string::npos);
    t.pick(0);
    t.pick(1);
    CHECK(t.picked().any);
    int gone = -1;
    for (size_t i = 0; i < t.row_count(); ++i)
        if (t.row(i).gone) gone = static_cast<int>(i);
    CHECK(gone >= 0);
    t.pick(gone);
    CHECK_FALSE(t.picked().can_open);
    CHECK_EQ(t.picked().row.name, std::string("Dragon"));
    opened.clear();
    t.open();
    CHECK(opened.empty());
    t.take_out();
    CHECK_EQ(t.row_count(), size_t{1});
    CHECK_EQ(t.picked_row(), 0);
    t.take_out();
    CHECK_EQ(t.picked_row(), -1);
    CHECK_FALSE(t.picked().any);
    CHECK_FALSE(t.empty_text().empty());
}

CM_TEST(shell_favorites, a_picture_is_read_as_large_as_it_is_drawn) {
    Archive a("sides");
    Favorites f = a.open();
    std::mutex lock;
    std::vector<std::pair<bool, int>> read;   // a model or not, and how large
    FavoritesTool::Host h;
    h.dat_path = [] { return std::string("none"); };
    h.picture = [&](Gw2Dat*, uint32_t, bool model, int side) {
        const std::lock_guard hold(lock);
        read.push_back({model, side});
        return FavoritesTool::Picture{1, 1, {1, 2, 3, 255}};
    };
    FavoritesTool t(f, std::move(h));
    size_t came = 0;
    t.on_picture = [&](uint32_t file) { came += file == 7; };
    t.start();
    CHECK(!t.picture(7, false, 46));
    CHECK(!t.picture(7, false, 170));   // the one picked is larger than its row
    CHECK(!t.picture(7, true, 46));
    CHECK(pump_until([&] { return came == 3; }));
    CHECK(t.picture(7, false, 46) && t.picture(7, false, 170) && t.picture(7, true, 46));
    std::ranges::sort(read);
    CHECK(read == (std::vector<std::pair<bool, int>>{{false, 46}, {false, 170}, {true, 46}}));
}

CM_TEST(shell_favorites, a_thing_says_where_it_opens) {
    Archive a("homes");
    Favorites f = a.open();
    std::string error;
    FavoriteThing recipe = favorite_thing(favorite::kRecipe, 6074, "Gift of Metal");
    FavoriteThing set = favorite_thing(favorite::kArmorSet, favorite_id_of_words("Draconic"), "Draconic");
    CHECK(f.change([&](FavoritesStore& s, std::string& e) { return s.put(kFavoritesList, recipe, e) && s.put(kFavoritesList, set, e); }, error));
    FavoritesTool::Host h;
    h.dat_path = [] { return std::string(); };
    FavoritesTool t(f, std::move(h));
    t.start();
    CHECK_EQ(t.row_count(), size_t{2});
    for (int i = 0; i < 2; ++i) {
        t.pick(i);
        const std::string line = t.picked().line;
        if (t.row(static_cast<size_t>(i)).name == "Draconic") CHECK_EQ(line, std::string("Armor set  \xC2\xB7  opens in Armor sets"));   // its number says nothing
        else CHECK_EQ(line, std::string("Recipe  \xC2\xB7  number 6074  \xC2\xB7  opens in Recipes"));
    }
}
