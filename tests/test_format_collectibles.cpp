/// @file
/// @brief The join from mount skins, minis, novelties, gliders and outfits to their icon, models,
///        dyes and items (castlemist/format/collectibles.h), on made-up packs.

#include "collectible_fixture.h"
#include "test_framework.h"

#include <atomic>

using namespace castlemist;
using namespace castlemist::collect;

namespace {

const std::vector<Collectible>& list() {
    static const Collectibles got = test::CollectibleContent().load();
    return got.list;
}

const Collectible& one(Kind kind, uint32_t id) {
    static const Collectible none;
    for (const Collectible& c : list())
        if (c.kind == kind && c.id == id) return c;
    return none;
}

using Files = std::vector<uint32_t>;

} // namespace

CM_TEST(collectibles, are_listed_by_kind_and_id) {
    std::string got;
    for (const Collectible& c : list()) got += std::string(kind_word(c.kind)) + " " + std::to_string(c.id) + ", ";
    CHECK_EQ(got, "Mount skin 1, Mount skin 900, Mount skin 901, Mini 5, Mini 6, Novelty 20, Novelty 21, Glider 30, Outfit 40, ");
}

CM_TEST(collectibles, mount_skin_has_its_mount_model_and_dyes) {
    const Collectible& c = one(Kind::Mount, 1);
    CHECK(c.mount() == Mount::Raptor);
    CHECK_EQ(c.name_text, 12u);
    CHECK_EQ(c.about_text, 11u);
    CHECK_EQ(c.icon, 100u);
    CHECK_EQ(c.model(), 200u);
    CHECK(c.dyes == (std::array<Dye, 4>{Dye{7, 2}, Dye{}, Dye{8, 3}, Dye{}}));
    CHECK_EQ(c.item, 70u);   // the older of two
    CHECK_EQ(c.item_text, 20u);
    CHECK_EQ(c.link(), "[&AgFGAAAA]");
    CHECK_EQ(c.place.offset, 0u);
    CHECK_EQ(c.place.pack_file_id, cschema::CONTENT_ROOT_FILE_ID);
}

CM_TEST(collectibles, a_mount_nobody_knows_is_an_other_mount) {
    const Collectible& c = one(Kind::Mount, 900);
    CHECK(c.mount() == Mount::Other);
    CHECK(!c.has_model());
    CHECK(c.no_model == NoModel::NotNamed);
    CHECK_EQ(c.icon, 0u);
    CHECK_EQ(c.link(), "");
}

CM_TEST(collectibles, a_chair_is_a_mount_with_the_seat_flag) {
    CHECK(one(Kind::Mount, 901).mount() == Mount::Chair);
    CHECK_EQ(mount_name(Mount::Chair), std::string("Chairs"));
    CHECK_EQ(mount_name(Mount::Other), std::string("Other mounts"));
}

CM_TEST(collectibles, mini_takes_its_creatures_body) {
    const Collectible& c = one(Kind::Mini, 5);
    CHECK(c.models == Files{300});
    CHECK_EQ(c.creature, 1005u);
    CHECK_EQ(c.creature_text, 31u);
    CHECK_EQ(c.item, 80u);
    CHECK(c.look.empty());
    const Collectible& dressed = one(Kind::Mini, 6);
    CHECK(dressed.has_model());
    CHECK_EQ(dressed.model(), 0u);
    CHECK(dressed.no_model == NoModel::Dressed);
    CHECK_EQ(dressed.look.size(), 512u);
}

CM_TEST(collectibles, novelty_finds_the_models_in_its_effects) {
    const Collectible& c = one(Kind::Novelty, 20);
    CHECK(c.slot() == Slot::Tonic);
    CHECK(c.models == (Files{400, 401}));   // the sound's file is none, and the group in itself ends
    CHECK_EQ(c.item, 70u);
    CHECK_EQ(c.about_text, 42u);
    const Collectible& chair = one(Kind::Novelty, 21);
    CHECK(chair.slot() == Slot::Chair);
    CHECK(chair.no_model == NoModel::NoEffect);
    CHECK(!chair.has_model());
}

CM_TEST(collectibles, glider_and_outfit) {
    const Collectible& g = one(Kind::Glider, 30);
    CHECK(g.models == Files{400});
    CHECK_EQ(g.icon, 500u);
    CHECK_EQ(g.dyes[0].color, 8u);
    const Collectible& o = one(Kind::Outfit, 40);
    CHECK(o.skins == (std::vector<uint32_t>{50, 51}));
    CHECK(o.has_model());
    CHECK_EQ(o.icon, 600u);
    CHECK_EQ(o.link(), "[&CygAAAA=]");
}

CM_TEST(collectibles, says_why_there_are_none) {
    const auto none = load_collectibles([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK_EQ(none.error, "This archive has no content database.");
    const auto junk = load_collectibles([](uint32_t) { return std::vector<uint8_t>(64, 7); });
    CHECK_EQ(junk.error, "The first content pack did not read.");
}

CM_TEST(collectibles, stops_and_passes_errors_on) {
    const test::CollectibleContent content;
    std::atomic<int> asked = 0;
    const auto got = load_collectibles([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; });
    CHECK(got.stopped);
    CHECK(got.list.empty());
    bool threw = false;
    try {
        load_collectibles([&](uint32_t id) -> std::vector<uint8_t> {
            if (id != cschema::CONTENT_ROOT_FILE_ID) throw std::runtime_error("disk");
            return content.root;
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

CM_TEST(collectibles, a_cut_pack_reads_without_harm) {
    // Every length of the second pack: a list, or none, but no read past its end.
    const test::CollectibleContent content;
    for (size_t n = 0; n < content.second.size(); n += 97) {
        const auto got = load_collectibles([&](uint32_t id) {
            auto b = content.read(id);
            if (id != cschema::CONTENT_ROOT_FILE_ID && b.size() > n) b.resize(n);
            return b;
        });
        CHECK(got.list.size() >= 2);
    }
}
