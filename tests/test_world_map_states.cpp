/// @file
/// @brief Tests for what comes and goes on a map (world/map_states.h): the reader on hand-made packs, the
///        rows, their start states, states set one after the other, collision, and a scene that keeps what is there.

#include "test_framework.h"

#include "castlemist/world/map_states.h"
#include "castlemist/world/walk.h"

#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

namespace cc = castlemist::cntc;
namespace cw = castlemist::world;
using Act = cw::MapAct::Kind;
using Row = cw::MapChoice::Kind;

namespace {

cw::MapTag tag(uint32_t n) { return {n, n, n, n}; }

/// A clip's token64 from its letters.
uint64_t clip(const char* name) {
    uint64_t t = 0;
    for (int i = 0; name[i]; ++i) t |= uint64_t(name[i] - 'a' + 1) << (5 * i);
    return t;
}

struct Table {
    cw::MapStateTable t;
    uint32_t effect(const char* code, std::vector<cw::MapAct> acts, bool keeps = false) {
        t.effects.push_back({static_cast<uint32_t>(t.effects.size()), code, keeps, std::move(acts), {}});
        return static_cast<uint32_t>(t.effects.size() - 1);
    }
    void group(const char* code, std::vector<uint32_t> effects) {
        t.switches.push_back({static_cast<uint32_t>(t.switches.size() + 1), code, std::move(effects)});
    }
    std::shared_ptr<const cw::MapStateTable> get() const { return std::make_shared<const cw::MapStateTable>(t); }
};

/// A map whose prop i (number i + 1) and lamp group i stand on the layers they are given; layer n has tag(n).
struct Map {
    cw::WorldScene s;
    explicit Map(uint32_t layers = 70) {
        auto& L = s.environment.layers;
        L.present = true;
        for (uint32_t n = 1; n < layers; ++n) L.layers.push_back({n, {tag(n)}});
        s.models.push_back({});
    }
    static std::vector<uint32_t> mask(const std::vector<uint32_t>& on) {
        std::vector<uint32_t> w(3, 0);
        for (const uint32_t n : on) w[n / 32] |= 1u << (n % 32);
        return w;
    }
    uint32_t prop(const std::vector<uint32_t>& on, const char* list = "propArray") {
        cw::PropInstance p;
        p.guid = p.own = s.props.size() + 1;
        p.group = list;
        s.environment.layers.props.push_back({p.own, mask(on)});
        s.props.push_back(p);
        return static_cast<uint32_t>(s.props.size() - 1);
    }
    uint32_t lamp(const std::vector<uint32_t>& on) {
        auto& L = s.environment.lights;
        const uint32_t g = static_cast<uint32_t>(L.groups.size());
        L.groups.emplace_back();
        L.groups.back().guid = 100 + g;
        L.groups.back().lights = 1;
        L.lights.emplace_back();
        L.lights.back().groupIndex = static_cast<int>(g);
        s.environment.layers.lights.push_back({100 + g, mask(on)});
        return g;
    }
};

std::string there(const cw::MapShown& s) {
    std::string out;
    for (const uint8_t p : s.prop) out += p ? '1' : '0';
    return out;
}

/// Lion's Arch in small: a prop that is always there (0), Halloween (1, 2 and a lamp) and a statue in two versions (3 | 4).
struct Town {
    Map m;
    Table t;
    Town() {
        m.prop({31});
        m.prop({40});
        m.prop({31, 40});
        m.prop({5});
        m.prop({6});
        m.lamp({40});
        m.lamp({31});
        t.group("SIrRg.qt02s", {t.effect("v.a", {{Act::Show, tag(5)}, {Act::Hide, tag(6)}}), t.effect("v.b", {{Act::Show, tag(6)}, {Act::Hide, tag(5)}})});
        t.group("G2iza.sO5Pp", {t.effect("h.off", {{Act::Hide, tag(40)}}), t.effect("h.on", {{Act::Show, tag(40)}})});
    }
    cw::MapChoices choices() const { return cw::map_choices(m.s, t.get()); }
};

} // namespace

