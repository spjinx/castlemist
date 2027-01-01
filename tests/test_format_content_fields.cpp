/// @file
/// @brief Tests for the known fields of content objects (content_fields.h). Made-up objects only.

#include "castlemist/format/content_fields.h"
#include "castlemist/format/content_text_names.h"
#include "test_framework.h"

#include <algorithm>
#include <cstring>
#include <set>
#include <string>

namespace cs = castlemist::cschema;
namespace cntc = castlemist::cntc;
using Kind = cs::ContentFieldValue::Kind;

namespace {

/// One object of a pack, filled place by place.
struct Maker {
    cntc::Pack pack;

    explicit Maker(uint32_t type, uint32_t size) {
        // Something before it, so a place in the pack is not one in the object.
        add(9999, 40);
        add(type, size);
        put(16, type);
    }
    void add(uint32_t type, uint32_t size) {
        cntc::Object o;
        o.type = type;
        o.begin = pack.objects.empty() ? 0 : pack.objects.back().end;
        o.end = o.begin + size;
        pack.content.resize(o.end);
        pack.objects.push_back(o);
    }
    cntc::Object& object() { return pack.objects[1]; }
    void put(uint32_t at, uint32_t v) { std::memcpy(pack.content.data() + object().begin + at, &v, 4); }
    void put64(uint32_t at, uint64_t v) { std::memcpy(pack.content.data() + object().begin + at, &v, 8); }
    void put(uint32_t at, float v) { std::memcpy(pack.content.data() + object().begin + at, &v, 4); }
    /// A pointer to a place of the object itself.
    void point(uint32_t at, uint32_t to) { object().refs.push_back({at, 0, object().begin + to, false}); }
    /// A pointer to the object number @p i of the pack.
    void lead(uint32_t at, size_t i) { object().refs.push_back({at, 0, pack.objects[i].begin, false}); }
    void typed(uint32_t at, uint32_t type, uint32_t v) { put(at, type); put(at + 8, v); }
    void typed(uint32_t at, uint32_t type, float v) { put(at, type); put(at + 8, v); }

    cs::ContentFieldValues read() {
        return cs::read_content_fields(pack, object(), [this](const cntc::Ref& r) {
            const cntc::Object* o = pack.object_at(r.target_offset);
            return std::pair<const cntc::Pack*, const cntc::Object*>{o ? &pack : nullptr, o};
        });
    }
};

const cs::ContentFieldValue* row(const cs::ContentFieldValues& v, const std::string& label, size_t nth = 0) {
    for (const auto& r : v.rows)
        if (r.label == label && nth-- == 0) return &r;
    return nullptr;
}
bool knows(const cs::ContentFieldValues& v, uint32_t at) {
    for (const auto& [place, bytes] : v.known)
        if (at >= place && at < place + bytes) return true;
    return false;
}
uint64_t token(const char* s) {
    uint64_t v = 0;
    for (int i = 0; *s; ++s, i += 5) v |= static_cast<uint64_t>(*s - 'a' + 1) << i;
    return v;
}

/// An ability: its block at +100, the details at +500, the tooltip at +600 with two lines
/// at +700, the values from +950, one named value at +1300.
Maker ability() {
    Maker m(64, 1400);
    m.put(52, 777u);
    m.point(96, 100);
    m.put64(100, token("fireball"));
    m.put(100 + 164, 1200.0f);
    m.put(100 + 144, 2500u);
    m.point(100 + 168, 500);
    m.point(500, 600);
    m.put(600 + 52, 778u);
    m.point(600 + 32, 700);
    m.put(600 + 40, 2u);
    m.point(500 + 8, 1250);
    m.point(1250 + 8, 1300);
    m.put(1250 + 16, 1u);
    m.object().strings = {{1300, "Burning Duration"}};
    m.put(1300 + 8, 0xABCDu);
    m.typed(1300 + 16, 446, 4000u);

    m.add(64, 80);      // object 2: the buff
    m.add(377, 80);     // object 3: a label
    std::memcpy(m.pack.content.data() + m.pack.objects[3].begin + 40, "\x37\x02\x00\x00", 4);   // text 567
    m.lead(700 + 40, 3);
    m.put(700 + 72, 5u);
    m.point(700 + 64, 950);
    m.typed(950, 439, 240.0f);
    m.put(804 + 72, 2u);
    m.point(804 + 64, 1000);
    m.typed(1000, 436, 3u);
    m.put(1000 + 48, 64u);
    m.lead(1000 + 56, 2);
    m.put(1000 + 96, 450u);          // the time is the named value
    m.put(1000 + 96 + 16, 0xABCDu);
    return m;
}

} // namespace

