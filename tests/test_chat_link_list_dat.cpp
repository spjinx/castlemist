/// @file
/// @brief Real-data checks for the list of chat links (castlemist/format/chat_link_list.h):
///        the counts, every link read back, objects the web API names, and `gw2dat_cli chat-links`.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/chat_link_list.h"
#include "castlemist/format/chat_link_texts.h"
#include "castlemist/format/chat_link_words.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::chat;

namespace {

const std::string& dat_path() {
    static const std::string path = [] {
        const char* p = std::getenv("GW2_TEST_DAT");
        return !test::gate_data_free() && p && std::filesystem::exists(p) ? std::string(p) : std::string();
    }();
    if (path.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return path;
}

const LinkListLoad& loaded() {
    static LinkListLoad got = [] {
        Gw2Dat dat;
        load_dat_file(dat, dat_path());
        const cmap::TextSource texts = cmap::text_source_of(dat);
        const auto start = std::chrono::steady_clock::now();
        LinkListLoad l = load_link_list([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        }, {}, {}, &texts);
        std::printf("  read in %lld ms\n",
                    static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()));
        return l;
    }();
    return got;
}

std::string name_of(const LinkRow& r) {
    const bool recipe = r.kind == kRecipeLinks;
    return loaded().names->name(link_kinds()[recipe ? kItemLinks : r.kind].type, recipe ? r.target : r.id);
}

} // namespace

CM_TEST(chat_links_dat, has_every_object_and_every_link_reads_back) {
    dat_path();
    const LinkListLoad& got = loaded();
    CHECK(got.list != nullptr);
    if (!got.list) return;
    const LinkList& l = *got.list;
    // At least these: an update adds more.
    constexpr size_t kAtLeast[kLinkKinds] = {110383, 81362, 15625, 14279, 10112, 4244, 2425, 139};
    for (size_t k = 0; k < kLinkKinds; ++k) {
        const auto [first, end] = l.of_kind(k);
        size_t marks[kLinkMarks]{}, used = 0;
        for (size_t i = first; i < end; ++i) {
            ++marks[static_cast<size_t>(LinkList::mark(l.rows()[i], name_of(l.rows()[i])))];
            used += l.rows()[i].users != 0;
        }
        std::printf("  %-12s %6zu: used by something %zu; named and in use %zu, named %zu, locked %zu, no name %zu, test %zu\n", link_kinds()[k].many,
                    end - first, used, marks[0], marks[1], marks[2], marks[3], marks[4]);
        CHECK(end - first >= kAtLeast[k]);
        CHECK(marks[0] > 0);
    }
    size_t bad = 0;
    for (size_t i = 0; i < l.rows().size(); ++i) {
        const LinkRow& r = l.rows()[i];
        const Decoded d = decode(l.link(r));
        bad += !d.ok || d.header != link_kinds()[r.kind].header || d.primary_id != r.id || l.find(r.kind, r.id) != static_cast<int>(i);
    }
    CHECK_EQ(bad, size_t{0});
}

CM_TEST(chat_links_dat, objects_are_what_the_web_api_says) {
    dat_path();
    if (!loaded().list) return;
    const LinkList& l = *loaded().list;
    const auto row = [&](size_t kind, uint32_t id) {
        const int at = l.find(kind, id);
        CHECK(at >= 0);
        return at < 0 ? LinkRow{} : l.rows()[static_cast<size_t>(at)];
    };
    const LinkRow claymore = row(kItemLinks, 46762);   // Zojja's Claymore: an ascended weapon of level 80
    CHECK_EQ(int(claymore.what), 24);
    CHECK_EQ(int(claymore.rarity), 6);
    CHECK_EQ(int(claymore.level), 80);
    CHECK_EQ(int(row(kItemLinks, 24575).what), 23);    // a sigil
    CHECK_EQ(row(kRecipeLinks, 1).target, 19713u);     // /v2/recipes/1: output_item_id
    CHECK_EQ(row(kTraitLinks, 1290).text != 0, true);
    size_t points = 0, recipes = 0;
    for (const LinkRow& r : l.rows()) {
        if (r.kind == kMapPointLinks) points += r.target && map_point_name(r.what);
        if (r.kind == kRecipeLinks) recipes += r.target != 0;
    }
    CHECK_EQ(points, l.of_kind(kMapPointLinks).second - l.of_kind(kMapPointLinks).first);
    CHECK_EQ(recipes, l.of_kind(kRecipeLinks).second - l.of_kind(kRecipeLinks).first);
}

namespace {
LinkWords words() {
    static Gw2Dat dat;
    static const cmap::TextSource texts = [] {
        load_dat_file(dat, dat_path());
        return cmap::text_source_of(dat);
    }();
    LinkWords w;
    w.facts = loaded().facts.get();
    w.name = [](uint32_t type, uint32_t id) { return loaded().names->name(type, id); };
    w.text = [](uint32_t text) { return read_texts(texts, {{text, 0}}).front().words; };
    return w;
}
std::string value(const Decoded& link, const std::string& label) {
    for (const LinkPart& p : link_parts(link, words()))
        if (p.label == label) return p.value;
    return "(no such line)";
}
} // namespace

