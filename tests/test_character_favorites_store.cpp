/// @file
/// @brief Favorites and collections: the file, its limits, and collections from somebody else (favorites_store.h).

#include "test_framework.h"

#include <filesystem>
#include <fstream>
#include <string>

#include "castlemist/character/favorites_store.h"

namespace fs = std::filesystem;
using namespace castlemist::character;

namespace {

struct Place {
    fs::path dir;
    explicit Place(const char* name) : dir(fs::temp_directory_path() / (std::string("cm_favorites_") + name)) {
        fs::remove_all(dir);
        fs::create_directories(dir);
    }
    ~Place() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    fs::path file() const { return dir / "favorites.json"; }
    void text(const std::string& s) const { std::ofstream(file(), std::ios::binary) << s; }
    std::string text() const {
        std::ifstream f(file(), std::ios::binary);
        return {std::istreambuf_iterator<char>(f), {}};
    }
};

FavoriteThing a_file(int64_t id, const std::string& name = "", int64_t base = 0) {
    FavoriteThing t;
    t.kind = kFileKind;
    t.id = id;
    t.name = name;
    t.base = base;
    return t;
}

}  // namespace


CM_TEST(character_favorites_store, star_is_there_after_loading_again) {
    Place p("star");
    FavoritesStore a(p.file());
    std::string error;
    CHECK(a.load(error));
    CHECK(a.lists().size() == 1);
    CHECK(a.put(kFavoritesList, a_file(183215, "Dragon", 99), error));
    CHECK(a.put(kFavoritesList, a_file(183215, "", 120), error));   // twice is once; the hint is the new one

    FavoritesStore b(p.file());
    CHECK(b.load(error));
    CHECK_EQ(b.lists()[0].keys.size(), size_t{1});
    const FavoriteThing* t = b.thing("file:183215");
    CHECK(t != nullptr);
    CHECK_EQ(t->name, std::string("Dragon"));
    CHECK_EQ(t->base, int64_t{120});
    CHECK(b.has(kFavoritesList, "file:183215"));
    CHECK(b.take_out(kFavoritesList, "file:183215", error));
    CHECK(b.thing("file:183215") == nullptr);
    CHECK_FALSE(b.put(kFavoritesList, a_file(0), error));
    CHECK_FALSE(b.put("nolist", a_file(5), error));
}

CM_TEST(character_favorites_store, two_windows_do_not_lose_each_others_stars) {
    Place p("two");
    FavoritesStore a(p.file()), b(p.file());
    std::string error;
    CHECK(a.load(error) && b.load(error));
    CHECK(a.put(kFavoritesList, a_file(1), error));
    CHECK(b.put(kFavoritesList, a_file(2), error));
    CHECK_EQ(b.lists()[0].keys.size(), size_t{2});
}

CM_TEST(character_favorites_store, collections_have_their_own_names_and_order) {
    Place p("collections");
    FavoritesStore s(p.file());
    std::string error, dragons, more;
    CHECK(s.create("Dragons", dragons, error));
    CHECK(s.create("dragons", more, error));
    CHECK_EQ(s.list(more)->name, std::string("dragons (2)"));
    CHECK_FALSE(s.rename(more, "DRAGONS", error));
    CHECK_FALSE(s.rename(more, "  \n ", error));
    CHECK_FALSE(s.rename(kFavoritesList, "Mine", error));
    CHECK(s.rename(more, "Swords", error));
    CHECK(s.rename(dragons, "DRAGONS", error));   // its own name in other letters
    for (int i = 1; i <= 4; ++i) CHECK(s.put(dragons, a_file(i), error));
    CHECK(s.put(more, a_file(2), error));
    CHECK(s.move(dragons, "file:4", 0, error));
    CHECK(s.move(dragons, "file:1", 99, error));
    CHECK((s.list(dragons)->keys == std::vector<std::string>{"file:4", "file:2", "file:3", "file:1"}));
    CHECK_FALSE(s.move(dragons, "file:9", 0, error));
    CHECK(s.remove(dragons, error));
    CHECK(s.list(dragons) == nullptr);
    CHECK(s.thing("file:2") != nullptr);   // still in the other one
    CHECK(s.thing("file:3") == nullptr);
    CHECK_FALSE(s.remove(kFavoritesList, error));
}

CM_TEST(character_favorites_store, a_note_stays_when_the_star_goes) {
    Place p("note");
    FavoritesStore s(p.file());
    std::string error;
    CHECK_FALSE(s.set_note("file:7", "x", error));
    CHECK(s.put(kFavoritesList, a_file(7), error));
    CHECK(s.set_note("file:7", "for my\nhouse", error));
    CHECK(s.take_out(kFavoritesList, "file:7", error));
    CHECK(s.put(kFavoritesList, a_file(7), error));
    CHECK_EQ(s.thing("file:7")->note, std::string("for my house"));
    CHECK(s.take_out(kFavoritesList, "file:7", error));
    CHECK(s.set_note("file:7", "", error));
    CHECK(s.thing("file:7") == nullptr);
}

