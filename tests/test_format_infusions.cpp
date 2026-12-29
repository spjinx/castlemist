/// @file
/// @brief What an infusion does to a material (castlemist/format/infusions.h), on made-up ones. The
///        game's own list: test_ripper_infusion.cpp.

#include "test_framework.h"

#include "castlemist/format/infusions.h"

#include <map>
#include <string>

namespace in = castlemist::infusion;
namespace mdl = castlemist::model;

namespace {

const uint64_t kSkin = mdl::tokenizeBoneName("skin"), kArmor = mdl::tokenizeBoneName("armor"), kEye = mdl::tokenizeBoneName("eye");

in::Tint tint(in::Filter on, in::Op op, uint32_t argb, int priority) {
    in::Tint t;
    t.on = std::move(on), t.op = op, t.argb = argb, t.priority = priority;
    return t;
}

} // namespace

CM_TEST(infusions, a_slot_is_for_the_race_it_names) {
    const auto fits = [](const char* slot, const char* race, bool male) { return in::slot_fits(slot, in::race_index(race), male); };
    CHECK(fits("MyEffect", "Norn", true) == true);
    CHECK(fits("CharrEffectBuff", "Charr", false) == true);
    CHECK(fits("CharrEffectBuff", "Human", false) == false);
    CHECK(fits("EffectBuffCharrNorn", "Norn", false) == true);
    CHECK(fits("NonCharrBuff", "Charr", true) == false);
    CHECK(fits("NonCharrBuff", "Asura", true) == true);
    CHECK(fits("Effect Human F", "Human", false) == true);
    CHECK(fits("Effect Human F", "Human", true) == false);
    CHECK(fits("Effect Human M", "Human", true) == true);
    CHECK(!fits("NormalEffectBuff", "Human", true));    // whoever has none of their own
    CHECK(!fits("EffectBuffDefault", "Charr", true));
    CHECK_EQ(in::race_index("sylvari"), 4);
    CHECK_EQ(in::race_index("Kodan"), -1);
}

CM_TEST(infusions, the_highest_priority_wins_and_the_later_of_two_equal_ones) {
    in::Effects e;
    e.tints = {tint({}, in::Op::Blend, 1, 5), tint({{kSkin}, {}}, in::Op::Add, 2, 9), tint({{}, {kEye}}, in::Op::Mod2x, 3, 5)};
    in::Swap s;
    s.on.only = {kSkin};
    s.amat = 77;
    e.swaps = {s};
    CHECK_EQ(in::applied_to(e, kSkin).tint->argb, 2u);
    CHECK_EQ(in::applied_to(e, kSkin).swap->amat, 77u);   // both reach one material
    CHECK_EQ(in::applied_to(e, kArmor).tint->argb, 3u);
    CHECK(!in::applied_to(e, kArmor).swap);
    CHECK_EQ(in::applied_to(e, kEye).tint->argb, 1u);
    CHECK(!in::applied_to({}, kSkin));
}

CM_TEST(infusions, one_of_several_worn_shows) {
    const auto make = [](uint32_t id, int priority, bool surface) {
        in::Infusion i;
        i.item = id;
        i.items = {id, id + 1};
        in::Effects e;
        if (surface) e.tints = {tint({}, in::Op::Blend, id, priority)};
        else e.attached = {{}};
        i.variants = {e};
        return i;
    };
    in::Table t;
    t.list = {make(10, 5, true), make(20, 9, true), make(30, 9, true), make(40, 0, false)};
    const int human = in::race_index("Human");
    const auto item = [&](std::vector<uint32_t> worn) {
        const in::Infusion* i = t.shown(worn, human, true);
        return i ? i->item : 0u;
    };
    CHECK_EQ(item({}), 0u);
    CHECK_EQ(item({5}), 0u);              // a plain stat infusion
    CHECK_EQ(item({41}), 40u);            // only something around the body
    CHECK_EQ(item({41, 11}), 10u);        // a colour goes first
    CHECK_EQ(item({21, 11}), 20u);        // the higher priority
    CHECK_EQ(item({31, 20}), 20u);        // the later of two equal ones
}

