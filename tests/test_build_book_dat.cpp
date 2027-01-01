/// @file
/// @brief A build's parts out of the real archive (castlemist/format/build_book.h), and builds that players
///        published made again click by click: the link has to come out the same. Skips without GW2_TEST_DAT.

#include "build_links.h"
#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/build_names.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/tooltip.h"

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace tip = castlemist::tooltip;
namespace chat = castlemist::chat;
using namespace castlemist::build;

namespace {

struct Game {
    Gw2Dat dat;
    std::vector<std::shared_ptr<const castlemist::cntc::Pack>> packs;
    Book book;
};

Game& game() {
    static std::unique_ptr<Game> g;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            auto n = std::make_unique<Game>();
            try {
                load_dat_file(n->dat, path);
                n->packs = tip::read_packs([&](uint32_t f) -> std::vector<uint8_t> {
                    const uint32_t base = get_by_base_id(n->dat, f);
                    if (!base || base > n->dat.mft_data_list.size()) return {};
                    const MftData& e = n->dat.mft_data_list[base - 1];
                    return castlemist::cntc::decompress_cntc(read_entry_bytes(n->dat.file_info.file_path, e), e.compression_flag != 0);
                });
                n->book = read_build_book(n->packs);
                if (!n->packs.empty()) g = std::move(n);
            } catch (const std::exception&) {
            }
        }
    }
    if (!g) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return *g;
}

/// Puts the three utilities of a revenant's legend in the order @p want has.
void order_utilities(BuildLink& b, bool water, const std::array<uint16_t, 3>& want) {
    for (size_t i = 0; i < 3; ++i) b = with_skill(game().book, b, i + 1, water, want[i]);
}

/// The build of @p want, made in the window from an empty one.
BuildLink made_again(const BuildLink& want) {
    const Book& book = game().book;
    BuildLink b = new_build(book, want.profession);
    b.lists = want.lists;
    for (size_t i = 0; i < 3; ++i) {
        b = with_spec(book, b, i, want.specs[i].id);
        for (size_t c = 0; c < 3; ++c)
            if (want.specs[i].picks[c]) b = with_trait(b, i, c, want.specs[i].picks[c] - 1u);
    }
    if (want.profession == BuildLink::kRevenant) {
        for (const bool water : {false, true}) {
            const size_t first = water ? 2 : 0, resting = water ? 3 : 0;
            if (!want.own[first]) continue;
            b = with_legend(book, b, first, want.own[first + 1]);
            b = with_legend(book, b, first + 1, want.own[first]);
            order_utilities(b, water, {want.inactive(resting), want.inactive(resting + 1), want.inactive(resting + 2)});
            b = with_legend(book, b, first, want.own[first]);
            order_utilities(b, water, {want.skills[2 + water], want.skills[4 + water], want.skills[6 + water]});
        }
    } else {
        for (const bool water : {false, true})
            for (size_t slot = 0; slot < kSlots; ++slot) b = with_skill(book, b, slot, water, want.skills[2 * slot + water]);
        for (size_t i = 0; i < 4; ++i) b = with_pet(book, b, i, want.own[i]);
    }
    for (const uint16_t w : want.weapons) b = with_weapon(book, b, w);
    b.variants = want.variants;   // picked at a weapon master's, not in the build window
    return b;
}

} // namespace

CM_TEST(build_book_dat, every_part_is_there) {
    const Book& b = game().book;
    std::printf("    %zu specializations, %zu skills, %zu pets, %zu weapons\n", b.specs.size(), b.skills.size(), b.pets.size(), b.weapons.size());
    CHECK(b.specs.size() >= 81 && b.pets.size() >= 67 && b.weapons.size() >= 17);
    for (const Spec& s : b.specs) {
        CHECK(s.name_text && s.icon && s.background);
        for (const uint32_t t : s.majors) CHECK(t && b.trait_at.contains(t));
        for (const uint32_t t : s.minors) CHECK(t && b.trait_at.contains(t));
    }
    for (const Skill& s : b.skills) CHECK(s.skill && b.skill_at.contains(s.skill));
    for (const Pet& p : b.pets) CHECK(p.name_text && p.icon && (p.land || p.water));
    for (const uint16_t w : chat::weapon_types()) CHECK(b.weapon(w) != nullptr);
    for (uint8_t p = 1; p <= 9; ++p) {
        const BuildLink n = new_build(b, p);
        CHECK(problems(b, n).empty());
        CHECK_EQ(specs_for(b, n, 0).size(), size_t(5));
        CHECK(specs_for(b, n, 2).size() >= 9 && weapons_for(b, p).size() >= 7);
        if (p != BuildLink::kRevenant) CHECK(skills_for(b, n, 0, false).size() >= 4 && skills_for(b, n, 1, false).size() >= 20 && skills_for(b, n, 4, false).size() >= 3);
    }
    // An elementalist's staff in fire starts with the Fireball; every weapon of theirs has the four elements.
    const BuildLink e = new_build(b, 6);
    CHECK_EQ(weapon_rows(b, e, 89).at(0).skills[0], 5491u);
    for (const uint16_t w : weapons_for(b, 6)) CHECK_EQ(weapon_rows(b, e, w).size(), size_t(4));
}

CM_TEST(build_book_dat, names_pictures_and_locked_texts_as_in_the_tooltips) {
    Game& g = game();
    const auto source = castlemist::cmap::text_source_of(g.dat);
    castlemist::cmap::GameTexts texts(source);
    const Names names = read_names(g.book, texts);
    tip::Tooltips tips(g.packs, 0, source);
    size_t locked = 0, other = 0;
    const auto check = [&](uint32_t type, const auto& at, const auto& all) {
        for (const auto& [id, from] : at) {
            const tip::Tooltip t = tips.make_in(from.at.pack_file_id, from.at.offset);
            const Named& n = Names::of(all, id);
            const bool same = t.name == n.name && t.icon == n.icon && t.text_locked == n.text_locked;
            if (!same) std::printf("    %s %u: \"%s\" %u %d, tooltip \"%s\" %u %d\n", type == tip::kSkill ? "skill" : "trait", id, n.name.c_str(), n.icon, n.text_locked,
                                   t.name.c_str(), t.icon, t.text_locked);
            other += !same;
            locked += n.text_locked;
        }
    };
    check(tip::kSkill, g.book.skill_at, names.skills);
    check(tip::kTrait, g.book.trait_at, names.traits);
    std::printf("    %zu skills, %zu traits, %zu descriptions locked\n", names.skills.size(), names.traits.size(), locked);
    CHECK_EQ(other, size_t(0));
    for (const auto& [id, n] : names.specs) CHECK(!n.name.empty() && !n.about.empty());
    for (const auto& [id, n] : names.pets) CHECK(!n.name.empty() && n.name.find("Pet ") != 0);
}

CM_TEST(build_book_dat, published_builds_made_click_by_click_give_the_same_link) {
    const Book& book = game().book;
    for (const char* link : kKnownBuildLinks) {
        const BuildLink want = *read_pasted(link).build;
        const std::string made = chat::encode_build(made_again(want));
        if (made != link) std::printf("    %s\n    %s\n", link, made.c_str());
        CHECK_EQ(made, std::string(link));
        for (const std::string& p : problems(book, want)) std::printf("    %s: %s\n", link, p.c_str());
        CHECK(problems(book, want).empty());
        for (const uint16_t w : want.weapons) CHECK(!weapon_rows(book, want, w).empty());
    }
}
