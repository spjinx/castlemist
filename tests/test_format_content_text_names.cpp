/// @file
/// @brief The names in the game's own text (castlemist/format/content_text_names.h), on
///        made-up objects and text files.

#include "test_framework.h"

#include "castlemist/format/content_text_names.h"

#include <cstring>
#include <stdexcept>

namespace cmap = castlemist::cmap;

namespace {

constexpr cmap::TextNameField kFields[] = {{77, 44}, {64, 48}};
constexpr cmap::TextNameField kMinorFields[] = {{77, 44}, {199, 44, true}, {293, 44, true}};
constexpr cmap::TextNameAnchor kMinorAnchors[] = {{199, 1, 1, 7}, {199, 2, 2, 8}, {293, 3, 3, 0}, {293, 4, 4, 0}};
constexpr cmap::TextNameAnchor kAnchors[] = {{77, 1001, 5, 11}, {77, 1002, 6, 12}, {77, 1003, 7, 13}, {64, 2001, 8, 1}, {64, 2002, 9, 2}};

std::vector<uint8_t> object(uint32_t type, uint64_t guid, uint32_t id, uint32_t field, uint32_t text, size_t size = 64) {
    std::vector<uint8_t> b(size, 0);
    std::memcpy(b.data(), &guid, 8);
    std::memcpy(b.data() + 16, &type, 4);
    std::memcpy(b.data() + 40, &id, 4);
    if (field + 4 <= size) std::memcpy(b.data() + field, &text, 4);
    return b;
}

/// A strs file of plain texts.
std::vector<uint8_t> strs(const std::vector<std::wstring>& texts) {
    std::vector<uint8_t> b{'s', 't', 'r', 's'};
    for (const std::wstring& t : texts) {
        const size_t len = 6 + t.size() * 2;
        for (uint8_t v : {uint8_t(len), uint8_t(len >> 8), uint8_t(0), uint8_t(0), uint8_t(16), uint8_t(0)}) b.push_back(v);
        for (wchar_t c : t) b.push_back(uint8_t(c)), b.push_back(uint8_t(c >> 8));
    }
    return b;
}

/// Texts 0 to 7 are in file 70, 8 to 15 in file 71.
cmap::TextSource source() {
    cmap::TextSource s;
    s.manifest.per_file = 8;
    s.manifest.languages = {{70, 71}};
    s.read = [](uint32_t file) {
        if (file == 70) return strs({L"zero", L"one", L"two", L"three", L"four", L"Dueling", L"Hard to Catch[s]", L"((1006287))"});
        std::vector<uint8_t> b = strs({L"Jab", L"Caltrops", L"locked"});
        b[4 + 12 + 22 + 4] = 5;   // the third is packed: only the running game has its key
        return b;
    };
    return s;
}

} // namespace

CM_TEST(content_text_names, reads_a_types_names_when_its_known_objects_still_hold_theirs) {
    cmap::TextNameScan scan(kFields, kAnchors);
    scan.add(77, object(77, 1001, 11, 44, 5));
    scan.add(77, object(77, 1002, 12, 44, 6));
    scan.add(77, object(77, 1003, 13, 44, 7));
    scan.add(77, object(77, 5, 14, 44, 5));
    scan.add(77, object(77, 6, 15, 44, 0));      // no name
    scan.add(77, object(77, 6, 16, 44, 4000));   // no such text
    scan.add(77, object(3, 6, 17, 44, 5));       // its header says another type
    scan.add(77, object(77, 6, 18, 44, 5, 46));  // too short to hold the field
    std::vector<uint32_t> refused;
    const cmap::ContentTextNames names = scan.finish(source(), {}, &refused);
    CHECK_EQ(names.size(), size_t{3});
    CHECK_EQ(names.name(77, 11), std::string("Dueling"));
    CHECK_EQ(names.name(77, 12), std::string("Hard to Catch"));
    CHECK_EQ(names.name(77, 13), std::string());   // "((1006287))" is no text yet
    CHECK_EQ(names.name(77, 14), std::string("Dueling"));
    CHECK_EQ(names.name(77, 17), std::string());
    CHECK_EQ(names.name(64, 11), std::string());
    CHECK((refused == std::vector<uint32_t>{64}));   // none of its known objects were met
}

