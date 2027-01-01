/// @file
/// @brief The music reader's rules without the archive (castlemist/extract/music.h): what a sound
///        script's byte code plays, which map a name stands for, a map's folders, the pieces of a map.

#include "test_framework.h"

#include "castlemist/extract/music.h"
#include "castlemist/format/content_names.h"
#include "castlemist/native/gw2model_types.hpp"

#include <cstring>

namespace {
using namespace castlemist;
using namespace castlemist::music;
using Bytes = std::vector<uint8_t>;

uint64_t tok(const char* s) { return model::tokenizeBoneName(s); }

Bytes literal(uint64_t t) {
    Bytes b = {0x04, 0x02};
    for (int i = 0; i < 8; ++i) b.push_back(static_cast<uint8_t>(t >> (8 * i)));
    return b;
}
Bytes operator+(Bytes a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

const Bytes kPlay = {0x12, 0x0E}, kSet = {0x12, 0x06, 0x00};

List list(const char* name, Kind kind, std::vector<uint32_t> files, uint8_t when = AnyTime) {
    List l;
    l.name = name;
    l.kind = kind;
    l.when = when;
    l.files = std::move(files);
    return l;
}

} // namespace

CM_TEST(music, byte_code_plays_a_list_or_sets_the_music_of_the_day) {
    const auto known = [](uint64_t t) { return t == tok("valleyday") || t == tok("valleynight") || t == tok("underwater"); };
    const Bytes code = Bytes{0x01, 0x02} + literal(tok("valleyday")) + literal(tok("daymusic")) + kSet + literal(tok("valleynight")) +
                       literal(tok("nightmusic")) + kSet;
    CHECK(plays_in(code, known) == (std::vector<Play>{{tok("valleyday"), Day}, {tok("valleynight"), Night}}));
    CHECK(plays_in(literal(tok("valleyday")) + kPlay, known) == (std::vector<Play>{{tok("valleyday"), AnyTime}}));
    // The same twice counts once; a list nobody knows and a state of the same name do not count.
    CHECK_EQ(plays_in(literal(tok("valleyday")) + kPlay + literal(tok("valleyday")) + kPlay, known).size(), size_t(1));
    CHECK(plays_in(literal(tok("otherlist")) + kPlay, known).empty());
    CHECK(plays_in(literal(tok("underwater")) + Bytes{0x0B, 0x01}, known).empty());
    CHECK(plays_in(literal(tok("valleyday")) + literal(tok("battle")) + kSet, known).empty());
    // Cut short anywhere: never past the end.
    for (size_t n = 0; n <= code.size(); ++n) CHECK(plays_in(std::span(code).first(n), known).size() <= 2);
}

CM_TEST(music, kinds_and_times) {
    CHECK(kind_of("ambient", "") == Kind::Exploring);
    CHECK(kind_of("bossbattle", "battle") == Kind::Boss);
    CHECK(kind_of("ratasum", "city") == Kind::City);
    CHECK(kind_of("", "") == Kind::Other);
    CHECK_EQ(std::string(kind_label(Kind::Festival)), std::string("Super Adventure Box"));
    CHECK_EQ(std::string(kind_label(Kind::Other)), std::string("Other"));
    CHECK_EQ(std::string(when_label(Day | Night)), std::string("Day and night"));
    CHECK_EQ(std::string(when_label(AnyTime)), std::string());
}

CM_TEST(music, code_names_and_their_short_forms) {
    using Words = std::vector<std::string>;
    CHECK(codename_words("WildDelta") == (Words{"Wild", "Delta"}));
    CHECK(codename_words("WvWMap2_old") == (Words{"Wv", "W", "Map", "2", "old"}));
    CHECK(codename_words("").empty());
    const Words delta = {"Wild", "Delta"}, isle = {"Wild", "Island"};
    CHECK(stands_for("wilddelta", delta));
    CHECK(stands_for("wldlt", delta));
    CHECK(stands_for("wildisle", isle));
    CHECK(!stands_for("wild", delta));       // a word is missing
    CHECK(!stands_for("wdelta", delta));     // one letter is no short form
    CHECK(!stands_for("deltawild", delta));  // in the wrong order
    CHECK(!stands_for("wilddeltas", delta));
}

CM_TEST(music, a_name_stands_for_the_nearest_map) {
    const std::vector<List> lists = {
        list("wilddeltaday01", Kind::Exploring, {2'000'000}),
        list("lavaday", Kind::Exploring, {2'000'000}),
        list("magforestngt", Kind::Night, {3'000'050}),
        list("wilddeltaboss", Kind::Boss, {2'000'000}),
        list("vistamagforest01", Kind::Vista, {3'000'100}),
    };
    const std::vector<uint32_t> all = {0, 1, 2, 3, 4};
    const std::vector<MapFile> maps = {
        {1'990'000, {"WildDelta"}}, {500'000, {"WestDelta"}}, {100'000, {"LavaFlow"}}, {3'000'000, {"MagumaForest"}}, {3'000'001, {"MagumaForest"}}};
    using Pairs = std::vector<std::pair<uint32_t, uint32_t>>;
    // "lavaday" covers one word of LavaFlow, whose files are from another year. Boss lists are never guessed.
    CHECK(lists_by_name(lists, all, maps) == (Pairs{{0, 1'990'000}, {2, 3'000'000}, {2, 3'000'001}, {4, 3'000'000}, {4, 3'000'001}}));
    CHECK(lists_by_name(lists, std::vector<uint32_t>{1}, {{1'999'000, {"LavaFlow"}}}) == (Pairs{{1, 1'999'000}}));
    // A part of the delta; the second one is of another year.
    CHECK(lists_by_name({list("wilddeltaday01", Kind::Exploring, {2'000'000}), list("wilddeltadock", Kind::Exploring, {2'000'010}), list("wilddeltaport", Kind::Exploring, {9'000'000})},
                        std::vector<uint32_t>{1, 0, 2}, {{1'990'000, {"WildDelta"}}}) == (Pairs{{0, 1'990'000}, {1, 1'990'000}}));
    // Two maps begin with the word: it stands for neither.
    CHECK(lists_by_name(lists, std::vector<uint32_t>{1}, {{1'999'000, {"LavaFlow"}}, {1'999'001, {"LavaTubes"}}}).empty());
}

CM_TEST(music, a_map_has_the_folder_with_its_name) {
    std::vector<cschema::ContentNamespace> rows;
    const auto add = [&](std::u16string_view path, std::optional<uint32_t> parent) {
        rows.push_back({cschema::mangle_name(path), 0, parent});
        return static_cast<uint32_t>(rows.size() - 1);
    };
    const uint32_t gw2 = add(u"Gw2", std::nullopt), world = add(u"Gw2.World", gw2), tyria = add(u"Gw2.World.Tyria", world);
    const uint32_t wild = add(u"Gw2.World.Tyria.Wild", tyria), delta = add(u"Gw2.World.Tyria.Wild.Delta", wild);
    const uint32_t jade = add(u"Gw2.World.Tyria.Jade", tyria), city = add(u"Gw2.World.Tyria.Jade.City", jade);
    add(u"Gw2.World.Tyria.Jade.Delta", jade);
    const auto of = map_folders(rows, {{7, {"WildDelta"}}, {8, {"CanthaKaineng"}}, {9, {"Wild"}}, {10, {}}});
    CHECK_EQ(of.size(), size_t(2));
    CHECK(of.at(delta) == std::vector<uint32_t>{7});
    CHECK(of.at(city) == std::vector<uint32_t>{8});   // its folder has another name
    CHECK(map_folders({}, {{7, {"WildDelta"}}}).empty());
}

CM_TEST(music, pieces_of_a_map_all_pieces_and_the_rest) {
    Library lib;
    lib.lists = {list("day", Kind::Exploring, {10, 11}, Day), list("night", Kind::Exploring, {11, 12}, Night), list("fight", Kind::Battle, {11, 20}),
                 list("song", Kind::Jukebox, {30, 10})};
    lib.maps = {{100, {{0, AnyTime, Proof::Place}, {1, AnyTime, Proof::Script}, {2, AnyTime, Proof::Script}}}, {200, {{0, Night, Proof::Name}}}};
    lib.finish();
    const std::vector<Piece> of = lib.of_map(100);
    CHECK_EQ(of.size(), size_t(4));
    CHECK_EQ(int(of[0].when), int(Day));
    CHECK_EQ(int(of[1].when), int(Day | Night));      // in the day's list and the night's
    CHECK(of[1].proof == Proof::Script);              // the better proof of the two
    CHECK_EQ(of[1].place, 1u);
    CHECK_EQ(int(lib.of_map(200)[0].when), int(Night));   // what the map says goes before the name
    CHECK_EQ(lib.map_count(100), size_t(4));
    CHECK_EQ(lib.map_count(1), size_t(0));
    CHECK(lib.of_map(1).empty());
    CHECK_EQ(lib.all().size(), size_t(5));
    CHECK_EQ(lib.elsewhere().size(), size_t(1));
    CHECK_EQ(lib.elsewhere()[0].file, 30u);
    CHECK(lib.find(20) && lib.find(20)->list == 2);
    CHECK(lib.find(99) == nullptr);
    // The game starts no music at night on a map whose script names a list for the day alone.
    CHECK(lib.quiet_night(100) == QuietNight::No);
    lib.maps[0].quiet_night = QuietNight::Yes;
    CHECK(lib.quiet_night(100) == QuietNight::Yes);
    CHECK(lib.quiet_night(200) == QuietNight::No && lib.quiet_night(1) == QuietNight::No);
    // A piece in two lists goes by the one a map plays, though the other comes first.
    lib.lists = {list("camp", Kind::Other, {5, 6}), list("day", Kind::Exploring, {7, 6})};
    lib.maps = {{100, {{1, AnyTime, Proof::Script}}}};
    lib.finish();
    CHECK_EQ(lib.all().size(), size_t(3));
    CHECK_EQ(lib.find(6)->list, 1u);
    CHECK_EQ(lib.find(5)->list, 0u);
}

CM_TEST(music, length_in_the_first_bytes) {
    Bytes b = {'P', 'F', 5, 0, 0, 0, 12, 0, 'A', 'S', 'N', 'D', 'A', 'S', 'N', 'D', 0, 0, 0, 0, 2, 0, 16, 0, 0, 0, 0, 0};
    const auto f32 = [&](float v) {
        uint8_t raw[4];
        std::memcpy(raw, &v, 4);
        b.insert(b.end(), raw, raw + 4);
    };
    f32(91.5f), f32(1.5f), f32(0);
    CHECK_EQ(length_in_head(b), 90.0f);
    b[20] = 0;   // an old layout: the whole file is read then
    CHECK_EQ(length_in_head(b), 0.0f);
    b[20] = 2, b[12] = 'X';
    CHECK_EQ(length_in_head(b), 0.0f);
    CHECK_EQ(length_in_head(std::span(b).first(20)), 0.0f);
}

CM_TEST(music, an_archive_without_music_says_so) {
    std::string why;
    Source none;
    none.read = [](uint32_t, size_t) { return Bytes(); };
    CHECK(read_library(none, {}, &why) == nullptr);
    CHECK(!why.empty());
    CHECK_EQ(read_length(none, 5), 0.0f);
}