// A change reads the file again, and with it goes what lists() and thing() gave before.
CM_TEST(character_favorites_store, its_own_pieces_can_be_passed_back) {
    Place p("own");
    FavoritesStore s(p.file());
    std::string error, id;
    CHECK(s.create("A name that is too long for a small string", id, error));
    for (int i = 1; i <= 3; ++i) CHECK(s.put(id, a_file(2146999990 + i, "A long enough name for the heap"), error));
    CHECK(s.set_note(s.list(id)->keys[1], "A note", error));
    CHECK(s.move(s.lists()[1].id, s.list(id)->keys[2], 0, error));
    CHECK(s.put(kFavoritesList, *s.thing(s.list(id)->keys[2]), error));
    CHECK((s.lists()[0].keys == std::vector<std::string>{"file:2146999992"}));
    CHECK(s.take_out(s.lists()[1].id, s.list(id)->keys[0], error));
    CHECK(s.remove(s.lists()[1].id, error));
    CHECK_EQ(s.thing("file:2146999992")->note, std::string("A note"));
}

CM_TEST(character_favorites_store, a_damaged_file_is_kept) {
    for (const char* bad : {"{\"version\":1,\"things\":[", "[]", "{\"version\":1,\"things\":\"x\"}", "", "{\"favorites\":[]}"}) {
        Place p("damaged");
        p.text(bad);
        FavoritesStore s(p.file());
        std::string error;
        CHECK_FALSE(s.load(error));
        CHECK(s.state() == FavoritesStore::State::Broken);
        CHECK_EQ(p.text(), std::string(bad));   // reading changes nothing
        CHECK(s.put(kFavoritesList, a_file(1), error));
        std::ifstream f(p.dir / "favorites.broken-1.json", std::ios::binary);
        CHECK_EQ(std::string(std::istreambuf_iterator<char>(f), {}), std::string(bad));
        CHECK(s.load(error));
        CHECK_EQ(s.lists()[0].keys.size(), size_t{1});
    }
}

CM_TEST(character_favorites_store, older_is_copied_newer_is_left_alone) {
    Place p("versions");
    const std::string old = R"({"version":0,"favorites":["file:3"]})";
    p.text(old);
    FavoritesStore s(p.file());
    std::string error;
    CHECK(s.load(error));
    CHECK(s.has(kFavoritesList, "file:3"));
    CHECK(s.put(kFavoritesList, a_file(4), error));
    std::ifstream f(p.dir / "favorites.older-1.json", std::ios::binary);
    CHECK_EQ(std::string(std::istreambuf_iterator<char>(f), {}), old);
    CHECK_EQ(s.lists()[0].keys.size(), size_t{2});

    const std::string next = R"({"version":2,"favorites":["file:3"],"things":[{"kind":"file","id":3}]})";
    p.text(next);
    CHECK_FALSE(s.load(error));
    CHECK(s.has(kFavoritesList, "file:3"));
    CHECK_FALSE(s.put(kFavoritesList, a_file(4), error));
    CHECK_FALSE(s.take_out(kFavoritesList, "file:3", error));
    CHECK_EQ(p.text(), next);
}

CM_TEST(character_favorites_store, what_is_not_understood_stays_in_the_file) {
    Place p("unknown");
    p.text(R"({"version":1,"later":5,"things":[{"kind":"file","id":3,"color":"red"},{"kind":"???","id":1},7],
               "favorites":["file:3","file:03",12,"file:3"],
               "collections":[{"id":"a","things":5},{"id":"a","name":"A","things":["mini:14"]},{"id":"favorites","things":[]}]})");
    FavoritesStore s(p.file());
    std::string error;
    CHECK(s.load(error));
    CHECK_EQ(s.unreadable(), size_t{7});
    CHECK_EQ(s.lists().size(), size_t{2});
    CHECK_EQ(s.thing("mini:14")->id, int64_t{14});   // its line is missing, its key is enough
    CHECK(s.rename("a", "B", error));
    CHECK(s.put("a", a_file(9), error));
    CHECK(s.move("a", "file:9", 0, error));
    CHECK(p.text().find("\"later\"") != std::string::npos);
    CHECK(p.text().find("\"red\"") != std::string::npos);
    CHECK(p.text().find("???") != std::string::npos);
    CHECK_EQ(s.list("a")->name, std::string("B"));
    CHECK(s.remove("a", error));
    CHECK_EQ(s.lists().size(), size_t{1});
}