CM_TEST(content_text_names, a_moved_field_gives_no_names) {
    // The game put four bytes before the name of every trait; the skills stayed.
    cmap::TextNameScan scan(kFields, kAnchors);
    for (uint64_t g : {1001, 1002, 1003}) {
        std::vector<uint8_t> o = object(77, g, uint32_t(g), 48, uint32_t(g - 996));
        o[44] = 1;   // now something else, that is a text's number too
        scan.add(77, o);
    }
    scan.add(64, object(64, 2001, 1, 48, 8));
    scan.add(64, object(64, 2002, 2, 48, 9));
    scan.add(64, object(64, 9, 3, 48, 10));
    std::vector<uint32_t> refused;
    const cmap::ContentTextNames names = scan.finish(source(), {}, &refused);
    CHECK((refused == std::vector<uint32_t>{77}));
    CHECK_EQ(names.size(), size_t{2});
    CHECK_EQ(names.name(77, 1001), std::string());
    CHECK_EQ(names.name(64, 1), std::string("Jab"));
    CHECK_EQ(names.name(64, 3), std::string());   // locked
}

CM_TEST(content_text_names, a_moved_id_gives_no_names) {
    // The names stayed, but what was at +40 is something else now: names under wrong ids.
    cmap::TextNameScan scan(kFields, kAnchors);
    scan.add(77, object(77, 1001, 1, 44, 5));
    scan.add(77, object(77, 1002, 1, 44, 6));
    scan.add(77, object(77, 1003, 13, 44, 7));
    std::vector<uint32_t> refused;
    CHECK(scan.finish(source(), {}, &refused).empty());
    CHECK((refused == std::vector<uint32_t>{64, 77}));
}

CM_TEST(content_text_names, says_when_a_text_file_could_not_be_read) {
    const auto failed = [](const cmap::TextSource& s, size_t names) {
        cmap::TextNameScan scan(kFields, kAnchors);
        scan.add(77, object(77, 1001, 11, 44, 5));
        scan.add(77, object(77, 1002, 12, 44, 6));
        scan.add(77, object(77, 1003, 14, 44, 9));
        CHECK_EQ(scan.finish(s).size(), names);
        return scan.failed();
    };
    CHECK(!failed(source(), 3));
    CHECK(failed({}, 0));   // no manifest
    cmap::TextSource s = source();
    s.read = [good = s.read](uint32_t file) { return file == 71 ? throw std::runtime_error("locked") : good(file); };
    CHECK(failed(s, 2));
    s.read = [good = source().read](uint32_t file) { return file == 71 ? std::vector<uint8_t>() : good(file); };
    CHECK(!failed(s, 2));   // the archive has no such file: another try finds none either
}

CM_TEST(content_text_names, one_renamed_object_does_not_refuse_its_type) {
    cmap::TextNameScan scan(kFields, kAnchors);
    scan.add(77, object(77, 1001, 11, 44, 1));
    scan.add(77, object(77, 1002, 12, 44, 6));
    scan.add(77, object(77, 1003, 13, 44, 7));
    CHECK_EQ(scan.finish(source()).name(77, 11), std::string("one"));
}

CM_TEST(content_text_names, no_texts_no_names) {
    cmap::TextNameScan scan(kFields, kAnchors);
    scan.add(77, object(77, 1001, 11, 44, 5));
    scan.add(77, object(77, 1002, 12, 44, 6));
    CHECK(scan.finish({}).empty());
}

