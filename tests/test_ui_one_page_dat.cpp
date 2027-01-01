/// @file
/// @brief Real-data checks for the pages of "All about it" (castlemist/ui/one_page.h).
///        Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB, and skips without them.
///        CM_ONE_PAGE_LIST: a file with lines "kind number" (or a content type's number and an id);
///        each page goes to the folder CM_ONE_PAGE_OUT as plain text.

#include "armor_real_data.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/one_page.h"
#include "castlemist/world/map_markers.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace castlemist;
using namespace castlemist::ui::shell;
using Kind = OneSection::Kind;

namespace {

double since(std::chrono::steady_clock::time_point t) { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count(); }

struct Real {
    Gw2Dat dat;
    OneFacts facts;
    std::unique_ptr<OneArchive> archive;

    OnePage page(const PageThing& t) { return make_one_page(t, facts, archive->ask(dat, true)); }
};

Real& real() {
    static Real* ready = nullptr;
    if (ready) return *ready;
    const std::string path = test_armor::real_data().dat_path;   // the index and the content map; skips without them
    static Real r;
    load_dat_file(r.dat, path);
    const cmap::TextSource texts = cmap::text_source_of(r.dat);
    const OneSource source{[](uint32_t file) -> std::vector<uint8_t> {
                               uint32_t base = 0, row = 0;
                               if (!mft_row_of_file_id(r.dat, file, base, row)) return {};
                               return read_entry(r.dat.file_info.file_path, r.dat.mft_data_list[row]);
                           },
                           texts, [](const std::function<bool()>& stop) { return world::read_map_markers(r.dat, 6, stop); }};
    for (size_t i = 0; i < kOneParts; ++i) {
        const auto t = std::chrono::steady_clock::now();
        CHECK(read_one_part(static_cast<OnePart>(i), source, r.facts));
        std::printf("  %s: %.0f ms\n", part_word(static_cast<OnePart>(i)), since(t));
    }
    for (const std::string& e : r.facts.errors) std::printf("  error: %s\n", e.c_str());
    // The maps' names as the markers have them: enough here.
    std::vector<format::MapName> maps;
    if (r.facts.stories)
        for (const story::Map& m : r.facts.stories->maps) maps.push_back({m.id, m.file, 0, cmap::GameTexts(texts).read(m.name_text).text, ""});
    r.archive = std::make_unique<OneArchive>(texts, nullptr, std::make_shared<const format::MapNames>(std::move(maps)));
    ready = &r;
    return r;
}

const OneRow* row(const OnePage& p, Kind kind, const std::string& label) {
    const OneSection* s = p.section(kind);
    if (!s) return nullptr;
    const auto it = std::ranges::find(s->rows, label, &OneRow::label);
    return it == s->rows.end() ? nullptr : &*it;
}

} // namespace

CM_TEST(one_page_dat, all_parts_read) {
    Real& r = real();
    CHECK(r.facts.all());
    CHECK(r.facts.errors.empty());
    CHECK(r.facts.links && r.facts.recipes && r.facts.achievements && r.facts.gems && r.facts.collectibles && r.facts.more);
    CHECK(r.facts.stories && r.facts.forms && r.facts.markers && r.facts.web && r.facts.skills && r.facts.creatures && r.facts.tips);
    if (r.facts.web) CHECK(r.facts.web->gadgets.gadgets > 0);
}

CM_TEST(one_page_dat, a_legendary_weapon_says_how_it_is_made_and_how_it_looks) {
    const OnePage p = real().page({favorite::kItem, 30703});   // Sunrise
    CHECK(p.there);
    CHECK_EQ(p.title, std::string("Sunrise"));
    CHECK_EQ(p.link, std::string("[&AgHvdwAA]"));
    CHECK(p.line.find("Greatsword") != std::string::npos);
    CHECK(one_page_text(p).find("Superior Sigil of Strength: ") != std::string::npos);
    CHECK(p.model != 0);
    CHECK(p.picture != 0);
    CHECK(row(p, Kind::Looks, "Look") != nullptr);
    CHECK(p.section(Kind::Files) != nullptr);
    CHECK(row(p, Kind::Object, "This object") != nullptr);
}

