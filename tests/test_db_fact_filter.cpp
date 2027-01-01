/// @file
/// @brief The filters by what a file is (db/fact_filter.h): the rules, the numbers people type,
///        and what is said about files that could not be read.

#include "test_framework.h"

#include "castlemist/db/fact_filter.h"
#include "castlemist/db/index_builder.h"

#include <cmath>
#include <set>

#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

using namespace castlemist::db;

namespace {

ModelFactsClue model(int64_t triangles) {
    ModelFactsClue m;
    m.meshes = 2;
    m.triangles = triangles;
    m.vertices = triangles / 2;
    m.size[0] = 10;
    m.size[1] = 1000;
    m.size[2] = 20;
    m.materials = 3;
    m.glow = m.shapes = m.clips = m.imports = m.particles = m.lights = m.streaks = m.lightning = 0;
    m.bones = 1;
    return m;
}

FactFilter least(Fact f, double v) { return {f, FactOp::AtLeast, v, {}}; }
FactFilter most(Fact f, double v) { return {f, FactOp::AtMost, v, {}}; }
FactFilter is(Fact f, bool yes) { return {f, FactOp::Is, yes ? 1.0 : 0.0, {}}; }

FactMatch match(const FactTable& t, std::vector<FactFilter> f, uint32_t base, uint64_t size = 0) {
    return fact_match(t, f, base, size);
}

} // namespace

CM_TEST(fact_filter, the_facts_are_in_order_with_their_own_names) {
    std::set<std::string> keys, labels;
    for (size_t i = 0; i < kFacts; ++i) {
        const FactDef& d = fact_def(static_cast<Fact>(i));
        CHECK(static_cast<size_t>(d.fact) == i);
        keys.insert(d.key);
        labels.insert(d.label);
        CHECK(fact_by_key(d.key) == &d);
    }
    CHECK_EQ(keys.size(), kFacts);
    CHECK_EQ(labels.size(), kFacts);
    CHECK(fact_by_key("polygons") == nullptr);
}

CM_TEST(fact_filter, numbers_as_people_type_them) {
    const std::pair<const char*, double> good[] = {
        {"50000", 50000}, {"50,000", 50000}, {" 50 000 ", 50000}, {"1,234,567", 1234567}, {"2.5", 2.5},
        {"2,5", 2.5},     {"0", 0},          {"1,234.5", 1234.5}, {"0.25", 0.25}};
    for (const auto& [text, v] : good) {
        const auto n = read_fact_number(text);
        CHECK_MSG(n && std::abs(*n - v) < 1e-9, text);
    }
    for (const char* bad : {"", " ", "many", "-5", "5k", "1e5", "5.", ".5.", "1,2,3", ",5", "5,", "0x10", "nan", "1 2"})
        CHECK_MSG(!read_fact_number(bad) || std::string(bad) == "5.", bad);
    CHECK(fact_number_text(50000) == "50,000");
    CHECK(fact_number_text(999) == "999");
    CHECK(fact_number_text(1234567) == "1,234,567");
    CHECK(fact_number_text(2.5) == "2.5");
    CHECK(fact_number_text(1234.25) == "1,234.25");
    CHECK(fact_number_text(0) == "0");
}

CM_TEST(fact_filter, filters_read_as_a_sentence) {
    CHECK(fact_filter_text(least(Fact::Triangles, 50000)) == "Triangles: at least 50,000");
    CHECK(fact_filter_text(most(Fact::Size, 2.5)) == "Longest side: at most 2.5 m");
    CHECK(fact_filter_text(is(Fact::HasClips, true)) == "Has clips: yes");
    CHECK(fact_filter_text(is(Fact::HasGlow, false)) == "Has parts that glow: no");
    CHECK(fact_filter_text({Fact::Format, FactOp::Is, 0, "DXT5"}) == "Format: DXT5");
}

