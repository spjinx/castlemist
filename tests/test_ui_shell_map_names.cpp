// Map names (castlemist/format/map_names.h) and how the app words them
// (castlemist/ui/shell_map_names.h). Hand-made rows and files, no archive.

#include "test_framework.h"

#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/map_names.h"
#include "castlemist/ui/shell_map_names.h"

#include <cstring>
#include <string>
#include <vector>

namespace {

namespace fmt = castlemist::format;
namespace sh = castlemist::ui::shell;

fmt::MapNames sample() {
    std::vector<fmt::MapName> v = {
        {1177, 1605344, 4, "Fractals of the Mists", "InfiniteToxic"},
        {15, 192711, 5, "Queensdale", "ValleyHill"},
        {872, 1498016, 4, "Fractals of the Mists", "InfiniteHub"},
        {7, 192711, 4, "A Story Step", "ValleyHill"},       // a lower id, but an instance
        {16, 192711, 5, "", "ValleyHill"},
        {50, 191000, 5, "Lion's Arch", "ValleyArch"},
        {900, 1796999, 4, "", "ValleyArchKiel"},
        {890, fmt::kContentPlaceholderMapFile, 5, "Lion's Arch", "Dummy"},
        {2, fmt::kContentPlaceholderMapFile, 5, "", "Dummy"},
        {3, fmt::kContentPlaceholderMapFile, 4, "Test Map - Programmer 2", "Dummy"},
        {40, 0, 0, "", ""},
    };
    return fmt::MapNames(std::move(v));
}

/// A text manifest: PF header, one "txtm" chunk {u32 texts per file, array of languages,
/// each an array of file references}, 64-bit pointers.
std::vector<uint8_t> manifest(uint32_t per_file, const std::vector<std::vector<uint32_t>>& languages) {
    std::vector<uint8_t> b(28 + 16 + languages.size() * 12, 0);
    const auto put = [&](size_t at, uint64_t v, size_t n) {
        if (b.size() < at + n) b.resize(at + n);
        for (size_t i = 0; i < n; ++i) b[at + i] = static_cast<uint8_t>(v >> (i * 8));
    };
    std::memcpy(b.data(), "PF", 2);
    put(2, 5, 2);
    put(6, 12, 2);
    std::memcpy(b.data() + 8, "txtmtxtm", 8);
    put(20, 0, 2);
    put(22, 16, 2);
    const size_t root = 28, langs = root + 16;
    put(root, per_file, 4);
    put(root + 4, languages.size(), 4);
    put(root + 8, langs - (root + 8), 8);
    for (size_t l = 0; l < languages.size(); ++l) {
        const size_t files = b.size();
        put(langs + l * 12, languages[l].size(), 4);
        if (languages[l].empty()) continue;
        put(langs + l * 12 + 4, files - (langs + l * 12 + 4), 8);
        b.resize(files + languages[l].size() * 8);
        for (size_t i = 0; i < languages[l].size(); ++i) {
            const size_t ref = b.size(), p = files + i * 8;
            put(p, ref - p, 8);
            put(ref, (languages[l][i] - 1) % 0xFF00 + 0x100, 2);
            put(ref + 2, (languages[l][i] - 1) / 0xFF00 + 0x100, 2);
            put(ref + 4, 0, 2);
        }
    }
    put(16, b.size() - 20, 4);
    return b;
}

} // namespace

CM_TEST(map_names, stored_names_are_cleaned) {
    CHECK_EQ(fmt::clean_map_name("Queensdale"), std::string("Queensdale"));
    CHECK_EQ(fmt::clean_map_name(" Lion's Arch\n"), std::string("Lion's Arch"));
    CHECK_EQ(fmt::clean_map_name("%str1% Alpine Borderlands"), std::string("Alpine Borderlands"));
    CHECK_EQ(fmt::clean_map_name("Alpine Borderlands (%str2%)"), std::string("Alpine Borderlands"));
    CHECK_EQ(fmt::clean_map_name("((1203710))"), std::string());
    CHECK_EQ(fmt::clean_map_name("[null]"), std::string());
    CHECK_EQ(fmt::clean_map_name(""), std::string());
    CHECK_EQ(fmt::clean_map_name("100% Fun"), std::string("100% Fun"));   // not a slot
    CHECK_EQ(fmt::clean_map_name("???"), std::string("???"));             // the game's own name for a few maps
    // The grammar marks of the French, German and Spanish texts.
    CHECK_EQ(fmt::clean_map_name("[F]Punition"), std::string("Punition"));
    CHECK_EQ(fmt::clean_map_name("[P]Eclats d'Orr"), std::string("Eclats d'Orr"));
    CHECK_EQ(fmt::clean_map_name("[M]Monte Balrior"), std::string("Monte Balrior"));
    CHECK_EQ(fmt::clean_map_name("Gladiator[f:\"Gladiatorin\"]"), std::string("Gladiator"));
    CHECK_EQ(fmt::clean_map_name("[F]Pousse[s] sauvage"), std::string("Pousse sauvage"));
    CHECK_EQ(fmt::clean_map_name("A [Secret] Place"), std::string("A [Secret] Place"));   // no mark
    CHECK_EQ(fmt::clean_map_name("Open [f:\"no end"), std::string("Open [f:\"no end"));
    CHECK_EQ(fmt::clean_map_name("Last ["), std::string("Last ["));
}

