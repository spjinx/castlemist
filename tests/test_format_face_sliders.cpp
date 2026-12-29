/// @file
/// @brief The face slider records (format/face_sliders.h) on a small pack made here. The game's
///        own ones: test_ripper_face_sliders.cpp.

#include "test_framework.h"

#include "castlemist/format/face_sliders.h"

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

using namespace castlemist::face;

namespace {

struct Bytes {
    std::vector<uint8_t> d;
    template <class T>
    void put(size_t at, T v) {
        if (d.size() < at + sizeof v) d.resize(at + sizeof v, 0);
        std::memcpy(d.data() + at, &v, sizeof v);
    }
    void list(size_t at, uint64_t first, uint64_t count) { put(at, first), put(at + 8, count); }
};

constexpr size_t kGroups = 0x140, kOptions = 0x240, kPayloads = 0x340, kChild = 0x440;

void option(Bytes& c, size_t i, uint32_t text, uint32_t kind, float low, float high, uint64_t region, uint64_t a, uint64_t b) {
    const size_t o = kOptions + 24 * i, p = kPayloads + 48 * i;
    c.put(o + 4, text), c.put(o + 8, kind), c.put(o + 16, static_cast<uint64_t>(p));
    c.put(p, uint32_t{255}), c.put(p + 12, low), c.put(p + 16, high);
    c.put(p + 24, region), c.put(p + 32, a), c.put(p + 40, b);
}

/// One record: a race's look, a face, "Eyes" with two sliders, another control and a slider with
/// no range, and in a group under it one slider whose text is not known.
std::vector<uint8_t> record() {
    Bytes c;
    c.put(0x100, uint32_t{0});   // the look's string
    c.put(0x120 + 8, name_token("katjafa"));
    c.list(0x38, 0x120, 1);
    c.list(0x68, kGroups, 1);
    c.list(0x78, 0x100, 1);
    c.list(kGroups + 8, kOptions, 4);
    c.put(kGroups + 24, static_cast<uint64_t>(kChild));
    c.put(kGroups + 32, uint32_t{1692});   // Eyes
    option(c, 0, 1687, 2, -0.75f, 1.0f, 0, name_token("eyessize"), 0);                         // Iris Size
    option(c, 1, 290175, 2, -1.0f, 1.0f, 0, name_token("eyesopen"), name_token("eyesclose"));  // Openness
    option(c, 2, 1688, 1, -1.0f, 1.0f, 0, name_token("brow"), 0);
    option(c, 3, 1688, 2, 1.0f, -1.0f, 0, name_token("brow"), 0);
    option(c, 4, 4000000000u, 2, -1.0f, 1.0f, name_token("head size"), 0, 0);
    c.list(kChild + 8, kGroups + 48, 1);
    c.list(kGroups + 48 + 8, kOptions + 24 * 4, 1);
    c.put(kGroups + 48 + 32, uint32_t{305580});   // Head Shape
    c.put(0x600, uint32_t{0});
    return c.d;
}

/// A content pack ("cntc") of this content and one string.
std::vector<uint8_t> pack(const std::vector<uint8_t>& content, const std::string& text, uint32_t type = kSliderContentType) {
    constexpr size_t kMain = 12, kArrays = kMain + 16 + 4, kEnd = kArrays + 11 * 12;
    Bytes b;
    b.put(kEnd - 1, uint8_t{0});
    const auto array = [&](size_t i, size_t count, size_t at) {
        const size_t p = kArrays + 12 * i;
        b.put(p, static_cast<uint32_t>(count));
        if (count) b.put(p + 4, static_cast<int64_t>(at) - static_cast<int64_t>(p + 4));
    };
    for (const auto& [at, c] : {std::pair{size_t{0}, 'P'}, {1, 'F'}, {2, '\5'}, {6, '\14'}, {8, 'c'}, {9, 'n'}, {10, 't'}, {11, 'c'},
                                {kMain, 'M'}, {kMain + 1, 'a'}, {kMain + 2, 'i'}, {kMain + 3, 'n'}})
        b.put(at, c);
    b.put(kEnd, type), b.put(kEnd + 4, uint32_t{0}), b.put(kEnd + 8, uint64_t{0});
    array(3, 1, kEnd);
    const size_t s = kEnd + 16, chars = s + 8;
    b.put(s, static_cast<int64_t>(chars - s));
    for (size_t i = 0; i <= text.size(); ++i) b.put(chars + 2 * i, static_cast<uint16_t>(i < text.size() ? text[i] : 0));
    array(9, 1, s);
    const size_t at = b.d.size();
    b.d.insert(b.d.end(), content.begin(), content.end());
    array(10, content.size(), at);
    b.put(kMain + 4, static_cast<uint32_t>(b.d.size() - (kMain + 8)));
    return b.d;
}

std::string look(int race, int sex) {
    std::string s = "appearanceV0='";
    for (int i = 0; i < 40; ++i) s += (i ? "," : "") + std::to_string(i == 27 ? race : i == 29 ? sex : 128);
    return s + "'";
}

} // namespace