CM_TEST(content_fields, the_table_is_whole) {
    std::set<uint32_t> ids;
    for (const cs::ContentLayout& l : cs::content_layouts()) {
        CHECK(ids.insert(l.id).second);
        CHECK(cs::find_content_layout(l.id) == &l);
        std::set<std::pair<uint32_t, uint32_t>> places;
        bool headed = false;   // a list has a heading: no plain field may come under it
        for (const cs::ContentField& f : l.fields) {
            CHECK(places.insert({f.offset, f.when ? f.is : 0xFFFFu}).second);
            const std::string name = f.name;
            const bool list = f.kind == cs::FieldKind::List || f.kind == cs::FieldKind::Named || f.kind == cs::FieldKind::Facts;
            CHECK(!headed || list || f.kind == cs::FieldKind::Block || f.kind == cs::FieldKind::File);
            headed = headed || list;
            CHECK(f.kind == cs::FieldKind::Block ? name.empty() : !name.empty());
            CHECK(name.find("Field +") == std::string::npos);
            if (l.id < cs::kFirstPart) CHECK(f.offset >= 16);   // the GUID is before it
            if (l.stride) CHECK(f.offset < l.stride);
            if (f.kind == cs::FieldKind::Block || f.kind == cs::FieldKind::List) {
                const cs::ContentLayout* part = cs::find_content_layout(f.of);
                CHECK(part && part->id >= cs::kFirstPart);
                if (f.kind == cs::FieldKind::List) CHECK(part && part->stride > 0 && !part->fields.empty());
            }
            if (f.kind == cs::FieldKind::Word) CHECK(f.of != 0);
        }
    }
    // A name the lists show is a field here too.
    for (const auto& n : castlemist::cmap::text_name_fields()) {
        const cs::ContentLayout* l = cs::find_content_layout(n.type);
        bool found = false;
        for (const cs::ContentField& f : l ? l->fields : std::span<const cs::ContentField>{})
            found = found || (f.kind == cs::FieldKind::Text && f.offset == n.offset);
        CHECK(found);
    }
    CHECK(cs::find_content_layout(64) != nullptr);
    CHECK(cs::find_content_layout(4) == nullptr);
    CHECK_EQ(std::string(cs::content_file_field(108, 40)), std::string("Sound"));
    CHECK(cs::content_file_field(108, 48) == nullptr);
}

CM_TEST(content_fields, a_skill_says_its_animation_range_and_times) {
    const auto v = ability().read();
    CHECK(row(v, "Name") && row(v, "Name")->kind == Kind::Text && row(v, "Name")->text == 777);
    CHECK(row(v, "Kind") && row(v, "Kind")->value == "Ability (0)");
    CHECK(row(v, "Animation") && row(v, "Animation")->value == "fireball");
    CHECK(row(v, "Range") && row(v, "Range")->value == "1200 units" && row(v, "Range")->place == 264);
    CHECK(row(v, "Recharge") && row(v, "Recharge")->value == "2.5 s");
    CHECK(row(v, "Description") && row(v, "Description")->text == 778);
    CHECK(row(v, "Animation in water") == nullptr);   // nothing there
    CHECK(knows(v, 264) && knows(v, 96) && !knows(v, 100 + 92));
}