CM_TEST(world_map_states, rows_and_a_normal_day) {
    const Town town;
    const cw::MapChoices c = town.choices();
    CHECK_EQ(c.rows.size(), size_t(2));
    if (c.rows.size() != 2) return;
    CHECK(c.rows[0].kind == Row::Festival && c.rows[1].kind == Row::Version);
    CHECK_EQ(c.rows[0].name, std::string("Halloween"));
    CHECK_EQ(c.rows[0].hint, std::string("Code G2iza.sO5Pp, number 2"));
    CHECK_EQ(c.rows[0].props, size_t(2));
    CHECK_EQ(c.rows[0].lamps, size_t(1));
    CHECK_EQ(c.rows[0].states[0].name + c.rows[0].states[1].name, std::string("OffOn"));
    CHECK_EQ(c.rows[1].name + c.rows[1].states[1].name, std::string("BuildingVersion 2"));

    cw::MapShown s = cw::show_normal_day(town.m.s, c);
    CHECK_EQ(there(s), std::string("10010"));
    CHECK(!s.lit(0) && s.lit(1));
    CHECK_EQ(there(cw::show_everything(town.m.s, c)), std::string("11111"));
    // Each state undoes the one before with its own list.
    cw::pick_state(c, 0, 1, s);
    cw::pick_state(c, 1, 1, s);
    CHECK_EQ(there(s), std::string("11101"));
    CHECK(s.lit(0));
    CHECK_EQ(cw::words_of(c, s), std::string("G2iza.sO5Pp=2,SIrRg.qt02s=2"));
    cw::pick_state(c, 0, 0, s);
    cw::pick_state(c, 1, 0, s);
    CHECK(s == cw::show_normal_day(town.m.s, c));
    // From everything, one pick changes only what it names.
    s = cw::show_everything(town.m.s, c);
    cw::pick_state(c, 1, 0, s);
    CHECK_EQ(there(s), std::string("11110"));
    CHECK_EQ(s.picked[0], -1);
    const std::string words = cw::words_of(c, s);
    CHECK_EQ(words, std::string("all,SIrRg.qt02s=1"));
    cw::MapShown back;
    std::string why;
    CHECK(cw::shown_by_words(town.m.s, c, words, back, why) && back == s);
    CHECK_EQ(cw::words_of(c, cw::show_everything(town.m.s, c)), std::string("all"));
    CHECK_EQ(cw::words_of(c, cw::show_normal_day(town.m.s, c)), std::string("normal"));
}

CM_TEST(world_map_states, a_prop_that_is_not_there_comes_with_its_row) {
    const Town town;
    const cw::MapChoices c = town.choices();
    cw::MapShown s = cw::show_normal_day(town.m.s, c);
    CHECK_EQ(cw::bring_prop(c, 0, s), -1);   // it is there
    CHECK(s == cw::show_normal_day(town.m.s, c));
    CHECK_EQ(cw::bring_prop(c, 1, s), 0);    // Halloween, and nothing else
    CHECK_EQ(there(s), std::string("11110"));
    CHECK_EQ(cw::bring_prop(c, 4, s), 1);    // the other statue takes the first one's place
    CHECK_EQ(there(s), std::string("11101"));
    CHECK_EQ(s.picked[0] * 10 + s.picked[1], 11);
}

CM_TEST(world_map_states, the_place_of_a_row) {
    Town town;
    for (uint32_t i = 0; i < 5; ++i) town.m.s.props[i].world[12] = 100.0f * static_cast<float>(i);
    const cw::MapChoices c = town.choices();
    float at[3], reach = 0;
    // A festival that is not there: where all of its things would be.
    CHECK(cw::choice_place(town.m.s, c, 0, cw::show_normal_day(town.m.s, c), at, reach));
    CHECK(at[0] == 100 || at[0] == 200);
    // The version that is there, and not the other one.
    CHECK(cw::choice_place(town.m.s, c, 1, cw::show_normal_day(town.m.s, c), at, reach));
    CHECK_EQ(at[0], 300.0f);
    CHECK_EQ(reach, 0.0f);
    CHECK(!cw::choice_place(town.m.s, c, 9, {}, at, reach));
    // In two places: the one with more, not the empty middle.
    Map m;
    for (int i = 0; i < 5; ++i) {
        m.prop({1});
        m.s.props.back().world[12] = i < 2 ? 0.0f : 9000.0f + 10.0f * static_cast<float>(i);
    }
    Table t;
    t.effect("a.on", {{Act::Show, tag(1)}});
    t.effect("a.off", {{Act::Hide, tag(1)}});
    const cw::MapChoices two = cw::map_choices(m.s, t.get());
    CHECK(cw::choice_place(m.s, two, 0, cw::show_everything(m.s, two), at, reach));
    CHECK_EQ(at[0], 9030.0f);
}