CM_TEST(face_slider_records, a_record_reads_with_its_groups_names_and_ranges) {
    const std::vector<SliderSet> sets = parse_slider_sets(pack(record(), look(2, 1)));
    CHECK_EQ(sets.size(), size_t{1});
    if (sets.empty()) return;
    const SliderSet& s = sets[0];
    CHECK_EQ(s.race, std::string("HumanFemale"));
    CHECK(s.faces == std::vector<uint64_t>{name_token("katjafa")});
    CHECK_EQ(s.sliders.size(), size_t{3});
    const Slider* iris = s.find("Iris Size");
    const Slider* open = s.find("Eye Openness");   // "Openness" alone says too little
    const Slider* head = s.find("Head size");      // a text this build does not know: the target's own name
    CHECK(iris && open && head);
    if (!iris || !open || !head) return;
    CHECK_EQ(iris->group, std::string("Eyes"));
    CHECK_EQ(open->label, std::string("Openness"));
    CHECK_EQ(head->group, std::string("Head Shape"));
    CHECK_EQ(head->region, name_token("head size"));
    CHECK_EQ(open->positive, name_token("eyesclose"));
    CHECK_NEAR(iris->value(107.0f / 255), -0.015686f, 1e-5f);   // the research note's worked example
    CHECK_NEAR(iris->value(0), -0.75f, 1e-6f);
    CHECK_NEAR(iris->value(1), 1.0f, 1e-6f);
}

CM_TEST(face_slider_records, a_damaged_record_is_left_out) {
    CHECK(parse_slider_sets({}).empty());
    CHECK(parse_slider_sets(pack(record(), "no look")).empty());      // no race
    CHECK(parse_slider_sets(pack(record(), look(9, 0))).empty());     // no such race
    CHECK(parse_slider_sets(pack(record(), look(2, 1), 1)).empty());  // another content type
    const std::vector<uint8_t> whole = record();
    for (size_t n = 0; n < whole.size(); n += 7)   // cut anywhere: no read past the end
        for (const SliderSet& s : parse_slider_sets(pack({whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n)}, look(2, 1))))
            CHECK(s.sliders.size() <= 3);
    for (const size_t at : {size_t{0x68}, size_t{0x70}, kGroups + 8, kGroups + 16, kGroups + 24, kOptions + 16}) {
        Bytes c{record()};
        c.put(at, ~uint64_t{0} - 3);
        for (const SliderSet& s : parse_slider_sets(pack(c.d, look(2, 1)))) CHECK(s.sliders.size() <= 3);
    }
    Bytes loop{record()};
    loop.put(kGroups + 48 + 24, static_cast<uint64_t>(kChild));   // a group inside itself ends
    const std::vector<SliderSet> sets = parse_slider_sets(pack(loop.d, look(2, 1)));
    CHECK(sets.size() == 1 && sets[0].sliders.size() < 16);
    // 64 groups that each hold all 64 again: read to the end, that is a thousand million groups.
    Bytes wide{record()};
    constexpr size_t kList = 0x800, kMany = 0x840;
    wide.list(kList + 8, kMany, 64);
    wide.put(kMany + 64 * 48, uint32_t{0});
    for (size_t i = 0; i < 64; ++i) wide.put(kMany + 48 * i + 24, static_cast<uint64_t>(kList));
    wide.put(kGroups + 24, static_cast<uint64_t>(kList));
    CHECK_EQ(parse_slider_sets(pack(wide.d, look(2, 1))).size(), size_t{1});
}

CM_TEST(face_slider_records, an_older_look_keeps_what_the_game_has) {
    SliderSet set;
    const auto add = [&](const char* name, uint64_t region, uint64_t a, uint64_t b) {
        Slider s;
        s.name = name, s.low = -1, s.high = 1, s.region = region, s.negative = a, s.positive = b;
        set.sliders.push_back(s);
    };
    add("Upper Lip", 0, name_token("lipshithin"), name_token("lipshifull"));
    add("Jaw Width", name_token("jaw"), 0, 0);
    std::vector<std::string> unknown;
    const auto m = match_sliders(set, {{"Upper Lip Fullness", 0.8f}, {"Jaw Width", 0.2f}, {"Head Width", 1.0f}, {"typed", 0.1f}}, &unknown);
    CHECK_EQ(m.size(), size_t{2});
    CHECK_EQ(m.at("Upper Lip"), 0.8f);
    CHECK_EQ(m.at("Jaw Width"), 0.2f);
    CHECK((unknown == std::vector<std::string>{"Head Width", "typed"}));
    // Both names: the game's own goes first.
    CHECK_EQ(match_sliders(set, {{"Upper Lip", 0.3f}, {"Upper Lip Fullness", 0.8f}}).at("Upper Lip"), 0.3f);
    CHECK(known_slider_name("Upper Lip Fullness") && known_slider_name("Iris Size") && known_slider_name("Eye Openness"));
    CHECK(!known_slider_name("C:/typed") && !known_slider_name(""));
}
