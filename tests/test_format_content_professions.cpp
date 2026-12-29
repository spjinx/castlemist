/// @file
/// @brief Professions from the archive's pointers (castlemist/format/content_professions.h),
///        on made-up objects.

#include "test_framework.h"

#include "castlemist/format/content_professions.h"

namespace cmap = castlemist::cmap;

namespace {

constexpr uint16_t kMesmer = 1 << 3, kThief = 1 << 7;
using Pointers = std::vector<cmap::ProfessionScan::Pointer>;
using Files = std::vector<std::pair<uint32_t, uint32_t>>;

/// Two professions in pack 0; their content in packs 0 and 1.
void fill(cmap::ProfessionScan& s, uint32_t background_field = 144) {
    s.name_folder("aa111", "Gw2.Common.Profession.Mesmer");
    s.name_folder("bb222", "Gw2.Common.Profession.Thief");
    s.name_folder("cc333", "Gw2.Skill.Mesmer.Illusion");
    s.name_folder("dd444", "Gw2.Skill.Item");
    s.add(0, 0, 315, 0, "aa111", {{false, 0, 100}, {true, 5, 10}}, {});
    s.add(0, 50, 315, 0, "bb222", {{true, 5, 10}, {true, 9, 10}}, {});   // no pack 9
    s.add(0, 100, 386, 10, "", {{false, 0, 200}}, {{136, 0}, {background_field, 1}});
    s.add(0, 200, 77, 20, "", {{true, 5, 40}}, {});
    s.add(1, 10, 64, 30, "dd444", {}, {});   // both professions point at it
    s.add(1, 40, 64, 31, "", {}, {});        // the trait's skill
    s.add(1, 60, 64, 32, "cc333", {}, {});   // nothing points at it: its folder says it
    s.add(1, 80, 64, 33, "dd444", {}, {});
}
std::optional<uint32_t> pack_of(uint32_t index) { return index == 5 ? std::optional<uint32_t>(1) : std::nullopt; }

} // namespace

CM_TEST(content_professions, follows_a_professions_pointers_then_its_folders) {
    cmap::ProfessionScan s;
    fill(s);
    const cmap::ContentProfessions p = s.finish(pack_of, {7001, 7002});
    CHECK_EQ(p.of(386, 10), kMesmer);
    CHECK_EQ(p.of(77, 20), kMesmer);
    CHECK_EQ(p.of(64, 30), uint16_t(kMesmer | kThief));
    CHECK_EQ(p.of(64, 31), kMesmer);
    CHECK_EQ(p.of(64, 32), kMesmer);
    CHECK_EQ(p.of(64, 33), uint16_t{0});
    CHECK_EQ(p.of(35, 20), uint16_t{0});
    CHECK(p.role(7001) == cmap::ImageRole::Icon);
    CHECK(p.role(7002) == cmap::ImageRole::Background);
    CHECK(p.role(7003) == cmap::ImageRole::None);

    std::string bytes;
    p.save(bytes);
    std::span<const char> in(bytes);
    cmap::ContentProfessions back;
    CHECK(back.load(in));
    CHECK(in.empty());
    CHECK_EQ(back.size(), p.size());
    CHECK_EQ(back.of(64, 30), uint16_t(kMesmer | kThief));
    CHECK(back.role(7002) == cmap::ImageRole::Background);
    for (size_t cut = 0; cut < bytes.size(); ++cut) {
        std::span<const char> part(bytes.data(), cut);
        CHECK(!cmap::ContentProfessions().load(part));
    }
}

CM_TEST(content_professions, a_moved_picture_field_gives_no_roles) {
    cmap::ProfessionScan s;
    fill(s, 152);
    const cmap::ContentProfessions p = s.finish(pack_of, {7001, 7002});
    CHECK(p.role(7001) == cmap::ImageRole::None);
    CHECK(p.role(7002) == cmap::ImageRole::None);
    CHECK_EQ(p.of(386, 10), kMesmer);   // the pointers do not hang on a field's place
}

CM_TEST(content_professions, a_folder_names_a_profession_by_a_whole_part) {
    CHECK_EQ(cmap::folder_professions("Gw2.Common.Profession.Mesmer"), kMesmer);
    CHECK_EQ(cmap::folder_professions("Gw2.Skill.Mesmers"), uint16_t{0});
    CHECK_EQ(cmap::folder_professions(""), uint16_t{0});
}
