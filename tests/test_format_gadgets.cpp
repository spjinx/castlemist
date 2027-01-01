/// @file
/// @brief The gadgets' models and kinds out of synthetic content packs (castlemist/format/gadgets.h).

#include "content_pack_fixture.h"
#include "test_framework.h"

#include "castlemist/format/gadgets.h"

namespace cs = castlemist::cschema;
namespace t = castlemist::test;

namespace {

constexpr uint32_t kModelSlot = 17;   // the fixture's file slots start at 52: this one lies at 120

/// A gadget of @p kind with @p model, a row of the file table; row 0 is a file that is no model.
t::PackObject gadget(uint32_t uid, uint32_t kind, uint32_t model) {
    t::PackObject o;
    o.type = cs::kGadgetType;
    o.uid = o.data_id = uid;
    o.file_slots.assign(kModelSlot + 1, 0);
    o.file_slots[kModelSlot] = model;
    o.words = {{56, kind}};
    return o;
}

std::vector<uint8_t> pack(uint32_t n, const std::vector<t::PackObject>& objects) {
    t::PackWriter w;
    w.object_bytes = 440;
    w.pack = n;
    return n ? w.write(objects, {}) : w.write(objects, {{u"Gw2", {}}}, 200, {500, 60010, 70000});
}

} // namespace

CM_TEST(gadgets, models_and_their_kinds) {
    t::PackObject other = gadget(9, 4, 2);
    other.type = 87;
    t::PackObject moved = gadget(10, 4, 1);   // what lies there is no file of the object
    moved.words.push_back({120, 2});
    moved.file_slots.resize(4);
    const std::vector<std::vector<uint8_t>> packs = {pack(0, {gadget(1, 19, 1), other, gadget(2, 4, 1)}),
                                                     pack(1, {gadget(3, 4, 1), gadget(4, 23, 2), moved})};
    size_t reads = 0;
    const auto read = [&](uint32_t file) {
        ++reads;
        const uint32_t n = file - cs::CONTENT_ROOT_FILE_ID;
        return n < packs.size() ? packs[n] : std::vector<uint8_t>();
    };
    const cs::GadgetTable g = cs::read_gadgets(read);
    CHECK_EQ(reads, size_t{3});
    CHECK_EQ(g.gadgets, size_t{5});
    CHECK_EQ(g.lost, size_t{1});
    CHECK_EQ(g.kinds.size(), size_t{2});
    CHECK(g.find(60010) && *g.find(60010) == (std::vector<uint32_t>{4, 19}));
    CHECK(g.find(70000) && *g.find(70000) == std::vector<uint32_t>{23});
    CHECK(!g.find(500));

    CHECK(g.rings.empty());
    CHECK_EQ(cs::read_gadgets(read, [] { return true; }).gadgets, size_t{0});
    CHECK_EQ(cs::read_gadgets([](uint32_t) { return std::vector<uint8_t>(); }).gadgets, size_t{0});
}

CM_TEST(gadgets, a_capture_point_names_its_rings_picture) {
    t::PackObject point = gadget(1, 3, 1), chest = gadget(2, 4, 2), bare = gadget(3, 3, 2);
    point.files_at = {{432, 2}};
    chest.files_at = {{432, 1}};      // only a capture point has a ring
    bare.words.push_back({432, 1});   // a number that is no file of the object
    const std::vector<uint8_t> only = pack(0, {point, chest, bare});
    const cs::GadgetTable g = cs::read_gadgets([&](uint32_t file) { return file == cs::CONTENT_ROOT_FILE_ID ? only : std::vector<uint8_t>(); });
    CHECK_EQ(g.kinds.size(), size_t{2});
    CHECK_EQ(g.rings.size(), size_t{1});
    CHECK(g.rings.count(60010) && g.rings.at(60010) == 70000);
}

CM_TEST(gadgets, a_kind_without_a_known_meaning_is_not_named) {
    CHECK_EQ(cs::gadget_label({4, 19}), std::string("Gadget: container, resource"));
    CHECK_EQ(cs::gadget_label({4, 20}), std::string("Gadget: container"));
    CHECK_EQ(cs::gadget_label({20}), std::string("Gadget"));
    CHECK_EQ(cs::gadget_label({}), std::string("Gadget"));
}