CM_TEST(content_fields, a_tooltip_reads_line_by_line) {
    const auto v = ability().read();
    const auto* radius = row(v, "Distance");
    CHECK(radius && radius->value == "240 units" && radius->label_text == 567);
    const auto* buff = row(v, "Buff");
    CHECK(buff && buff->kind == Kind::Link && buff->link.field == 1056);
    CHECK_EQ(buff ? buff->note : "", std::string("3 stacks · 4 s"));
    const auto* named = row(v, "Burning Duration");
    CHECK(named && named->value == "4 s");
    // What a line shows is not listed again as a loose link or text.
    CHECK(knows(v, 1056) && knows(v, 1096 + 8) && !knows(v, 1000));
}

CM_TEST(content_fields, every_kind_of_line_is_read) {
    Maker m = ability();
    const auto only = [&](uint32_t kind) {   // the first line as this kind, its values from +1000 on
        m.put(700 + 72, kind);
        for (cntc::Ref& r : m.object().refs)
            if (r.field == 700 + 64) r.target_offset = m.object().begin + 1000;
        for (const auto& f : m.read().rows)
            if (f.place == 700) return f;
        return cs::ContentFieldValue{};
    };
    m.object().refs.erase(std::remove_if(m.object().refs.begin(), m.object().refs.end(), [](const cntc::Ref& r) { return r.field == 1056; }), m.object().refs.end());
    m.typed(1000, 436, 150u);
    m.typed(1048, 434, 6u);
    m.typed(1096, 439, 0.5f);
    CHECK_EQ(only(6).value + ", " + only(6).note, std::string("Healing Power, Base 150 · factor 0.5"));
    m.typed(1048, 439, 0.5f);
    CHECK_EQ(only(13).note, std::string("Damage multiplier · 150 added to the weapon strength"));
    m.typed(1048, 434, 6u);
    CHECK_EQ(only(10).value, std::string("150 %"));
    CHECK_EQ(only(17).value.empty(), false);
    m.put(1000, 437u);   // a pair by level
    m.put(1008, 10u);
    m.put(1012, 90u);
    CHECK_EQ(only(1).value + ", " + only(1).note, std::string("Healing Power, 90 at level 80, 10 at level 0"));
    CHECK(only(1).proven);
    CHECK_EQ(cs::field_word(cs::FieldWords::ComboField, 0) + ", " + cs::field_word(cs::FieldWords::ComboField, 8), std::string("Air, Ethereal"));
    CHECK_EQ(cs::field_word(cs::FieldWords::ComboFinisher, 5), std::string("Projectile (20 % chance)"));
}

CM_TEST(content_fields, a_buff_is_not_read_as_an_ability) {
    Maker m(64, 400);
    m.put(88, 1u);
    m.point(96, 120);
    m.put(120 + 8, 25u);
    m.put(120 + 12, 4u);
    m.put(120 + 164, 900.0f);   // no range: this is no ability
    const auto v = m.read();
    CHECK(row(v, "Kind") && row(v, "Kind")->value == "Buff (1)");
    CHECK(row(v, "Most stacks") && row(v, "Most stacks")->value == "25");
    CHECK(row(v, "Stacking") && row(v, "Stacking")->value == "Adds stacks (4)");
    CHECK(row(v, "Range") == nullptr);
}

CM_TEST(content_fields, lists_give_one_row_for_each_element) {
    Maker m(12, 200);
    m.put(44, 1u | 1u << 8 | 1u << 30);
    m.point(48, 120);
    m.put(56, 2u);
    m.add(35, 80);
    m.lead(120, 2);
    m.put(128, 3u);
    m.lead(136, 2);
    m.put(144, 25u);
    const auto v = m.read();
    CHECK(row(v, "Ingredients") && row(v, "Ingredients")->kind == Kind::Head);
    CHECK(row(v, "Item") && row(v, "Item")->note == "Count 3");
    CHECK(row(v, "Item", 1) && row(v, "Item", 1)->note == "Count 25" && !row(v, "Item", 2));
    CHECK(row(v, "Crafted by") && row(v, "Crafted by")->value == "Armorsmith, Scribe, bit 30");
}