CM_TEST(map_names, a_file_is_called_after_its_open_world_map) {
    const fmt::MapNames n = sample();
    CHECK_EQ(n.maps().size(), size_t{11});
    CHECK_EQ(n.file_name(192711), std::string("Queensdale"));
    CHECK_EQ(n.by_file(192711).size(), size_t{3});
    CHECK_EQ(n.by_file(192711).front()->map_id, 15u);
    CHECK_EQ(n.by_file(192711).back()->map_id, 16u);   // the one without a name last
    CHECK(n.by_id(50) && n.by_id(50)->file_id == 191000);
    CHECK(n.by_id(51) == nullptr);
    CHECK(n.by_file(5).empty());
    // Two files with one name say which map they are; the stand-in is only listed under a name.
    CHECK_EQ(n.file_label(1605344), std::string("Fractals of the Mists \xC2\xB7 map 1177"));
    CHECK_EQ(n.file_label(191000), std::string("Lion's Arch"));
    CHECK_EQ(n.file_name(fmt::kContentPlaceholderMapFile), std::string());
    CHECK_EQ(n.file_label(fmt::kContentPlaceholderMapFile), std::string("Test Map - Programmer 2"));   // the lowest id with a name
    // No name: only the developers' word, kept apart.
    CHECK_EQ(n.file_name(1796999), std::string());
    CHECK_EQ(n.file_label(1796999), std::string());
    CHECK_EQ(n.file_codename(1796999), std::string("ValleyArchKiel"));
}

CM_TEST(map_names, the_kept_file_round_trips_and_damage_is_refused) {
    fmt::MapNames n = sample();
    n.string_keys = 42;
    const std::string text = fmt::map_names_text(n, "cmrev1:1:2:abc");
    const fmt::MapNames r = fmt::parse_map_names(text, "cmrev1:1:2:abc");
    CHECK_EQ(r.string_keys, size_t{42});
    CHECK_EQ(r.maps().size(), n.maps().size());
    for (size_t i = 0; i < r.maps().size() && i < n.maps().size(); ++i) {
        CHECK_EQ(r.maps()[i].map_id, n.maps()[i].map_id);
        CHECK_EQ(r.maps()[i].file_id, n.maps()[i].file_id);
        CHECK_EQ(r.maps()[i].type, n.maps()[i].type);
        CHECK_EQ(r.maps()[i].name, n.maps()[i].name);
        CHECK_EQ(r.maps()[i].codename, n.maps()[i].codename);
    }
    CHECK(fmt::parse_map_names(text, "cmrev1:1:2:abd").empty());   // another archive
    CHECK(fmt::parse_map_names("", "").empty());
    for (size_t cut = 0; cut < text.size(); ++cut) CHECK(fmt::parse_map_names(text.substr(0, cut), "cmrev1:1:2:abc").empty());
    CHECK(fmt::parse_map_names(text + "x\n", "cmrev1:1:2:abc").empty());
}

CM_TEST(map_names, the_text_manifest_finds_a_texts_file) {
    const std::vector<uint8_t> b = manifest(1024, {{110866, 110900, 200000}, {}, {300001, 300002, 300003}});
    const fmt::TextManifest m = fmt::read_text_manifest(b);
    CHECK_EQ(m.per_file, 1024u);
    CHECK_EQ(m.languages.size(), size_t{3});
    CHECK_EQ(m.file_of(0, 0), 110866u);
    CHECK_EQ(m.file_of(1023, 0), 110866u);
    CHECK_EQ(m.file_of(1024, 0), 110900u);
    CHECK_EQ(m.file_of(2048, 2), 300003u);
    CHECK_EQ(m.file_of(3072, 0), 0u);     // past the list
    CHECK_EQ(m.file_of(0, 1), 0u);        // a language without files
    CHECK_EQ(m.file_of(0, 9), 0u);
    CHECK_EQ(fmt::read_text_manifest({}).per_file, 0u);
    // Cut short anywhere: it reads less or nothing, and never past the end.
    for (size_t n = 0; n < b.size(); ++n) (void)fmt::read_text_manifest(std::vector<uint8_t>(b.begin(), b.begin() + static_cast<std::ptrdiff_t>(n)));
}

CM_TEST(map_names, nothing_to_read_gives_a_reason) {
    std::string why;
    const fmt::MapNames n = fmt::name_maps(fmt::ContentMapDirectory(), fmt::TextManifest(), 0,
                                           [](uint32_t) { return std::vector<uint8_t>(); }, &why);
    CHECK(n.empty());
    CHECK(!why.empty());
}

