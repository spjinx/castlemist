/// @file
/// @brief Jade bots, mail carriers, magic doors, rods, tools and finishers out of the content packs
///        (castlemist/format/more_skins.h), on made-up packs.

#include "more_skins_fixture.h"
#include "test_framework.h"

using namespace castlemist;
using namespace castlemist::collect;

namespace {

const MoreSkins& all() {
    static const MoreSkins got = test::MoreContent().load();
    return got;
}
const MoreSkin& of(MoreKind kind, uint32_t id) {
    static const MoreSkin none;
    for (const MoreSkin& s : all().list)
        if (s.kind == kind && s.id == id) return s;
    return none;
}
using Files = std::vector<uint32_t>;

} // namespace

CM_TEST(more_skins, are_listed_by_kind_and_id) {
    CHECK(all().error.empty());
    std::vector<std::pair<MoreKind, uint32_t>> got;
    for (const MoreSkin& s : all().list) got.emplace_back(s.kind, s.id);
    // The armor skin is not among them.
    CHECK(got == (std::vector<std::pair<MoreKind, uint32_t>>{{MoreKind::JadeBot, 2}, {MoreKind::MailCarrier, 3}, {MoreKind::Door, 4}, {MoreKind::FishingRod, 500},
                                                            {MoreKind::Tool, 501}, {MoreKind::Tool, 503}, {MoreKind::Finisher, 6}}));
}

CM_TEST(more_skins, jade_bot_has_its_effect_s_model_and_its_oldest_item) {
    const MoreSkin& s = of(MoreKind::JadeBot, 2);
    CHECK_EQ(s.name_text, 11u);
    CHECK_EQ(s.about_text, 12u);
    CHECK_EQ(s.icon, 100u);
    CHECK(s.models == Files{200});
    CHECK_EQ(s.item, 80u);        // of the two that give it, whichever link names it
    CHECK_EQ(s.item_text, 51u);
}

CM_TEST(more_skins, mail_carrier_has_every_model_of_a_group_with_its_clip) {
    const MoreSkin& s = of(MoreKind::MailCarrier, 3);
    CHECK(s.models == (Files{300, 301}));
    CHECK(s.clips == (std::vector<uint64_t>{model::tokenizeBoneName("launch"), 0}));
    CHECK(s.sounds == (Files{700, 0}));
    CHECK_EQ(s.name_text, 21u);
    CHECK_EQ(s.item, 0u);
}

CM_TEST(more_skins, door_has_its_dyes) {
    const MoreSkin& s = of(MoreKind::Door, 4);
    CHECK(s.models == Files{400});
    CHECK(s.sounds == Files{701});
    CHECK(s.dyes == (std::array<Dye, 4>{Dye{7, 1}, Dye{}, Dye{8, 2}, Dye{}}));   // material 9 is none
}

CM_TEST(more_skins, rods_and_tools_are_told_apart) {
    CHECK(of(MoreKind::FishingRod, 500).models == Files{401});
    CHECK(of(MoreKind::Tool, 501).use == ToolUse::Axe);
    CHECK(of(MoreKind::Tool, 501).models == Files{402});
    CHECK(of(MoreKind::Tool, 503).use == ToolUse::Sickle);
    CHECK(of(MoreKind::Tool, 503).models == Files{301});   // it has no model of its own: its effects'
    CHECK_EQ(std::string(tool_word(ToolUse::Axe)), std::string("Axe"));
    CHECK_EQ(content_type(MoreKind::Tool), 66u);
}

CM_TEST(more_skins, finisher_is_named_by_its_item) {
    const MoreSkin& s = of(MoreKind::Finisher, 6);
    CHECK_EQ(s.name_text, 0u);
    CHECK_EQ(s.item, 90u);
    CHECK_EQ(s.item_text, 53u);
    CHECK(s.models == Files{500});
}

CM_TEST(more_skins, glider_hangs_on_a_bone) {
    CHECK_EQ(all().gliders.size(), size_t(1));
    const auto it = all().gliders.find(600);
    CHECK(it != all().gliders.end());
    if (it == all().gliders.end()) return;
    CHECK_EQ(it->second.bone, model::tokenizeBoneName("cholsterback"));
    CHECK_EQ(it->second.clip, model::tokenizeBoneName("glider"));
}

CM_TEST(more_skins, no_content_is_an_error_and_a_stop_is_none) {
    CHECK(!load_more_skins([](uint32_t) { return std::vector<uint8_t>(); }).error.empty());
    const MoreSkins stopped = load_more_skins([](uint32_t id) { return test::MoreContent().read(id); }, {}, [] { return true; });
    CHECK(stopped.stopped);
    CHECK(stopped.list.empty());
}