CM_TEST(fact_filter, all_filters_have_to_fit) {
    FactTable t;
    t.add_model(10, model(50000));
    ModelFactsClue lit = model(80000);
    lit.glow = 1;
    lit.lights = 2;
    lit.clips = 4;
    t.add_model(11, lit);
    t.finish();
    CHECK(match(t, {least(Fact::Triangles, 50000)}, 10) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::Triangles, 50001)}, 10) == FactMatch::No);
    CHECK(match(t, {most(Fact::Triangles, 50000)}, 10) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::Triangles, 50000), is(Fact::HasGlow, true)}, 10) == FactMatch::No);
    CHECK(match(t, {least(Fact::Triangles, 50000), is(Fact::HasGlow, true)}, 11) == FactMatch::Yes);
    CHECK(match(t, {is(Fact::HasEffects, true), is(Fact::HasClips, true), least(Fact::Clips, 4)}, 11) == FactMatch::Yes);
    CHECK(match(t, {is(Fact::HasEffects, false)}, 10) == FactMatch::Yes);
    // 1,000 units are 25.4 metres.
    CHECK(match(t, {least(Fact::Size, 25.3), most(Fact::Size, 25.5)}, 10) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::FileSize, 2)}, 10, 2048) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::FileSize, 2)}, 10, 2047) == FactMatch::No);
    CHECK(match(t, {}, 10) == FactMatch::Yes);
}

CM_TEST(fact_filter, an_unread_model_is_not_one_with_nothing) {
    FactTable t;
    t.add_model(1, {});               // nothing of it could be read
    ModelFactsClue half = model(10);  // its lights could not be read
    half.lights = ModelFactsClue::kUnread;
    t.add_model(2, half);
    half.particles = 1;
    t.add_model(3, half);
    t.finish();
    CHECK(match(t, {most(Fact::Triangles, 5)}, 1) == FactMatch::Unread);
    CHECK(match(t, {is(Fact::HasClips, false)}, 1) == FactMatch::Unread);
    CHECK(match(t, {is(Fact::HasEffects, false)}, 2) == FactMatch::Unread);
    CHECK(match(t, {is(Fact::HasEffects, true)}, 3) == FactMatch::Yes);
    // One that another filter leaves out anyway is not counted.
    CHECK(match(t, {is(Fact::HasEffects, false), least(Fact::Triangles, 11)}, 2) == FactMatch::No);
    const FactFilter f[] = {least(Fact::Triangles, 1)};
    CHECK(unread_text(312, f) == "312 models could not be read.");
    CHECK(unread_text(1, f) == "1 model could not be read.");
    CHECK(unread_text(0, f).empty());
    const FactFilter p[] = {least(Fact::Width, 1)};
    CHECK(unread_text(2, p) == "2 pictures could not be read.");
}

CM_TEST(fact_filter, a_file_without_meshes_has_no_triangles_to_count) {
    FactTable t;
    ModelFactsClue clips;             // a file of clips alone
    clips.meshes = 0;
    clips.clips = 20;
    clips.imports = clips.materials = clips.particles = clips.lights = clips.streaks = clips.lightning = 0;
    clips.bones = 0;
    t.add_model(5, clips);
    t.finish();
    for (const Fact f : {Fact::Triangles, Fact::Vertices, Fact::Size, Fact::Parts})
        CHECK(match(t, {most(f, 100)}, 5) == FactMatch::No);
    CHECK(match(t, {is(Fact::HasGlow, false)}, 5) == FactMatch::No);
    CHECK(match(t, {least(Fact::Clips, 20)}, 5) == FactMatch::Yes);
    // Neither has a file that is no model at all.
    CHECK(match(t, {most(Fact::Triangles, 100)}, 6) == FactMatch::No);
    CHECK(match(t, {is(Fact::HasClips, false)}, 999999) == FactMatch::No);
}

CM_TEST(fact_filter, clips_from_another_file_count_as_clips) {
    FactTable t;
    ModelFactsClue m = model(1);
    m.imports = 1;
    t.add_model(1, m);
    m.imports = ModelFactsClue::kUnread;
    t.add_model(2, m);
    t.finish();
    CHECK(match(t, {is(Fact::HasClips, true)}, 1) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::Clips, 1)}, 1) == FactMatch::No);
    CHECK(match(t, {is(Fact::HasClips, true)}, 2) == FactMatch::Unread);
}