CM_TEST(content_fields, a_list_that_does_not_fit_is_left_alone) {
    for (const uint32_t count : {0u, 6u, 0x20000000u, 0xFFFFFFFFu}) {
        Maker m(12, 200);
        m.point(48, 120);
        m.put(56, count);
        const auto v = m.read();
        CHECK(row(v, "Ingredients") == nullptr && !knows(v, 48));
    }
    Maker m(12, 200);   // a pointer to another object is no list of this one
    m.lead(48, 0);
    m.put(56, 1u);
    CHECK(row(m.read(), "Ingredients") == nullptr);
    // An object cut off in the middle of what its type has.
    Maker cut(64, 60);
    cut.put(52, 5u);
    CHECK(row(cut.read(), "Name") != nullptr && row(cut.read(), "Kind") == nullptr);
}

CM_TEST(content_fields, a_link_keeps_its_name_only_when_it_leads_there) {
    Maker m(35, 300);
    m.add(66, 60);
    m.add(48, 60);
    m.lead(176, 2);
    CHECK(row(m.read(), "Skin") && row(m.read(), "Skin")->kind == Kind::Link);
    m.object().refs.clear();
    m.lead(176, 3);
    CHECK(row(m.read(), "Skin") == nullptr && !knows(m.read(), 176));
    // Not at hand (another pack, still being read): taken as is.
    const auto blind = cs::read_content_fields(m.pack, m.object());
    CHECK(row(blind, "Skin") != nullptr);
}

CM_TEST(content_fields, dates_times_and_the_name_block) {
    Maker m(406, 200);
    m.put64(40, 0x11100B07E5ull);
    m.put64(48, 0x1163FF07E5ull);   // no such month
    m.point(24, 160);
    m.point(32, 160);
    const auto v = m.read();
    CHECK(row(v, "Starts") && row(v, "Starts")->value == "2021-11-16 17:00 UTC");
    CHECK(row(v, "Ends") == nullptr && !knows(v, 48));
    CHECK(knows(v, 24) && knows(v, 32) && knows(v, 160) && knows(v, 188) && !knows(v, 192));

    Maker every(407, 60);
    every.put64(16, 900'000);
    every.put64(24, 7'200'000);
    every.put64(32, 8'640'000'000ull);   // more than 32 bits
    const auto e = every.read();
    CHECK(row(e, "Lasts") && row(e, "Lasts")->value == "15 minutes");
    CHECK(row(e, "Repeats every") && row(e, "Repeats every")->value == "2 hours");
    CHECK(row(e, "Starts after") && row(e, "Starts after")->value == "100 days");

    CHECK_EQ(cs::field_time_text(750), std::string("0.75 s"));
    CHECK_EQ(cs::field_time_text(60'000), std::string("60 s"));
    CHECK_EQ(cs::field_time_text(86'400'000), std::string("1 day"));
    CHECK_EQ(cs::field_decimal_text(1.5), std::string("1.5"));
    CHECK_EQ(cs::field_decimal_text(-0.00001), std::string("0"));
}

CM_TEST(content_fields, words_that_are_not_in_a_list_stay_numbers) {
    Maker m(35, 300);
    m.put(44, 24u);
    m.put(96, 99u);
    m.put(184, 3u);
    const auto v = m.read();
    CHECK(row(v, "Item type") && row(v, "Item type")->value == "Weapon (24)");
    CHECK(row(v, "Rarity") && row(v, "Rarity")->value == "99");
    CHECK(row(v, "Level") && row(v, "Level")->value == "0");
    CHECK(row(v, "Armor slot") == nullptr);   // a weapon has none
    CHECK_EQ(cs::field_word(cs::FieldWords::ItemType, 6), std::string("Crafting material"));
}