CM_TEST(content_text_names, single_texts_by_number) {
    int reads = 0;
    cmap::TextSource s = source();
    s.read = [&, good = s.read](uint32_t file) { ++reads; return good(file); };
    cmap::GameTexts texts(s);
    CHECK_EQ(texts.read(5).text, std::string("Dueling"));
    CHECK_EQ(texts.read(6).text, std::string("Hard to Catch"));
    CHECK_EQ(reads, 1);   // a file is read once
    CHECK(texts.read(10).text.empty() && texts.read(10).locked);
    for (const uint32_t none : {0u, 7u, 14u, 4000u}) CHECK(texts.read(none).text.empty() && !texts.read(none).locked);
    CHECK(cmap::GameTexts({}).read(5).text.empty());
}

// Who asks all over the place says how many files stay read.
CM_TEST(content_text_names, text_files_stay_read) {
    const auto reads = [](size_t kept) {
        int n = 0;
        cmap::TextSource s = source();
        s.read = [&, good = s.read](uint32_t file) { ++n; return good(file); };
        cmap::GameTexts texts(s, kept);
        for (int i = 0; i < 3; ++i) texts.read(5), texts.read(5 + s.manifest.per_file);
        return n;
    };
    CHECK_EQ(reads(cmap::GameTexts::kKeepAll), 2);
    CHECK_EQ(reads(1), 6);
}

CM_TEST(content_text_names, a_text_to_read_is_whole) {
    const std::string longer(300, 'x');
    CHECK_EQ(cmap::clean_game_text(longer), longer);
    CHECK_EQ(cmap::clean_game_text("<c=@abilitytype>Signet.</c> Burn %str1%.<br>Then <c=@flavor>rest</c>."),
             std::string("Signet. Burn …. Then rest."));
    CHECK_EQ(cmap::clean_game_text("((1006287))"), std::string());
}

CM_TEST(content_text_names, cleans_the_marks_the_game_fills_in) {
    const std::pair<const char*, const char*> cases[] = {
        {"Dueling", "Dueling"},
        {"Gift[s] of Blades", "Gift of Blades"},
        {"Gold Twin Largos Trophy[pl:\"Trophies\"]", "Gold Twin Largos Trophy"},
        {"God[f:\"Goddess\"] of PvP", "God of PvP"},
        {"Recollection[\"s\"] of the Bearkin", "Recollection of the Bearkin"},
        {"%str1%%str2%Primitive Mantle%str3%%str4%", "Primitive Mantle"},
        {"%num1% Mastery Point[s]", "Mastery Point"},
        {"+3%% Damage", "+3% Damage"},
        {"50% off", "50% off"},
        {"The Dragon's Reach,\nPart 2", "The Dragon's Reach, Part 2"},
        {"Trading Post<br>Buy and sell with other players.", "Trading Post"},
        {"<c=#A594F7>Legendary Conqueror of Ura</c>", "Legendary Conqueror of Ura"},
        {"Chair[s]\n<c=@flavor>Customers sit here.", "Chair"},
        {"Balthazar Statue [lbracket]Contested[rbracket]", "Balthazar Statue [Contested]"},
        {"Map [unused text]", "Map [unused text]"},
        {"((1203710))", ""}, {"(())", ""}, {"[lbracket][lbracket]968934[rbracket][rbracket]", ""}, {"[null]", ""}, {"", ""}, {"[", "["},
        {"<", "<"}, {"%", "%"}, {"[pl:\"", "[pl:\""},
    };
    for (const auto& [stored, shown] : cases) CHECK_EQ(cmap::clean_text_name(stored), std::string(shown));
    // What the game writes for a text it does not have.
    for (const char* none : {"((1203710))", "(())", "[[968934]]"}) CHECK(cmap::is_missing_text(none));
    for (const char* text : {"", "((", "((1203710)", "((12 fish))", "(12)", "[Contested]"}) CHECK_FALSE(cmap::is_missing_text(text));
    CHECK_EQ(cmap::clean_text_name(std::string(121, 'a')), std::string());   // a sentence, not a name
}

