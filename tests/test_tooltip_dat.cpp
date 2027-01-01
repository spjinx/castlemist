/// @file
/// @brief The game's tooltips (tooltip.h) against numbers the live game and the web API give.
///        Skips without GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/content_text_names.h"
#include "castlemist/format/tooltip.h"

#include <cstdlib>
#include <memory>
#include <string>

namespace tip = castlemist::tooltip;
namespace cmap = castlemist::cmap;

namespace {

struct Game {
    Gw2Dat dat;
    std::vector<std::shared_ptr<const castlemist::cntc::Pack>> packs;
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
                if (!n->packs.empty()) g = std::move(n);
            } catch (const std::exception&) {
            }
        }
    }
    if (!g) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return *g;
}
tip::Tooltip make(uint32_t type, uint32_t id, tip::Mode mode = tip::Mode::PvE, uint32_t language = 0) {
    static std::unique_ptr<tip::Tooltips> tips[6];
    Game& g = game();
    if (!tips[language]) tips[language] = std::make_unique<tip::Tooltips>(g.packs, 0, cmap::text_source_of(g.dat, language));
    return tips[language]->make(type, id, {mode, {}, {}});
}
bool has(const tip::Tooltip& t, const std::string& line) {
    for (const tip::Line& l : t.lines)
        if (l.text.find(line) != std::string::npos) return true;
    return false;
}

} // namespace

CM_TEST(tooltip_dat, skills) {
    const tip::Tooltip t = make(tip::kSkill, 5491);
    CHECK_EQ(t.title(), std::string("Fireball"));
    CHECK(has(t, "Damage: 372") && has(t, "Burning(1s)") && has(t, "Number of Targets: 3") && has(t, "Radius: 180") && has(t, "Range: 1,200"));
    CHECK(!t.needs.empty() && t.needs[0] == "Only for: Elementalist");
    const tip::Tooltip frost = make(tip::kSkill, 5487, tip::Mode::WvW);
    CHECK(!frost.corner.empty() && frost.corner.back().value == "15 seconds" && frost.corner.back().pve == "12 seconds");
}

CM_TEST(tooltip_dat, the_other_languages) {
    CHECK_EQ(make(tip::kSkill, 5491, tip::Mode::PvE, 2).title(), std::string("Boule de feu"));
    CHECK_EQ(make(tip::kSkill, 5491, tip::Mode::PvE, 3).title(), std::string("Feuerball"));
    CHECK_EQ(make(tip::kSkill, 5491, tip::Mode::PvE, 4).title(), std::string("Bola de fuego"));
    CHECK_EQ(make(tip::kSkill, 5491, tip::Mode::PvE, 5).title(), std::string("炽热火球"));
    CHECK(has(make(tip::kSkill, 5491, tip::Mode::PvE, 3), "Reichweite: 1.200"));
}

CM_TEST(tooltip_dat, buffs) {
    const tip::Tooltip fury = make(tip::kSkill, 725);
    CHECK(fury.buff && has(fury, "+25% Critical Chance"));
    CHECK(has(make(tip::kSkill, 725, tip::Mode::PvP), "+20% Critical Chance"));
    CHECK(has(make(tip::kSkill, 740), "30 Power") && has(make(tip::kSkill, 740), "30 Condition Damage"));
    CHECK(has(make(tip::kSkill, 737), "131 "));
}

CM_TEST(tooltip_dat, traits_and_items) {
    CHECK_EQ(make(tip::kTrait, 1657).title(), std::string("Burst Mastery"));
    CHECK(has(make(tip::kTrait, 1657), "Swiftness(3s)"));
    const tip::Tooltip gun = make(tip::kItem, 14684);
    CHECK(has(gun, "Weapon Strength: 802 - 886") && has(gun, "+211 Toughness") && has(gun, "+151 Power"));
    CHECK(has(make(tip::kItem, 35999), "Defense: 314"));
    CHECK(has(make(tip::kItem, 12140), "Nourishment(30 m): Gain Health Every Second"));
}

CM_TEST(tooltip_dat, names_of_items_from_skin_stat_set_and_upgrade) {
    CHECK_EQ(make(tip::kItem, 6860).title(), std::string("Mighty Duelist Mask"));
    CHECK_EQ(make(tip::kItem, 6860, tip::Mode::PvE, 3).title(), std::string("Mächtige Duellanten-Maske"));
    CHECK_EQ(make(tip::kItem, 6860, tip::Mode::PvE, 4).title(), std::string("Máscara de duelista poderosa"));
    CHECK_EQ(make(tip::kItem, 45943, tip::Mode::PvE, 2).title(), std::string("Hache de destructeur assassin"));
    CHECK_EQ(make(tip::kItem, 63528).title(), std::string("Whisper's Secret Hammer"));   // the skin hides both words
    CHECK_EQ(make(tip::kItem, 91368).title(), std::string("Holographic Hunter"));
    const tip::Tooltip strap = make(tip::kItem, 82201);
    CHECK_EQ(strap.title(), std::string("Cleric's Backpack Strap of Sapphire"));
    CHECK(!strap.lines.empty() && !strap.lines.back().section.empty());
    CHECK(has(make(tip::kItem, 39269), "+157 Toughness"));   // 125, and 32 from the buff of its stat set
}

CM_TEST(tooltip_dat, a_trait_can_keep_its_text_in_its_buff) {
    CHECK_EQ(make(tip::kTrait, 2071).text, std::string("Using a Beast ability grants you offensive boons."));
}

CM_TEST(tooltip_dat, every_skill_trait_and_item_can_be_made) {
    size_t lines = 0;
    for (const uint32_t type : {tip::kTrait, tip::kSkill, tip::kItem}) {
        Game& g = game();
        tip::Tooltips tips(g.packs, 0, cmap::text_source_of(g.dat));
        const std::vector<uint32_t> ids = tips.ids(type);
        CHECK(ids.size() > 900);
        for (size_t i = 0; i < ids.size(); i += type == tip::kTrait ? 1 : 23) {
            const tip::Tooltip t = tips.make(type, ids[i], {tip::Mode::PvP, {}, {}});
            CHECK(t.found && !t.title().empty());
            lines += t.lines.size();
        }
    }
    CHECK(lines > 3000);
}
