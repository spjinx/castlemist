/// @file
/// @brief Real-data checks for the names in the game's own text
///        (castlemist/format/content_text_names.h): every type's field, and that a field
///        four bytes off gives no name. Needs Gw2.dat only.

#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

namespace cmap = castlemist::cmap;

namespace {

/// One object of each type, by its web API id: /v2/<endpoint>/<id> says the same name.
constexpr struct { uint32_t type, id; const char* name; } kKnown[] = {
    {0, 7570, "Fractal Rush Veteran"},    {1, 444, "Daily Return to the Icebrood Saga"},
    {9, 1552, "Frostbite Green"},         {14, 1, "Coin"},
    {23, 106, "Sylph Wings Glider"},      {27, 807, "Silver Mursaat Overseer Trophy"},
    {30, 482, "Bronze Deimos Trophy"},    {35, 25958, "Knot of Justice"},
    {44, 16, "Hounds of Balthazar Mail Carrier"}, {51, 97, "Abyss Stalker Outfit"},
    {54, 37, "Viper's Amulet"},           {64, 4786, "Poison Volley"},
    {66, 10732, "Bellkeeper's Staff"},    {75, 14, "Raptor Mount"},
    {77, 1290, "Hard to Catch"},          {81, 1, "Out of Combat Movement Speed"},
    {302, 553, "Comfortable Reading Chair"}, {386, 62, "Firebrand"},
    {410, 24, "Emblazoned Dragon Throne"},
};

/// One file of each minor type that has files, and the name one of its objects has.
constexpr struct { uint32_t type, file; const char* name; } kKnownFiles[] = {
    {199, 2594079, "Chunk of Amber"}, {293, 102490, "Red Base"}, {67, 27571, "Kudu"}, {24, 574920, "Tekki's Drawing Board"},
    {411, 1770191, "High Vault"}, {353, 2248222, "Icebrood Saga Reward Track"}, {39, 1614842, "Legendary Skill Match"},
    {74, 3713113, "Visions of Eternity"}, {300, 2604783, "The Springer"}, {338, 598864, "Point A Captured"},
    {213, 1228330, "WvW Escort"}, {299, 2278473, "Hover High"}, {42, 3673789, "Kodan Conjured Doorway"},
    {59, 3098865, "Guild Wars 2: Secrets of the Obscure"}, {389, 1032325, "My Story"}, {330, 347230, "Dragon"},
    {340, 961392, "Hero"}, {368, 3307111, "The Midnight King Season"}, {328, 1030011, "Nika"},
    {56, 1322841, "Shadow Assassin Nika"}, {38, 2595060, "Jade Bot"}, {331, 2341832, "Monthly Variety Event: Push"},
};

struct Packs {
    Gw2Dat dat;
    std::vector<MftData> entries;
    std::vector<uint32_t> files;
    std::vector<castlemist::cntc::Pack> parsed;
};

/// The 32 content packs; false when there is no Gw2.dat to read.
bool load(Packs& p, bool parse) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !std::filesystem::exists(path)) return false;
    load_dat_file(p.dat, path);
    for (uint32_t file = 1282830; file <= 1282861; ++file) {
        const uint32_t base = get_by_base_id(p.dat, file);
        if (!base || base > p.dat.mft_data_list.size()) return false;
        const MftData& e = p.dat.mft_data_list[base - 1];
        p.entries.push_back(e);
        p.files.push_back(file);
        if (!parse) continue;
        const std::vector<uint8_t> bytes = castlemist::cmp::decode_entry(read_entry_bytes(path, e), e.compression_flag != 0);
        auto pack = castlemist::cntc::parse_pack(bytes, base, file);
        if (!pack) return false;
        p.parsed.push_back(std::move(*pack));
    }
    return true;
}

} // namespace