CM_TEST(world_map_states, a_choice_in_words) {
    const Town town;
    const cw::MapChoices c = town.choices();
    const auto get = [&](const char* words) {
        cw::MapShown s;
        std::string why;
        return cw::shown_by_words(town.m.s, c, words, s, why) ? there(s) : why;
    };
    CHECK_EQ(get("normal"), std::string("10010"));
    CHECK_EQ(get(""), std::string("10010"));
    CHECK_EQ(get("all"), std::string("11111"));
    CHECK_EQ(get("halloween, building=2"), std::string("11101"));
    CHECK_EQ(get("all,G2iza.sO5Pp=off"), std::string("10011"));
    CHECK_EQ(get("wintersday"), std::string("nothing on this map is called \"wintersday\""));
    CHECK_EQ(get("building=3"), std::string("\"Building\" has no state \"3\"; it has: Version 1, Version 2"));
}

CM_TEST(world_map_states, single_effects_pair_up) {
    Map m;
    m.prop({1});
    m.prop({2});
    m.prop({3});
    m.lamp({4});
    Table t;
    t.effect("a.on", {{Act::Show, tag(1)}});
    t.effect("a.off", {{Act::Hide, tag(1)}});
    t.effect("a.off2", {{Act::Hide, tag(1)}});     // the same again
    t.effect("b.alone", {{Act::Hide, tag(2)}});    // nothing brings it back: no row, it stays
    t.effect("c.glow", {{Act::Clip, tag(3), clip("flicker")}});
    t.effect("c.on", {{Act::Clip, tag(3), clip("on")}});
    t.effect("d.on", {{Act::Show, tag(4)}});
    t.effect("d.off", {{Act::Hide, tag(4)}});
    t.effect("e.on", {{Act::Show, tag(60)}});      // not on this map
    t.effect("e.off", {{Act::Hide, tag(60)}});
    const cw::MapChoices c = cw::map_choices(m.s, t.get());
    CHECK_EQ(c.rows.size(), size_t(3));
    if (c.rows.size() != 3) return;
    CHECK(c.rows[0].kind == Row::OnOff && c.rows[1].kind == Row::Light && c.rows[2].kind == Row::Clip);
    CHECK_EQ(c.rows[0].states.size(), size_t(2));
    CHECK_EQ(c.rows[0].states[0].name, std::string("On"));
    CHECK_EQ(c.rows[2].states[1].name, std::string("On"));
    const cw::MapShown s = cw::show_normal_day(m.s, c);
    CHECK_EQ(there(s), std::string("111"));   // what a file says is there is there
    CHECK(s.lit(0));
    CHECK_EQ(s.clip_of(2), clip("on"));
}

CM_TEST(world_map_states, keeps_change_together) {
    Map m;
    Table t;
    for (uint32_t k = 0; k < 3; ++k) {
        std::vector<uint32_t> states;
        for (uint32_t v = 0; v < 3; ++v) m.prop({1 + k * 3 + v});
        for (uint32_t v = 0; v < 3; ++v) {
            std::vector<cw::MapAct> acts;
            for (uint32_t o = 0; o < 3; ++o) acts.push_back({o == v ? Act::Show : Act::Hide, tag(1 + k * 3 + o)});
            states.push_back(t.effect("keep", acts));
        }
        t.group(("keep" + std::to_string(k)).c_str(), states);
    }
    const cw::MapChoices c = cw::map_choices(m.s, t.get());
    CHECK_EQ(c.rows.size(), size_t(4));
    if (c.rows.size() != 4) return;
    CHECK_EQ(c.rows[0].name + c.rows[1].name, std::string("All buildingsBuilding 1"));
    CHECK_EQ(c.rows[0].props, size_t(9));
    cw::MapShown s = cw::show_normal_day(m.s, c);
    CHECK_EQ(there(s), std::string("100100100"));
    CHECK_EQ(s.picked[0], 0);
    cw::pick_state(c, 0, 2, s);
    CHECK_EQ(there(s), std::string("001001001"));
    cw::pick_state(c, 2, 1, s);
    CHECK_EQ(there(s), std::string("001010001"));
    CHECK_EQ(s.picked[0], -1);
}