CM_TEST(content_text_names, the_cache_section_reads_back_and_refuses_damage) {
    cmap::TextNameScan scan(kFields, kAnchors);
    scan.add(77, object(77, 1001, 11, 44, 5));
    scan.add(77, object(77, 1002, 12, 44, 6));
    scan.add(77, object(77, 9, 10, 44, 5));
    std::string bytes = "x";
    scan.finish(source()).save(bytes);
    const size_t end = bytes.size();
    bytes += "rest";
    std::span<const char> in(bytes.data() + 1, bytes.size() - 1);
    cmap::ContentTextNames back;
    CHECK(back.load(in));
    CHECK_EQ(in.size(), size_t{4});
    CHECK_EQ(back.size(), size_t{3});
    CHECK_EQ(back.name(77, 10), std::string("Dueling"));
    CHECK_EQ(back.name(77, 12), std::string("Hard to Catch"));
    for (size_t cut = 1; cut < end; ++cut) {
        std::span<const char> part(bytes.data() + 1, cut - 1);
        cmap::ContentTextNames none;
        CHECK(!none.load(part));
        CHECK(none.empty());
    }
}

CM_TEST(content_text_names, every_type_has_a_name_and_known_objects) {
    for (const cmap::TextNameField& f : cmap::text_name_fields()) {
        CHECK(cmap::named_kind(f.type) != nullptr);
        size_t known = 0;
        for (const cmap::TextNameAnchor& a : cmap::text_name_anchors()) known += a.type == f.type;
        CHECK(known >= (f.type == 11 ? 2u : 4u));   // there are two continents
    }
    CHECK_EQ(std::string(cmap::named_kind(35)), std::string("Item"));
    CHECK_EQ(std::string(cmap::named_kind(77)), std::string("Trait"));
    CHECK(cmap::minor_kind(199));
    CHECK(!cmap::minor_kind(35));
    CHECK(cmap::named_kind(43) == nullptr);   // mail: hundreds of other icons are filed under it
}

CM_TEST(content_text_names, minor_names_are_kept_by_file_the_commonest_first) {
    cmap::TextNameScan scan(kMinorFields, kMinorAnchors);
    const std::vector<uint32_t> refs{500, 600, 0};
    const auto add = [&](uint32_t type, uint64_t guid, uint32_t id, uint32_t text, std::vector<uint32_t> files) {
        scan.add(type, object(type, guid, id, 44, text), files);
    };
    add(293, 3, 0, 3, {0});          // two markers with one id and one file
    add(293, 4, 0, 4, {0, 0});
    add(293, 9, 1, 4, {0});
    add(199, 1, 7, 1, {1, 2, 9});    // the third file is none, the fourth not there
    add(199, 2, 8, 2, {0});
    std::vector<uint32_t> refused;
    const cmap::ContentTextNames names = scan.finish(source(), refs, &refused);
    CHECK((refused == std::vector<uint32_t>{77}));
    const auto of = [&](const cmap::ContentTextNames& n, uint32_t file) {
        std::string s;
        for (const auto& f : n.of_file(file)) s += std::to_string(f.type) + n.text(f) + std::to_string(f.objects) + " ";
        return s;
    };
    CHECK_EQ(of(names, 500), std::string("199two1 293four2 293three1 "));
    CHECK_EQ(of(names, 600), std::string("199one1 "));
    CHECK_EQ(of(names, 0), std::string());
    CHECK_EQ(names.name(199, 7), std::string("one"));
    CHECK_EQ(names.name(293, 0), std::string());   // which of the two is not known
    CHECK_EQ(names.name(293, 1), std::string("four"));

    std::string bytes;
    names.save(bytes);
    std::span<const char> in(bytes);
    cmap::ContentTextNames back;
    CHECK(back.load(in));
    CHECK_EQ(of(back, 500), of(names, 500));
}
