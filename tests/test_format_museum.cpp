/// @file
/// @brief The museum's list (castlemist/format/museum.h): every piece is whole, short and there
///        once, and the search finds it.

#include "test_framework.h"

#include "castlemist/format/museum.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>

using namespace castlemist::museum;

/// CHECK that says which piece it was.
#define CHECK_CTX(expr, what)                                                      \
    do {                                                                           \
        const bool holds = (expr);                                                 \
        if (!holds) std::printf("    at %s\n", std::string(what).c_str());         \
        CHECK(holds);                                                              \
    } while (0)

namespace {
size_t found(const std::string& typed) {
    return static_cast<size_t>(std::ranges::count_if(pieces(), [&](const Piece& p) { return matches(p, typed); }));
}
const Piece* with_file(uint32_t id) {
    for (const Piece& p : pieces())
        if (std::ranges::find(p.file_ids(), id) != p.file_ids().end()) return &p;
    return nullptr;
}
bool plain(const std::string& s) {
    return std::ranges::all_of(s, [](char c) { return c >= ' ' && c <= '~'; });
}
} // namespace

CM_TEST(museum, every_piece_has_all_its_fields) {
    CHECK(pieces().size() >= 30 && pieces().size() <= 60);
    std::set<uint32_t> files;
    std::set<std::string> titles;
    for (const Piece& p : pieces()) {
        const std::string title = p.title, about = p.about;
        CHECK_CTX(!p.file_ids().empty(), title);
        CHECK_CTX(!title.empty() && title.size() <= 32, title);
        CHECK_CTX(about.size() >= 20 && about.size() <= 170, title);
        CHECK_CTX(plain(title) && plain(about), title);
        CHECK_CTX(about.back() == '.' || about.back() == '!', title);
        CHECK_CTX(titles.insert(title).second, title);
        for (const uint32_t id : p.file_ids()) CHECK_CTX(id != 0 && files.insert(id).second, title + " " + std::to_string(id));
        // No file behind a gap.
        for (size_t i = p.file_ids().size(); i < kMostFiles; ++i) CHECK_CTX(p.files[i] == 0, title);
        CHECK_CTX(p.kind == Kind::Picture || p.file_ids().size() == 1, title);
    }
}

CM_TEST(museum, every_room_has_pieces_and_they_hang_together) {
    std::map<int, int> n;
    std::set<std::string> keys;
    int last = 0;
    for (const Piece& p : pieces()) {
        const int room = static_cast<int>(p.room);
        CHECK(room == last || room == last + 1);
        last = room;
        ++n[room];
    }
    CHECK_EQ(n.size(), rooms().size());
    for (const auto& [room, count] : n) CHECK(count >= 3);
    for (const RoomText& r : rooms()) {
        CHECK_CTX(keys.insert(r.key).second && std::strlen(r.name) <= 20 && std::strlen(r.about) <= 110 && std::strlen(r.about) >= 10, r.key);
        CHECK_CTX(plain(r.about), r.key);
    }
}

CM_TEST(museum, claims_nothing_it_cannot_show) {
    for (const Piece& p : pieces()) {
        std::string s = std::string(p.title) + " " + p.about;
        std::ranges::transform(s, s.begin(), [](char c) { return static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c); });
        for (const char* word : {"cancel", "will come", "coming", "scrapped", "developer", "forgot", "lazy", "ugly", "secret"})
            CHECK_CTX(s.find(word) == std::string::npos, p.title);
    }
}

CM_TEST(museum, search_by_words_number_and_room) {
    CHECK_EQ(found(""), pieces().size());
    CHECK_EQ(found("GRAY LEVER"), size_t(1));
    CHECK_EQ(found("lever gray"), size_t(1));
    CHECK_EQ(found("pets nobody"), size_t(6));   // a room's name
    CHECK_EQ(found("155013"), size_t(1));        // one of several files
    CHECK_EQ(found("15501"), size_t(0));         // a number is a whole one
    CHECK_EQ(found("nothing like this"), size_t(0));
    CHECK_EQ(found("map"), found("Map"));
    CHECK(found("guess") >= 1);
}

CM_TEST(museum, words_for_how_sure) {
    CHECK_EQ(std::string(sure_word(Sure::Guess)), "A guess");
    CHECK_EQ(std::string(sure_key(Sure::Guess)), "guess");
    const Piece* test = with_file(2257438);
    CHECK(test && test->kind == Kind::Map && test->room == Room::TestMaps);
    CHECK(!with_file(1));
}