CM_TEST(world_map_states, a_guild_hall_starts_finished) {
    Map m;
    m.s.mapFileId = 1255378;
    m.prop({1});
    m.prop({2}, "propAnimArray");
    m.prop({2}, "propInstanceArray");
    Table t;
    std::vector<uint32_t> states;
    for (const char* k : {"demolish", "demolish", "rebuild", "on"})
        states.push_back(t.effect(k, {{states.size() < 1 ? Act::Hide : Act::Show, tag(1)}, {Act::Clip, tag(2), clip(k)}}));
    t.group("hall", states);
    const cw::MapChoices c = cw::map_choices(m.s, t.get());
    CHECK_EQ(c.rows.size(), size_t(1));
    if (c.rows.size() != 1) return;
    std::string names;
    for (const auto& s : c.rows[0].states) names += s.name + "|";
    CHECK_EQ(names, std::string("Not built|Half built|Being built|Done|"));
    const cw::MapShown s = cw::show_normal_day(m.s, c);
    CHECK_EQ(s.picked[0], 3);
    CHECK_EQ(s.clip_of(1), clip("on"));
    CHECK_EQ(s.clip_of(2), uint64_t(0));   // the game plays nothing on a prop of the lists of copies
}

CM_TEST(world_map_states, a_copy_has_layers_of_its_own) {
    Map m;
    m.prop({1}, "propInstanceArray");
    cw::PropInstance copy = m.s.props[0];
    copy.own = 77;                          // not in the chunk: as its base
    m.s.props.push_back(copy);
    copy.own = 78;
    m.s.environment.layers.props.push_back({78, Map::mask({31})});
    m.s.props.push_back(copy);
    Table t;
    t.group("x", {t.effect("on", {{Act::Show, tag(1)}}), t.effect("off", {{Act::Hide, tag(1)}})});
    const cw::MapChoices c = cw::map_choices(m.s, t.get());
    CHECK_EQ(c.rows.size(), size_t(1));
    if (c.rows.empty()) return;
    cw::MapShown s = cw::show_normal_day(m.s, c);
    cw::pick_state(c, 0, 1, s);
    CHECK_EQ(there(s), std::string("001"));
}

CM_TEST(world_map_states, collision_goes_with_the_prop_unless_the_effect_keeps_it) {
    Map m;
    m.prop({1});
    m.prop({2});
    m.s.collision.meshes.push_back({{0, 0, 0, 10, 0, 0, 0, 10, 0}, {0, 1, 2}, {}});
    for (uint32_t i = 0; i < 3; ++i) {
        cw::CollisionInstance x;
        for (int k = 0; k < 4; ++k) x.world[k * 5] = 1;
        x.world[12] = 100.0f * static_cast<float>(i);
        x.group = i < 2 ? "prop" : "obs";
        x.token = i < 2 ? i + 1 : 0;
        m.s.collision.instances.push_back(x);
    }
    Table t;
    t.group("a", {t.effect("on", {{Act::Show, tag(1)}}), t.effect("off", {{Act::Hide, tag(1)}})});
    t.group("b", {t.effect("on", {{Act::Show, tag(2)}}), t.effect("off", {{Act::Hide, tag(2)}}, true)});
    const cw::MapChoices c = cw::map_choices(m.s, t.get());
    cw::MapShown s = cw::show_normal_day(m.s, c);
    CHECK(cw::open_collision(m.s, s) == (std::vector<uint8_t>{0, 0, 0}));
    cw::pick_state(c, 0, 1, s);
    cw::pick_state(c, 1, 1, s);
    CHECK_EQ(there(s), std::string("00"));
    CHECK(cw::open_collision(m.s, s) == (std::vector<uint8_t>{1, 0, 0}));

    cw::CollisionIndex index = cw::CollisionIndex::build(m.s, false);
    const auto hits = [&](float x) {
        const float from[3] = {x + 1, 1, -5}, down[3] = {0, 0, 1};
        return index.raycast(from, down, 100).has_value();
    };
    CHECK(hits(0) && hits(100) && hits(200));
    index.hide_things(cw::open_collision(m.s, s));
    CHECK(!hits(0) && hits(100) && hits(200));
    std::vector<uint32_t> in;
    const float lo[3] = {-1, -1, -1}, hi[3] = {300, 300, 1};
    index.triangles_in(lo, hi, in);
    CHECK_EQ(in.size(), size_t(2));
    index.hide_things({});
    CHECK(hits(0));
}