CM_TEST(one_page_dat, a_raw_material_is_used_in_recipes) {
    const OnePage p = real().page({favorite::kItem, 19685});   // Orichalcum Ingot
    CHECK(p.there);
    CHECK(row(p, Kind::From, "Recipe") != nullptr);
    CHECK(row(p, Kind::For, "Used in") != nullptr);
}

CM_TEST(one_page_dat, a_skill_a_creature_and_a_map_have_pages) {
    const OnePage skill = real().page({favorite::kSkill, 5491});   // Fireball
    CHECK(skill.there);
    CHECK(row(skill, Kind::About, "On the skill bar") != nullptr);
    CHECK(skill.section(Kind::Looks) != nullptr);
    const auto& book = *real().facts.creatures;
    for (const npc::Creature& c : book.creatures)
        if (c.skills > 3) {
            const OnePage p = real().page({favorite::kNpc, c.id});
            CHECK(p.there);
            CHECK(row(p, Kind::About, "Rank") != nullptr);
            CHECK(p.section(Kind::Skills) != nullptr);
            CHECK(!p.notes.empty());
            break;
        }
    const OnePage map = real().page({page::kMap, 15});   // Queensdale
    CHECK(map.there);
    CHECK(row(map, Kind::World, "Waypoint") != nullptr);
}

CM_TEST(one_page_dat, a_thing_of_the_world_has_a_page_and_its_model_leads_there) {
    const OnePage p = real().page({page::kGadget, 10824});
    CHECK(p.there);
    CHECK_EQ(p.title, std::string("Jade Battery"));
    CHECK(p.model != 0);
    CHECK(row(p, Kind::Object, "This object") != nullptr);
    const OnePage file = real().page({"file", p.model});
    const OneSection* s = file.section(Kind::Object);
    CHECK(s && std::ranges::any_of(s->rows, [](const OneRow& r) { return r.page == PageThing{page::kGadget, 10824}; }));
}

CM_TEST(one_page_dat, pages_are_made_quickly) {
    Real& r = real();
    for (const auto& [kind, id] : {std::pair{favorite::kItem, 30703}, {favorite::kItem, 19976}, {favorite::kSkill, 5491}, {page::kMap, 15}}) {
        r.page({kind, id});
        const auto t = std::chrono::steady_clock::now();
        const OnePage p = r.page({kind, id});
        const double ms = since(t);
        std::printf("  %s: %.0f ms\n", p.title.c_str(), ms);
        CHECK(ms < 2000);
    }
}

CM_TEST(one_page_dat, pages_of_a_list) {
    const char *list = std::getenv("CM_ONE_PAGE_LIST"), *out = std::getenv("CM_ONE_PAGE_OUT");
    if (!list || !out) SKIP_OPT_IN("CM_ONE_PAGE_LIST and CM_ONE_PAGE_OUT are not set");
    Real& r = real();
    std::ifstream in(list);
    for (std::string line; std::getline(in, line);) {
        std::istringstream s(line);
        std::string kind;
        int64_t id = 0;
        if (!(s >> kind >> id)) continue;
        PageThing t{kind, id};
        if (kind.find_first_not_of("0123456789") == std::string::npos) t = page_of_content(static_cast<uint32_t>(std::stoul(kind)), static_cast<uint32_t>(id));
        const auto start = std::chrono::steady_clock::now();
        const OnePage p = r.page(t);
        std::ofstream(std::filesystem::path(out) / (kind + "_" + std::to_string(id) + ".txt"), std::ios::binary)
            << one_page_text(p) << "\nthere " << p.there << " model " << p.model << " picture " << p.picture << " made " << p.made.has_value() << " ms " << since(start) << "\n";
    }
}