CM_TEST(infusions, a_material_gets_the_colour_as_a_shader_value) {
    in::Effects e;
    e.tints = {tint({}, in::Op::Blend, 0x80FF0033u, 0)};
    mdl::Material m;
    m.materialFile = 5;
    m.textures.resize(2);
    CHECK_EQ(in::apply(m, in::applied_to(e, kSkin)), in::effect_token(in::Op::Blend));
    CHECK_EQ(m.materialFile, 5u);          // a colour is another effect of the same shader file
    CHECK_EQ(m.textures.size(), size_t{2});
    CHECK_EQ(m.constants.size(), size_t{1});
    const auto c = in::fxclr(in::Op::Blend, 0x80FF0033u);
    CHECK(c[0] == 1.0f && c[1] == 0.0f && std::abs(c[2] - 0.2f) < 1e-4f && std::abs(c[3] - 128 / 255.0f) < 1e-4f);
    CHECK(in::fxclr(in::Op::Rim, 0xFFFF0000u)[0] == 2.0f);
    CHECK(in::fxclr(in::Op::Rim, 0xFFFF0000u)[1] == -2.0f);

    // Nothing worn: the material as it was.
    mdl::Material same = m;
    CHECK_EQ(in::apply(same, {}), 0ull);
    CHECK_EQ(same.constants.size(), m.constants.size());

    // Another material in its place: nothing of the old one stays.
    in::Swap s;
    s.amat = 9;
    s.textures = {{1, 0}, {2, 300}};
    s.constants = {{4, 0xFFFFFFFFu}};
    in::Effects swap;
    swap.swaps = {s};
    CHECK_EQ(in::apply(m, in::applied_to(swap, kSkin)), 0ull);
    CHECK_EQ(m.materialFile, 9u);
    CHECK_EQ(m.textures.size(), size_t{2});
    CHECK_EQ(m.textures[1].fileId, 300u);
    CHECK_EQ(m.constants.size(), size_t{1});
}

CM_TEST(infusions, the_effects_have_the_numbers_the_client_asks_for) {
    CHECK_EQ(in::effect_token(in::Op::Add), 0x1081ull);
    CHECK_EQ(in::effect_token(in::Op::Blend), 0x471582ull);
    CHECK_EQ(in::effect_token(in::Op::Mod2x), 0x18011EDull);
    CHECK_EQ(in::effect_token(in::Op::Rim), 0xA20E963532ull);
    CHECK_EQ(in::effect_token(in::Op::Transparent), 0x51C59061370654ull);
}

CM_TEST(infusions, one_name_for_the_items_with_one_look) {
    const auto of = [](std::map<uint32_t, std::string> names) {
        in::Infusion i;
        for (const auto& [id, name] : names) i.items.push_back(id);
        return in::shared_name(i, [&](uint32_t id) { return names[id]; });
    };
    CHECK_EQ(of({{1, "Crystal Infusion of Boon Duration"}, {2, "Crystal Infusion of Healing"}}), std::string("Crystal Infusion"));
    CHECK_EQ(of({{1, ""}, {2, "Moto's Bauble"}}), std::string("Moto's Bauble"));
    CHECK_EQ(of({{1, "Chak Infusion"}}), std::string("Chak Infusion"));
    CHECK_EQ(of({{1, ""}}), std::string());
}

CM_TEST(infusions, another_race_has_none) {
    in::Infusion i;
    i.variants.resize(1);
    i.variants[0].tints = {tint({}, in::Op::Add, 0xFF102030u, 0)};
    CHECK(i.effects(-1, true).empty());
    CHECK(!i.effects(2, true).empty());
    CHECK(i.colour() == 0x102030u);
}

CM_TEST(infusions, textures_go_where_the_shaders_ask_for_them) {
    // As the Celestial ones: listed without the skin's own, which the AMAT asks for third.
    const auto role = [](const char* name) { return mdl::tokenizeBoneName(name); };
    const std::vector<in::Swap::Texture> listed = {{role("triplaner"), 1}, {role("stars"), 3}, {role("unknown"), 9}, {role("perturb"), 2}};
    const auto got = in::in_shader_order(listed, {role("triplaner"), role("perturb"), role("diffuse"), role("stars")});
    CHECK(got == (std::vector<in::Swap::Texture>{{role("triplaner"), 1}, {role("perturb"), 2}, {role("diffuse"), 0}, {role("stars"), 3}}));
}
