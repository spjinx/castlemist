/// @file
/// @brief The NPC window's facts on the real archive: names, voice lines and scenes
///        (castlemist/ui/shell_npc_facts.h). Prints what it found; the checks are what every
///        game version must keep. Needs GW2_TEST_DAT and GW2_TEST_INDEX_DB; skips without them.

#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/npc/creature_book.h"
#include "castlemist/ui/shell_npc_facts.h"
#include "castlemist/ui/shell_textpack.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;

namespace {

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
bool never() { return false; }

} // namespace

CM_TEST(ui_shell_npc, the_real_archive_names_npcs_and_gives_them_voices_and_scenes_dat) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat and an index of it");
    const char* dat_path = std::getenv("GW2_TEST_DAT");
    const char* index_path = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat_path || !std::filesystem::exists(dat_path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!index_path || !std::filesystem::exists(index_path)) SKIP_NO_DATA("set GW2_TEST_INDEX_DB");
    std::vector<uint32_t> scenes;
    {
        Gw2Dat dat;
        load_dat_file(dat, dat_path);
        std::string error;
        if (!castlemist::db::open(std::filesystem::path(index_path).wstring(), error)) SKIP_NO_DATA("the index did not open: " + error);
        castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
        const bool usable = castlemist::db::usable_for_archive(nullptr);
        for (uint32_t b : castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000)) {
            const std::vector<uint32_t> f = get_by_file_id(dat, b);
            if (!f.empty()) scenes.push_back(*std::min_element(f.begin(), f.end()));
        }
        castlemist::db::close();
        if (!usable) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not for this Gw2.dat");
    }
    auto t0 = std::chrono::steady_clock::now();
    shell::PackBrowser pack;
    pack.open_voice_table(dat_path, never);
    std::fprintf(stderr, "  open the texts and voices: %.0f ms, %zu languages\n", ms_since(t0), pack.languages().size());

    t0 = std::chrono::steady_clock::now();
    const auto read = [&](uint32_t f) { return pack.read_file(f); };
    auto facts = shell::scan_npc_facts(read, {}, never);
    std::fprintf(stderr, "  content packs: %.0f ms\n", ms_since(t0));
    t0 = std::chrono::steady_clock::now();
    castlemist::npc::CreatureBookScan scan;
    facts = shell::scan_npc_facts(read, scenes, never, {}, &scan);
    CHECK(facts.has_value());
    if (!facts) return;
    std::fprintf(stderr, "  packs and %zu scenes: %.0f ms, %u did not read\n", scenes.size(), ms_since(t0), facts->unread);
    CHECK(!facts->names_moved);
    {
        namespace npc = castlemist::npc;
        t0 = std::chrono::steady_clock::now();
        npc::CreatureBook book = scan.finish();
        std::fprintf(stderr, "  creature book: put together in %.0f ms\n", ms_since(t0));
        size_t ranks[npc::kRanks] = {}, skilled = 0, from[4] = {}, family = 0, folder = 0, bars = 0, sized = 0, uses[5] = {}, most = 0;
        for (const npc::Creature& c : book.creatures) {
            ++ranks[static_cast<size_t>(c.rank)];
            skilled += c.skills > c.buffs;
            family += c.family >= 0;
            folder += c.folder >= 0;
            bars += c.break_bar;
            sized += c.size > 0;
            most = std::max<size_t>(most, c.skills);
            for (int k = 0; k < 5; ++k) uses[k] += c.uses >> k & 1;
            for (const npc::CreatureSkill& s : book.skills_of(c)) ++from[static_cast<size_t>(s.from)];
        }
        std::fprintf(stderr, "  %zu creatures: ranks %zu %zu %zu %zu %zu %zu; %zu with a skill (at most %zu); rows from lists %zu, weapons %zu, own %zu, effects %zu\n",
                     book.creatures.size(), ranks[0], ranks[1], ranks[2], ranks[3], ranks[4], ranks[5], skilled, most, from[0], from[1], from[2], from[3]);
        std::fprintf(stderr, "  %zu with a family (%zu families), %zu with a folder (%zu folders), %zu with a break bar, %zu with a size; mini %zu, pet %zu, mount %zu, summon %zu, form %zu; %zu skills, %zu texts\n",
                     family, book.families.size(), folder, book.folders.size(), bars, sized, uses[0], uses[1], uses[2], uses[3], uses[4], book.skill_facts.size(), book.texts().size());
        CHECK_EQ(book.unread, uint32_t(0));
        CHECK(book.creatures.size() > 23000 && skilled > 20000 && family > 20000 && bars > 2000 && ranks[4] > 1000 && uses[0] > 900 && uses[1] > 60);
        const npc::Creature* boss = book.find(16123);
        CHECK(boss && boss->rank == npc::Rank::Legendary && boss->break_bar);
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm-creature-book-dat.bin";
        book.revision = "test";
        t0 = std::chrono::steady_clock::now();
        CHECK(npc::save_creature_book(book, file));
        const double save_ms = ms_since(t0);
        t0 = std::chrono::steady_clock::now();
        const auto back = npc::load_creature_book(file, "test");
        std::fprintf(stderr, "  its file: %llu bytes, saved in %.0f ms, read in %.0f ms\n", static_cast<unsigned long long>(std::filesystem::file_size(file)), save_ms, ms_since(t0));
        CHECK(back && back->creatures == book.creatures && back->skills == book.skills);
        std::filesystem::remove(file);
    }

    size_t named = 0, about = 0, speaking = 0, in_scene = 0, lines = 0, most = 0, casts = 0;
    std::vector<uint32_t> names, says;
    for (const shell::NpcFact& f : facts->npcs) {
        named += f.name_text != 0;
        about += f.about_text != 0;
        speaking += !f.lines.empty();
        in_scene += !f.scenes.empty();
        casts += f.scenes.size();
        lines += f.lines.size();
        most = std::max(most, f.lines.size());
        if (f.name_text) names.push_back(f.name_text);
        says.insert(says.end(), f.lines.begin(), f.lines.end());
    }
    std::set<uint32_t> distinct(says.begin(), says.end());
    says.assign(distinct.begin(), distinct.end());
    std::fprintf(stderr, "  %zu NPCs: %zu with a name number, %zu with a description, %zu speak (%zu lines, %zu texts, at most %zu), %zu in a scene (%zu)\n",
                 facts->npcs.size(), named, about, speaking, lines, says.size(), most, in_scene, casts);
    CHECK(named > 20000 && speaking > 100 && in_scene > 10);

    for (int lang = 0; lang < static_cast<int>(pack.languages().size()); ++lang) {
        CHECK(pack.set_language(lang));
        t0 = std::chrono::steady_clock::now();
        const auto n = pack.texts(names, never);
        const double names_ms = ms_since(t0);
        t0 = std::chrono::steady_clock::now();
        const auto s = pack.texts(says, never);
        const auto count = [](const std::vector<shell::PackName>& v) {
            size_t open = 0, locked = 0;
            for (const auto& t : v) {
                if (t.locked) ++locked;
                else if (!t.text.empty()) ++open;
            }
            return std::pair(open, locked);
        };
        const auto [n_open, n_locked] = count(n);
        const auto [s_open, s_locked] = count(s);
        std::fprintf(stderr, "  language %d: names %zu open, %zu locked (%.0f ms); lines %zu open, %zu locked (%.0f ms)\n", lang, n_open,
                     n_locked, names_ms, s_open, s_locked, ms_since(t0));
        if (lang == 0) CHECK(n_open > 500);
    }

    const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm-T127-facts.bin";
    facts->revision = "test";
    t0 = std::chrono::steady_clock::now();
    CHECK(shell::save_npc_facts(*facts, file));
    const double save_ms = ms_since(t0);
    t0 = std::chrono::steady_clock::now();
    const auto back = shell::load_npc_facts(file, "test");
    std::fprintf(stderr, "  cache: %llu bytes, saved in %.0f ms, read in %.0f ms\n",
                 static_cast<unsigned long long>(std::filesystem::file_size(file)), save_ms, ms_since(t0));
    CHECK(back && back->npcs == facts->npcs);
    CHECK(!shell::load_npc_facts(file, "another"));
    std::filesystem::remove(file);
}