CM_TEST(content_text_names_dat, every_field_reads_and_a_moved_one_gives_no_name) {
    Packs p;
    if (!load(p, true)) SKIP_NO_DATA("set GW2_TEST_DAT");
    const cmap::TextSource texts = cmap::text_source_of(p.dat);
    CHECK_EQ(texts.manifest.per_file, 1024u);

    const auto read = [&](int off_by, std::vector<uint32_t>& refused, uint32_t id_off_by = 0) {
        std::vector<cmap::TextNameField> fields(cmap::text_name_fields().begin(), cmap::text_name_fields().end());
        for (cmap::TextNameField& f : fields) f.offset += static_cast<uint32_t>(off_by);
        std::vector<cmap::TextNameAnchor> known(cmap::text_name_anchors().begin(), cmap::text_name_anchors().end());
        for (cmap::TextNameAnchor& a : known) a.id += id_off_by;
        cmap::TextNameScan scan(fields, known);
        for (const castlemist::cntc::Pack& pack : p.parsed)
            for (const castlemist::cntc::Object& o : pack.objects)
                scan.add(o.type, std::span(pack.content).subspan(o.begin, o.end - o.begin));
        cmap::ContentTextNames names = scan.finish(texts, {}, &refused);
        CHECK(!scan.failed());
        return names;
    };
    std::vector<uint32_t> refused;
    const cmap::ContentTextNames names = read(0, refused);
    CHECK(refused.empty());
    for (const auto& k : kKnown) CHECK_EQ(names.name(k.type, k.id), std::string(k.name));
    CHECK(names.size() > 90000);

    // A patch that puts four bytes before a field, or takes them away: every type is refused.
    for (int off_by : {4, -4}) {
        refused.clear();
        CHECK_EQ(read(off_by, refused).size(), size_t{0});
        CHECK_EQ(refused.size(), cmap::text_name_fields().size());
    }
    // The same for the id: the names would be under other things.
    refused.clear();
    CHECK_EQ(read(0, refused, 1).size(), size_t{0});
    CHECK_EQ(refused.size(), cmap::text_name_fields().size());
}

CM_TEST(content_text_names_dat, the_content_map_carries_the_names_through_its_cache) {
    Packs p;
    if (!load(p, false)) SKIP_NO_DATA("set GW2_TEST_DAT");
    struct Clear {
        std::filesystem::path file = std::filesystem::temp_directory_path() / "castlemist_text_names_test.bin";
        ~Clear() {
            cmap::clear();
            std::error_code ec;
            std::filesystem::remove(file, ec);
        }
    } done;
    cmap::clear();
    const cmap::TextSource texts = cmap::text_source_of(p.dat);
    cmap::build(p.dat.file_info.file_path, p.entries, p.files, nullptr, &texts);
    const size_t named = cmap::text_names()->size();
    CHECK(named > 90000);
    CHECK_EQ(cmap::text_names()->name(77, 1290), std::string("Hard to Catch"));
    for (const auto& k : kKnownFiles) {
        bool found = false;
        for (const auto& f : cmap::text_names()->of_file(k.file)) found |= f.type == k.type && cmap::text_names()->text(f) == k.name;
        CHECK_EQ(found ? std::string(k.name) : "missing", std::string(k.name));
    }
    // The professions of the game file, against ones the web API says.
    const auto prof = cmap::professions();
    const auto bit = [](std::string_view name) {
        return static_cast<uint16_t>(1u << (std::find(cmap::kProfessions.begin(), cmap::kProfessions.end(), name) - cmap::kProfessions.begin()));
    };
    size_t specializations = 0, traits = 0, skills = 0;
    prof->each([&](uint32_t type, uint32_t, uint16_t) {
        specializations += type == 386;
        traits += type == 77;
        skills += type == 64;
    });
    std::printf("\n  %zu specializations, %zu traits and %zu skills have a profession\n", specializations, traits, skills);
    CHECK_EQ(specializations, size_t{81});
    CHECK(traits >= 900);
    CHECK(skills >= 1800);
    CHECK_EQ(prof->of(386, 62), bit("Guardian"));   // Firebrand
    CHECK_EQ(prof->of(386, 1), bit("Mesmer"));      // Dueling
    CHECK_EQ(prof->of(77, 1290), bit("Thief"));     // Hard to Catch
    CHECK_EQ(prof->of(66, 10732), uint16_t{0});     // a skin
    // Dueling: /v2/specializations/1 has its icon in file 1012003, its background in 1012057.
    CHECK(prof->role(1012003) == cmap::ImageRole::Icon);
    CHECK(prof->role(1012057) == cmap::ImageRole::Background);

    CHECK(cmap::save(done.file.wstring()));
    cmap::clear();
    CHECK(cmap::text_names()->empty());
    CHECK(cmap::load(done.file.wstring()));
    CHECK_EQ(cmap::text_names()->size(), named);
    CHECK_EQ(cmap::professions()->size(), prof->size());
    CHECK_EQ(cmap::text_names()->name(77, 1290), std::string("Hard to Catch"));

    // Texts that could not be read are not kept as "no names".
    cmap::clear();
    const cmap::TextSource locked;
    cmap::build(p.dat.file_info.file_path, p.entries, p.files, nullptr, &locked);
    CHECK(cmap::built());
    const auto kept = std::filesystem::last_write_time(done.file);
    CHECK(!cmap::save(done.file.wstring()));
    CHECK(kept == std::filesystem::last_write_time(done.file));
}