CM_TEST(map_names, titles_and_notes_say_which_map) {
    const fmt::MapNames n = sample();
    CHECK_EQ(sh::map_file_title(n, 192711), std::string("Queensdale (192711)"));
    CHECK_EQ(sh::map_file_title(n, 1796999), std::string("\xE2\x97\x87 ValleyArchKiel (1796999)"));
    CHECK_EQ(sh::map_file_title(n, fmt::kContentPlaceholderMapFile), std::string("Test Map - Programmer 2 and 2 more maps (184799)"));
    CHECK_EQ(sh::map_file_title(n, 5), std::string("5"));
    CHECK_EQ(sh::map_file_title(fmt::MapNames(), 192711), std::string("192711"));
    CHECK_EQ(sh::map_file_note(n, 192711), std::string("Map 15, Public (ValleyHill), and 2 more"));
    CHECK_EQ(sh::map_file_note(n, 1605344), std::string("Map 1177, Instance (InfiniteToxic)"));
    CHECK_EQ(sh::map_file_note(n, 5), std::string());
    const std::string d = sh::map_file_details(n, 192711, 2);
    CHECK(d.find("Queensdale") != std::string::npos);
    CHECK(d.find("and 1 more") != std::string::npos);
}

CM_TEST(map_names, the_picker_finds_maps) {
    const fmt::MapNames n = sample();
    const auto files = [&](const char* filter) {
        std::vector<uint32_t> v;
        for (const sh::MapChoice& c : sh::map_choices(n, filter)) v.push_back(c.file_id);
        return v;
    };
    // A typed number: a file id first, else a map id.
    const auto all = sh::map_choices(n, "15");
    const int queensdale = sh::map_choice_of(n, all, 15, false);
    CHECK(queensdale >= 0);
    if (queensdale >= 0) CHECK_EQ(all[static_cast<size_t>(queensdale)].file_id, 192711u);
    CHECK_EQ(sh::map_choice_of(n, all, 15, true), -1);      // a map file has this number: not the map id's row
    CHECK_EQ(sh::map_choice_of(n, all, 1, false), -1);
    const auto lion = sh::map_choices(n, "191000");
    CHECK_EQ(sh::map_choice_of(n, lion, 191000, true), 0);
    // Open world by name, then the rest; the stand-in file is left out.
    CHECK(files("") == std::vector<uint32_t>({191000, 192711, 192711, 1498016, 1605344, 1796999}));
    CHECK(files(" QUEENS ") == std::vector<uint32_t>({192711}));
    CHECK(files("1177") == std::vector<uint32_t>({1605344}));
    CHECK(files("1796999") == std::vector<uint32_t>({1796999}));
    CHECK(files("zzz").empty());
    const auto kiel = sh::map_choices(n, "kiel");
    CHECK_EQ(kiel.size(), size_t{1});
    if (!kiel.empty()) CHECK(kiel[0].codename);
    CHECK_EQ(sh::map_choices(n, "queens").at(0).detail, std::string("map 15, Public"));
}

CM_TEST(map_names, the_list_names_and_finds_map_files) {
    const fmt::MapNames n = sample();
    CHECK_EQ(sh::map_row_name(n, {192711, 3839300}), std::string("Queensdale  (+2)"));
    CHECK_EQ(sh::map_row_name(n, {191000}), std::string("Lion's Arch"));
    CHECK_EQ(sh::map_row_name(n, {fmt::kContentPlaceholderMapFile}), std::string("Test Map - Programmer 2  (+2)"));
    CHECK_EQ(sh::map_row_name(n, {5}), std::string());
    CHECK(sh::map_stand_in({fmt::kContentPlaceholderMapFile}));
    CHECK(!sh::map_stand_in({192711}));
    CHECK(!sh::map_stand_in({}));
    const auto find = [&](const char* text) {
        return sh::map_files_matching(n, [text](const std::string& s) { return s.find(text) != std::string::npos; });
    };
    CHECK(find("Lion") == std::vector<uint32_t>({191000}));   // the stand-in has a map called Lion's Arch too
    CHECK(find("Dummy").empty());
    CHECK(find("Programmer") == std::vector<uint32_t>({fmt::kContentPlaceholderMapFile}));
    CHECK(find("Story") == std::vector<uint32_t>({192711}));  // any map of the file
    CHECK(find("Infinite") == std::vector<uint32_t>({1498016, 1605344}));
}

CM_TEST(map_names, export_folders_keep_the_id_and_safe_letters) {
    const fmt::MapNames n = sample();
    CHECK_EQ(fmt::map_folder_name(n, 192711), std::string("map_192711_Queensdale"));
    CHECK_EQ(fmt::map_folder_name(n, 191000), std::string("map_191000_Lions_Arch"));
    CHECK_EQ(fmt::map_folder_name(n, 1796999), std::string("map_1796999"));   // never the developers' word
    std::vector<fmt::MapName> odd = {{1, 2, 5, "???", ""}, {2, 3, 5, "a/b\\c: \"d\" ..", ""}, {3, 4, 5, std::string(90, 'x'), ""}};
    const fmt::MapNames o(std::move(odd));
    CHECK_EQ(fmt::map_folder_name(o, 2), std::string("map_2"));
    CHECK_EQ(fmt::map_folder_name(o, 3), std::string("map_3_a_b_c_d"));
    CHECK_EQ(fmt::map_folder_name(o, 4).size(), size_t{6 + 40});
}
