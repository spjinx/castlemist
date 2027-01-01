/// @file
/// @brief Decorations and door looks out of synthetic content packs (castlemist/format/decorations.h).

#include "content_pack_fixture.h"
#include "test_framework.h"

#include "castlemist/format/decorations.h"
#include "castlemist/format/gadgets.h"

namespace cs = castlemist::cschema;
namespace t = castlemist::test;

namespace {

t::PackObject object(uint32_t type, uint32_t id, std::vector<t::PackPointer> pointers = {}, std::vector<std::pair<uint32_t, uint32_t>> words = {},
                     std::vector<std::pair<uint32_t, uint32_t>> files_at = {}) {
    t::PackObject o;
    o.type = type, o.data_id = id;
    o.pointers = std::move(pointers), o.words = std::move(words), o.files_at = std::move(files_at);
    return o;
}

std::vector<uint8_t> pack(uint32_t n, const std::vector<t::PackObject>& objects) {
    t::PackWriter w;
    w.object_bytes = 320;
    w.pack = n;
    return n ? w.write(objects, {}) : w.write(objects, {{u"Gw2", {}}}, 200, {0, 100, 200, 300, 400});
}

} // namespace

CM_TEST(decorations, both_lists_and_the_doors) {
    using cs::kGadgetType, cs::kHomesteadDecorationType, cs::kGuildDecorationType, cs::kDoorSkinType;
    const std::vector<std::vector<uint8_t>> packs = {
        pack(0, {object(kGadgetType, 11, {}, {{56, 4}}, {{112, 3}, {120, 2}}),   // a container: model 200, sound 300
                 object(kGadgetType, 12),
                 object(9, 77), object(9, 78),
                 object(kHomesteadDecorationType, 5, {{48, 0, 0}}, {{96, 463}, {100, 1}}, {{64, 1}}),
                 object(kHomesteadDecorationType, 6, {{48, 1, 0}}, {}, {{64, 1}}),   // its gadget is in the next pack
                 object(kHomesteadDecorationType, 7, {{48, 0, 1}}, {}, {{64, 1}})}),   // its gadget has no model
        pack(1, {object(kGadgetType, 13, {}, {}, {{120, 4}}),
                 object(kGuildDecorationType, 5, {{248, 1, 0}}),                       // the same number as a homestead's
                 object(kGuildDecorationType, 8, {{248, 0, 2}}, {}, {{264, 1}}),       // leads to a colour: an unlock, no piece
                 object(kDoorSkinType, 3, {{80, 0, 2}, {104, 0, 3}}, {{112, 2}, {124, 2}}, {{64, 4}})})};
    const auto read = [&](uint32_t file) {
        const uint32_t n = file - cs::CONTENT_ROOT_FILE_ID;
        return n < packs.size() ? packs[n] : std::vector<uint8_t>();
    };
    const cs::DecorationTable d = cs::read_decorations(read);
    CHECK_EQ(d.error, std::string());
    CHECK_EQ(d.homestead.size(), size_t{3});
    CHECK_EQ(d.guild.size(), size_t{1});
    const cs::Decoration* five = d.find(false, 5);
    CHECK(five != nullptr);
    if (!five) return;
    CHECK_EQ(five->model, 200u);
    CHECK_EQ(five->own_model, 100u);
    CHECK_EQ(five->sound, 300u);
    CHECK_EQ(five->kind, 4u);
    CHECK_EQ(five->clip, uint64_t{463} | uint64_t{1} << 32);
    CHECK(d.find(false, 6) && d.find(false, 6)->model == 400);
    CHECK(d.find(false, 7) && d.find(false, 7)->model == 100);
    CHECK(d.find(true, 5) && d.find(true, 5)->model == 400 && d.find(true, 5)->clip == 0);
    CHECK(!d.find(true, 8) && !d.find(false, 8));
    CHECK_EQ(d.doors.size(), size_t{1});
    CHECK(d.door(400) && d.door(400)->dyes == (std::array<uint32_t, 4>{77, 0, 0, 78}));
    CHECK(d.door(400) && d.door(400)->materials == (std::array<uint32_t, 4>{2, 0, 0, 2}));
    CHECK(!d.door(0) && !d.door(200));

    CHECK(cs::read_decorations(read, [] { return true; }).stopped);
    const cs::DecorationTable none = cs::read_decorations([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK(none.empty() && !none.error.empty());
}