CM_TEST(world_map_states, a_scene_keeps_what_is_there) {
    Town town;
    cw::WorldScene& w = town.m.s;
    w.props[4].on = 3;
    w.motion.animatedProps = {1, 3};
    w.extras.decalProps = {{0, 1, 0}, {0, 3, 1}};
    const cw::MapChoices c = town.choices();
    cw::MapShown s = cw::show_normal_day(w, c);
    s.clip[3] = clip("on");
    cw::keep_shown(w, s);
    CHECK_EQ(w.props.size(), size_t(2));
    if (w.props.size() != 2) return;
    CHECK_EQ(w.props[1].own, uint64_t(4));
    CHECK_EQ(w.props[1].animSequence, clip("on"));
    CHECK(w.motion.animatedProps == std::vector<uint32_t>{1});
    CHECK_EQ(w.extras.decalProps.size(), size_t(1));
    if (!w.extras.decalProps.empty()) CHECK_EQ(w.extras.decalProps[0].prop, 1u);
    CHECK_EQ(w.environment.lights.lights.size(), size_t(1));
    CHECK_EQ(w.environment.lights.groups.size(), size_t(2));
}

CM_TEST(world_map_states, the_reader_on_packs_made_by_hand) {
    // Pack 0 has the tags and a sound area, pack 1 the effect and the switch.
    const auto object = [](cc::Pack& p, uint32_t type, uint32_t bytes, const char* code = "") {
        cc::Object o;
        o.type = type;
        o.begin = static_cast<uint32_t>(p.content.size());
        o.end = o.begin + bytes;
        o.code_name = code;
        p.content.resize(o.end, 0);
        p.objects.push_back(o);
        return p.objects.size() - 1;
    };
    const auto word = [](cc::Pack& p, size_t o, uint32_t field, uint32_t v) { std::memcpy(p.content.data() + p.objects[o].begin + field, &v, 4); };
    const auto point = [](cc::Pack& p, size_t o, uint32_t field, uint32_t to, bool other = false) {
        p.objects[o].refs.push_back({field, 0, to, other});
    };
    cc::Pack a, b;
    for (uint32_t i = 0; i < 2; ++i) {
        const size_t t = object(a, 160, 0x20);
        for (uint32_t k = 0; k < 4; ++k) word(a, t, 4 * k, 7 + i);
    }
    const uint32_t tag0 = a.objects[0].begin, tag1 = a.objects[1].begin;
    const size_t area = object(a, 106, 0x70), place = object(a, 257, 0x40);
    word(a, area, 0x14, 4711);
    point(a, area, 0x50, a.objects[place].begin + 0x30);
    word(a, area, 0x58, 1);
    point(a, place, 0x30, tag1);

    const size_t e = object(b, 272, 0xc0, "CODE.EFFCT");
    const uint32_t at = b.objects[e].begin;
    word(b, e, 0x14, 12);
    point(b, e, 0x28, at + 0x50);
    word(b, e, 0x30, 2);
    word(b, e, 0x58, 1);                          // hide
    point(b, e, 0x60, tag0, true);
    point(b, e, 0x68, at + 0xb0);                 // the clip's name
    word(b, e, 0x70, 2);
    point(b, e, 0x78, tag1, true);
    word(b, e, 0xb0, 99);
    point(b, e, 0x38, at + 0x90);
    word(b, e, 0x40, 1);
    point(b, e, 0x90, tag1, true);
    word(b, e, 0x98, 1);                          // off
    word(b, e, 0x48, 1);
    const size_t s = object(b, 273, 0x50, "CODE.SWTCH");
    word(b, s, 0x14, 5);
    point(b, s, 0x28, b.objects[s].begin + 0x40);
    word(b, s, 0x30, 1);
    point(b, s, 0x40, at);

    const cw::MapStateTable t = cw::link_map_states({cw::map_state_part(a), cw::map_state_part(b)});
    CHECK_EQ(t.effects.size(), size_t(1));
    CHECK_EQ(t.switches.size(), size_t(1));
    if (t.effects.size() != 1 || t.switches.size() != 1) return;
    const cw::MapEffect& got = t.effects[0];
    CHECK_EQ(got.id, 12u);
    CHECK_EQ(got.code, std::string("CODE.EFFCT"));
    CHECK(got.keepsCollision);
    CHECK_EQ(got.acts.size(), size_t(2));
    if (got.acts.size() == 2) {
        CHECK(got.acts[0] == (cw::MapAct{Act::Hide, tag(7), 0}));
        CHECK(got.acts[1] == (cw::MapAct{Act::Clip, tag(8), 99}));
    }
    CHECK(got.sounds == (std::vector<std::pair<uint32_t, bool>>{{4711, false}}));
    CHECK_EQ(t.switches[0].id, 5u);
    CHECK(t.switches[0].effects == std::vector<uint32_t>{0});
}
