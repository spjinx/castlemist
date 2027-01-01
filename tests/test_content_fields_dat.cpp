/// @file
/// @brief The known fields of content objects (content_fields.h) against facts of the live
///        game that the web API and the game's own tooltips give. Skips without GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/content_fields.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/ui/shell_content_tree.h"

#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

namespace cs = castlemist::cschema;
namespace cntc = castlemist::cntc;
using Kind = cs::ContentFieldValue::Kind;

namespace {

struct Content {
    Gw2Dat dat;
    cntc::PackSet set;
    std::unique_ptr<castlemist::cmap::GameTexts> texts;

    cs::ContentFieldValues fields(uint32_t type, uint32_t id) const {
        for (size_t i = 0; i < set.packs.size(); ++i)
            for (const cntc::Object& o : set.packs[i].objects)
                if (o.type == type && o.data_id == id)
                    return cs::read_content_fields(set.packs[i], o, [&](const cntc::Ref& r) { return set.resolve(i, r); });
        return {};
    }
};

Content& content() {
    static std::unique_ptr<Content> c;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            auto n = std::make_unique<Content>();
            try {
                load_dat_file(n->dat, path);
                for (uint32_t f = cs::CONTENT_ROOT_FILE_ID;; ++f) {
                    const uint32_t base = get_by_base_id(n->dat, f);
                    if (!base || base > n->dat.mft_data_list.size()) break;
                    const MftData& e = n->dat.mft_data_list[base - 1];
                    auto p = cntc::parse_pack(
                        cntc::decompress_cntc(read_entry_bytes(n->dat.file_info.file_path, e), e.compression_flag != 0), base, f);
                    if (!p) break;
                    n->set.packs.push_back(std::move(*p));
                }
                n->set.finish();
                n->texts = std::make_unique<castlemist::cmap::GameTexts>(castlemist::cmap::text_source_of(n->dat));
                if (!n->set.packs.empty()) c = std::move(n);
            } catch (const std::exception&) {
            }
        }
    }
    if (!c) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return *c;
}

std::string value(const cs::ContentFieldValues& v, const std::string& label) {
    for (const auto& r : v.rows)
        if (r.label == label) return r.value;
    return "(no row)";
}
std::string text(Content& c, const cs::ContentFieldValues& v, const std::string& label) {
    for (const auto& r : v.rows)
        if (r.label == label && r.text) return c.texts->read(r.text).text;
    return "(no row)";
}
/// The tooltip's line with this label in the game's words.
const cs::ContentFieldValue* line(Content& c, const cs::ContentFieldValues& v, const std::string& label) {
    for (const auto& r : v.rows)
        if (r.label_text && c.texts->read(r.label_text).text == label) return &r;
    return nullptr;
}

} // namespace

CM_TEST(content_fields_dat, fireball) {
    Content& c = content();
    const auto v = c.fields(64, 5491);
    CHECK_EQ(text(c, v, "Name"), std::string("Fireball"));
    CHECK_EQ(value(v, "Kind"), std::string("Ability (0)"));
    CHECK_EQ(value(v, "Range"), std::string("1200 units"));
    CHECK(value(v, "Animation") != "(no row)");
    CHECK(text(c, v, "Description").find("explodes on impact") != std::string::npos);
    const auto* radius = line(c, v, "Radius");
    CHECK(radius && radius->value == "180 units");
    const auto* targets = line(c, v, "Number of Targets");
    CHECK(targets && targets->value == "3");
    CHECK(line(c, v, "Damage") != nullptr);
}

CM_TEST(content_fields_dat, might_and_quickness) {
    Content& c = content();
    const auto might = c.fields(64, 740);
    CHECK_EQ(value(might, "Kind"), std::string("Buff (1)"));
    CHECK_EQ(value(might, "Stacking"), std::string("Adds stacks (4)"));
    CHECK_EQ(text(c, might, "Title"), std::string("Might"));
    const auto quickness = c.fields(64, 1187);
    CHECK_EQ(value(quickness, "Stacking"), std::string("Adds time (1)"));
    CHECK_EQ(value(quickness, "Longest time"), std::string("30 s"));
}

CM_TEST(content_fields_dat, a_map_and_a_recipe) {
    Content& c = content();
    const auto map = c.fields(45, 50);   // Lion's Arch
    CHECK_EQ(text(c, map, "Name"), std::string("Lion's Arch"));
    const auto recipe = c.fields(12, 1);   // api.guildwars2.com/v2/recipes/1
    CHECK_EQ(value(recipe, "Crafted by"), std::string("Artificer, Huntsman, Weaponsmith, Scribe, known from the start"));
    CHECK_EQ(value(recipe, "Crafting level"), std::string("75"));
    CHECK_EQ(value(recipe, "Crafting time"), std::string("1 s"));
}

CM_TEST(content_fields_dat, the_object_trees_card) {
    Content& c = content();
    const auto read = [&](uint32_t file) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(c.dat, file);
        if (!base || base > c.dat.mft_data_list.size()) return {};
        const MftData& e = c.dat.mft_data_list[base - 1];
        return cntc::decompress_cntc(read_entry_bytes(c.dat.file_info.file_path, e), e.compression_flag != 0);
    };
    const auto load = cs::load_content_objects(read, {}, {});
    CHECK(load.store != nullptr);
    if (!load.store) return;
    const cs::ContentObjectStore& s = *load.store;
    uint32_t fireball = 0;
    while (fireball < s.size() && !(s.type(fireball) == 64 && s.data_id(fireball) == 5491u)) ++fireball;
    const auto fields = castlemist::ui::shell::content_tree_fields(
        s, fireball,
        [&](uint32_t file) {
            for (const cntc::Pack& p : c.set.packs)
                if (p.file_id == file) return std::shared_ptr<const cntc::Pack>(std::shared_ptr<void>(), &p);
            return std::shared_ptr<const cntc::Pack>();
        },
        *c.texts);
    const auto has = [&](const char* label, const char* value) {
        for (const auto& f : fields)
            if (f.label == label && f.value == value) return true;
        return false;
    };
    CHECK(has("Name in the game", "Fireball"));
    CHECK(has("Range", "1200 units"));
    CHECK(has("Radius", "180 units"));
    size_t effects = 0;
    for (const auto& f : fields) effects += f.label == "Effect" && f.link.kind == castlemist::ui::shell::TreeLink::Object;
    CHECK(effects > 0);
}

// A patch that moves a field shows here: nearly all links of the big types lead where the
// table says, and nearly all time spans start with a real date.
CM_TEST(content_fields_dat, the_fields_have_not_moved) {
    Content& c = content();
    size_t spans = 0, dates = 0, skills = 0, kinds = 0;
    for (size_t i = 0; i < c.set.packs.size(); ++i) {
        const auto there = [&](const cntc::Ref& r) { return c.set.resolve(i, r); };
        for (const cntc::Object& o : c.set.packs[i].objects) {
            if (o.type == 406) {
                ++spans;
                dates += value(cs::read_content_fields(c.set.packs[i], o, there), "Starts") != "(no row)";
            } else if (o.type == 64 && ++skills % 50 == 0) {
                const std::string k = value(cs::read_content_fields(c.set.packs[i], o, there), "Kind");
                kinds += k == "Ability (0)" || k == "Buff (1)";
            }
        }
    }
    CHECK(spans > 1000 && dates == spans);
    CHECK(skills > 50000 && kinds == skills / 50);
}