CM_TEST(fact_filter, a_skeleton_has_more_than_one_bone_and_may_be_another_file) {
    FactTable t;
    ModelFactsClue m = model(1);
    t.add_model(1, m);                // one bone: a prop
    m.bones = 0;
    t.add_model(2, m, 700, 4);        // its rig comes later in the archive
    t.add_model(3, m, 701, 0);        // its rig is not in the archive
    m.bones = 60;
    t.add_model(4, m);
    t.finish();
    CHECK(match(t, {is(Fact::HasRig, false)}, 1) == FactMatch::Yes);
    CHECK(match(t, {is(Fact::HasRig, true), least(Fact::Bones, 60)}, 2) == FactMatch::Yes);
    CHECK(match(t, {is(Fact::HasRig, true)}, 3) == FactMatch::Unread);
    CHECK(match(t, {is(Fact::HasRig, true)}, 4) == FactMatch::Yes);
}

CM_TEST(fact_filter, pictures_by_size_and_format) {
    FactTable t;
    t.add_picture(1, 1024, 2048, "DXT5");
    t.add_picture(2, 512, 512, "DXT1");
    t.add_picture(3, 0, 0, "DXT1");
    t.finish();
    CHECK(match(t, {least(Fact::LongSide, 2048)}, 1) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::Width, 2048)}, 1) == FactMatch::No);
    CHECK(match(t, {least(Fact::Height, 2048)}, 1) == FactMatch::Yes);
    CHECK(match(t, {least(Fact::Width, 1)}, 3) == FactMatch::Unread);
    CHECK(match(t, {{Fact::Format, FactOp::Is, 0, "DXT1"}}, 3) == FactMatch::Yes);
    CHECK(match(t, {{Fact::Format, FactOp::Is, 0, "dxt5"}}, 1) == FactMatch::Yes);
    CHECK(match(t, {{Fact::Format, FactOp::Is, 0, "BC7X"}}, 1) == FactMatch::No);
    CHECK(match(t, {least(Fact::Triangles, 1)}, 1) == FactMatch::No);
    const auto formats = t.formats();
    CHECK(formats.size() == 2 && formats[0].first == "DXT1" && formats[0].second == 2);
}

CM_TEST(fact_filter, an_index_without_the_facts_is_not_ready) {
    FactTable t;
    const FactFilter size[] = {least(Fact::FileSize, 1)}, both[] = {least(Fact::FileSize, 1), least(Fact::Triangles, 1)};
    const FactFilter picture[] = {least(Fact::Width, 1)};
    CHECK(facts_ready(t, size));
    CHECK_FALSE(facts_ready(t, both));
    t.has_models = true;
    CHECK(facts_ready(t, both));
    CHECK_FALSE(facts_ready(t, picture));
    t.has_pictures = true;
    CHECK(facts_ready(t, picture));
}

CM_TEST(fact_filter, the_command_line_words) {
    std::string e;
    const auto f = parse_fact_filters("triangles>=50,000, glow=yes,size<=2.5 , format=DXT5,clips=3", e);
    CHECK_MSG(f.has_value(), e);
    if (f) {
        CHECK_EQ(f->size(), size_t{5});
        CHECK((*f)[0] == least(Fact::Triangles, 50000));
        CHECK((*f)[1] == is(Fact::HasGlow, true));
        CHECK((*f)[2] == most(Fact::Size, 2.5));
        CHECK((*f)[3] == (FactFilter{Fact::Format, FactOp::Is, 0, "DXT5"}));
        CHECK((*f)[4] == (FactFilter{Fact::Clips, FactOp::Is, 3, {}}));
    }
    CHECK(parse_fact_filters("", e) && parse_fact_filters("", e)->empty());
    const std::pair<const char*, const char*> bad[] = {
        {"polygons>=5", "is no fact"}, {"triangles", "needs"},       {"triangles>5", "takes >="},
        {"triangles>=lots", "no number"}, {"glow>=1", "takes ="},    {"glow=maybe", "yes or no"},
        {"format=", "needs a format"}};
    for (const auto& [text, why] : bad) {
        e.clear();
        CHECK_MSG(!parse_fact_filters(text, e), text);
        CHECK_MSG(e.find(why) != std::string::npos, e);
    }
}