CM_TEST(character_favorites_store, sharing_there_and_back) {
    Place p("share"), q("share2");
    FavoritesStore mine(p.file()), theirs(q.file());
    std::string error, id;
    CHECK(mine.create("Dragons", id, error));
    CHECK(mine.put(id, a_file(11, "Eye of a dragon", 4242), error));
    FavoriteThing mini;
    mini.kind = "mini";
    mini.id = 14;
    mini.picture = 555;
    mini.name = "Mini Rytlock";
    CHECK(mine.put(id, mini, error));
    CHECK(mine.set_note("file:11", "secret", error));
    const std::string plain = mine.shared_text(id, false), noted = mine.shared_text(id, true);
    CHECK(plain.find("secret") == std::string::npos);
    CHECK(plain.find("4242") == std::string::npos);   // no rows of this archive
    CHECK(plain.find(id) == std::string::npos);
    CHECK(mine.shared_text("nolist", false).empty());

    CHECK(theirs.put(kFavoritesList, a_file(11, "My name for it", 7), error));
    SharedResult r;
    CHECK(theirs.add_shared("\xEF\xBB\xBF\r\n" + noted, r, error));   // as a mail program gives it
    CHECK(theirs.add_shared(plain, r, error));
    CHECK_EQ(r.added, size_t{2});
    CHECK(r.name.find("Dragons (") == 0);   // never over an older one
    CHECK_EQ(theirs.thing("file:11")->name, std::string("My name for it"));
    CHECK_EQ(theirs.thing("file:11")->base, int64_t{7});
    CHECK_EQ(theirs.thing("file:11")->note, std::string("secret"));   // there was none
    CHECK_EQ(theirs.thing("mini:14")->picture, int64_t{555});
    CHECK(theirs.set_note("file:11", "mine", error));
    CHECK(theirs.add_shared(noted, r, error));
    CHECK_EQ(theirs.thing("file:11")->note, std::string("mine"));
}

CM_TEST(character_favorites_store, broken_shares_change_nothing) {
    Place p("badshare");
    FavoritesStore s(p.file());
    std::string error;
    SharedResult r;
    std::string deep(100000, '[');
    for (const std::string& bad : {std::string(), std::string("  \n"), std::string("hello"), std::string("{}"), std::string("[1]"),
                                   std::string(R"({"castlemist_collection":1})"), std::string(R"({"castlemist_collection":"1","things":[]})"),
                                   std::string(R"({"castlemist_collection":2,"things":[]})"),
                                   std::string(R"({"castlemist_collection":1,"things":[1,{"kind":"FILE","id":1},{"kind":"file","id":-4},{"kind":"file","id":1e99}]})"),
                                   std::string("{\"castlemist_collection\":1,\"things\":[{\"kind\":\"file\",\"id\":1,\"name\":\"\xFF\xFE\"}]}"),
                                   deep, std::string(kSharedBytesMost + 1, ' ')}) {
        error.clear();
        CHECK_FALSE(s.add_shared(bad, r, error));
        CHECK_FALSE(error.empty());
    }
    CHECK_FALSE(fs::exists(p.file()));

    std::string many = R"({"castlemist_collection":1,"name":"\u202Eevil\n)" + std::string(300, 'x') + R"(","things":[)";
    for (size_t i = 1; i <= kSharedThingsMost + 3; ++i) many += R"({"kind":"file","id":)" + std::to_string(i) + "},";
    many += R"({"kind":"file","id":18446744073709551615}]})";
    CHECK(s.add_shared(many, r, error));
    CHECK_EQ(r.added, kSharedThingsMost);
    CHECK_EQ(r.cut, size_t{4});
    CHECK_EQ(r.name.size(), size_t{80});
    CHECK_EQ(r.name.substr(0, 5), std::string("evil "));
}

CM_TEST(character_favorites_store, shared_file_names_are_safe) {
    CHECK_EQ(shared_file_name("Dragons"), std::string("Castlemist - Dragons.json"));
    CHECK_EQ(shared_file_name("..\\..\\a:b?"), std::string("Castlemist - ..-..-a-b-.json"));
    CHECK_EQ(shared_file_name(" ... "), std::string("Castlemist - Collection.json"));
    std::string text, error;
    CHECK_FALSE(read_shared_file(fs::temp_directory_path(), text, error));
}

// A full list: a star must not make the user wait.
CM_TEST(character_favorites_store, a_big_list_is_quick_and_has_an_end) {
    Place p("big");
    std::string all = R"({"version":1,"things":[)", keys;
    for (size_t i = 1; i <= kListThingsMost; ++i) {
        all += (i > 1 ? "," : "") + std::string(R"({"kind":"file","id":)") + std::to_string(i) + "}";
        keys += (i > 1 ? "," : "") + std::string("\"file:") + std::to_string(i) + "\"";
    }
    p.text(all + R"(],"favorites":[)" + keys + "]}");
    FavoritesStore s(p.file());
    std::string error;
    CHECK(s.load(error));
    CHECK_FALSE(s.put(kFavoritesList, a_file(99999), error));
    CHECK(s.put(kFavoritesList, a_file(5, "Name"), error));   // it is in already
    CHECK(s.take_out(kFavoritesList, "file:5", error));
    CHECK_EQ(s.lists()[0].keys.size(), kListThingsMost - 1);
}