// The wiki's samples and the web API's facts, from the archive alone.
CM_TEST(chat_links_dat, reads_links_without_a_list_in_words) {
    dat_path();
    if (!loaded().facts) return;
    CHECK_EQ(link_title(decode("[&AwcBAAA=]"), words()), std::string("Wildflame Caverns"));       // 263 in the wiki's list of texts
    CHECK_EQ(link_title(decode("[&A30FAAA=]"), words()), std::string("Undead Harpy Unarmed"));    // 1405
    CHECK_EQ(link_title(decode("[&DAYAAAAmAAAA]"), words()), std::string("Speldan Clearcut (Red Mill)"));
    const Decoded travel = decode(
        "[&EH4AHQAdAPMETQECAAEAAQABAAEAYQA/BrsBpwY5BYEASwBDANwBVQaYAHsBZACFALwChwHcAS4GPQY7BhgDPwaUBlgCmwYlARkAaQYuBl0G5gI/BkoFSgVtBhEDPwZjAmAF9wSaAXgBAQABAAEAjQEYAAEAAQABAP8P]");
    size_t named = 0, dyes = 0;
    for (const LinkPart& p : link_parts(travel, words())) {
        named += p.id && !p.value.ends_with(" " + std::to_string(p.id));
        for (const std::string& d : p.dye_names) dyes += !d.empty() && !d.starts_with("Dye ");
    }
    CHECK_EQ(named, size_t{12});
    CHECK(dyes > 30);

    BuildLink b;
    b.profession = BuildLink::kRanger;
    b.specs[0] = {8, {1, 2, 3}};
    b.skills[0] = 121;   // /v2/professions/Ranger: skills_by_palette
    b.skills[2] = 154;
    b.skills[8] = 192;
    b.own[0] = 59;
    const Decoded build = decode(encode_build(b));
    CHECK_EQ(value(build, "Specialization 1"), std::string("Marksmanship"));
    CHECK_EQ(value(build, "Utility 1"), std::string("Signet of the Hunt"));
    CHECK_EQ(value(build, "Elite"), std::string("Entangle"));
    BuildLink r;
    r.profession = BuildLink::kRevenant;
    r.own[0] = 1, r.own[1] = 2;
    r.skills[0] = 4572;
    const Decoded rev = decode(encode_build(r));
    CHECK_EQ(value(rev, "Legend 1"), std::string("Legendary Dragon Stance"));
    CHECK_EQ(value(rev, "Heal").find("Skill place"), std::string::npos);

    const LinkFacts& f = *loaded().facts;
    CHECK(f.specializations.size() >= 81 && f.pets.size() >= 67 && f.objectives.size() >= 131);
    size_t traits = 0;
    for (const auto& s : f.specializations) traits += static_cast<size_t>(std::ranges::count_if(s.traits, [](uint32_t t) { return t != 0; }));
    CHECK_EQ(traits, f.specializations.size() * 9);
    for (uint8_t i = 1; i <= kLegends; ++i) CHECK(loaded().list->find(kSkillLinks, legend(i)->skill) >= 0);
    CHECK(f.suffixes.contains(24615));   // Superior Sigil of Force
}

#ifdef CM_GW2DAT_CLI
CM_TEST(chat_links_dat, cli_reads_one_link) {
    const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" chat-link --dat \"" + dat_path() + "\" --link \"[&DAYAAAAmAAAA]\" 2>NUL\"";
    std::string out;
    FILE* p = _popen(cmd.c_str(), "rb");
    CHECK(p != nullptr);
    if (!p) return;
    char buf[4096];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    CHECK_EQ(_pclose(p), 0);
    CHECK(out.starts_with("WvW objective: Speldan Clearcut (Red Mill)"));
    CHECK(out.find("Eternal Battlegrounds") != std::string::npos);
}
CM_TEST(chat_links_dat, cli_prints_a_line_for_each_link) {
    const auto run = [&](const std::string& args, int& rc) {
        const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" chat-links --dat \"" + dat_path() + "\" " + args + " 2>NUL\"";
        std::string out;
        FILE* p = _popen(cmd.c_str(), "rb");
        if (!p) return out;
        char buf[4096];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
        rc = _pclose(p);
        std::erase(out, '\r');
        return out;
    };
    int rc = -1;
    const std::string out = run("--kind traits --name \"hard to catch\"", rc);
    CHECK_EQ(rc, 0);
    CHECK(out.starts_with(encode_id(0x07, 1290) + "\tTrait\t1290\t"));
    CHECK(out.ends_with("\tHard to Catch\n"));
    run("--kind coins", rc);
    CHECK(rc != 0);
}
#endif
