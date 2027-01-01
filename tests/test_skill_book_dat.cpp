/// @file
/// @brief The skill book and time line on the real archive: known skills, and how many of all
///        weapon skills the preview can show. Skips without GW2_TEST_DAT / GW2_TEST_TEMPLATE.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/anim_docs.h"
#include "castlemist/extract/body_scale.h"
#include "castlemist/extract/character_sound.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/skillfx/skill_book.h"
#include "castlemist/skillfx/skill_timeline.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

using namespace castlemist::skillfx;
namespace cm = castlemist::model;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

constexpr uint32_t kAnic = 184788;  // the game's one anic file

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

std::vector<uint8_t> pack_bytes(Gw2Dat& dat, uint32_t file_id) {
    const uint32_t base = get_by_base_id(dat, file_id);
    if (base == 0 || base > dat.mft_data_list.size()) return {};
    const auto& row = dat.mft_data_list[base - 1];
    return castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
}

const SkillBook& book() {
    static SkillBook b;
    static bool read = false;
    Gw2Dat& dat = shared_dat();
    if (read) return b;
    read = true;
    const auto t0 = std::chrono::steady_clock::now();
    b = read_skill_book(read_content_packs([&](uint32_t id) { return pack_bytes(dat, id); }));
    std::printf("  skill book: %zu skills, %zu slots, %zu creatures, %zu skins, %.1f MB, read in %.1f s\n", b.skills.size(),
                b.slots.size(), b.creatures.size(), b.skins.size(), b.bytes() / 1e6,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    return b;
}

const std::vector<cm::AnimSequence>& sequences() {
    static std::vector<cm::AnimSequence> s;
    if (s.empty()) {
        Gw2Dat& dat = shared_dat();
        s = ex::read_anim_sequences(gw2::row_bytes(dat, FIXTURE_ROW(dat, kAnic, "anic")), *castlemist::tpl::get()).sequences;
    }
    return s;
}

SkillTimeline line_of(const BookSkill& s) {
    return make_timeline(s, find_sequence(sequences(), s.sequence[s.way()], s.variant[s.way()]), {}, nullptr, {});
}

bool plays(const SkillTimeline& t, On on) { return std::ranges::any_of(t.items, [&](const SkillItem& i) { return i.on == on; }); }

}  // namespace

CM_TEST(skill_book_dat, known_skills) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    CHECK(b.skills.size() > 60000);
    // Fireball: an Elementalist's staff in fire, slot 1. It flies.
    const BookSkill* fireball = b.find(5491);
    CHECK(fireball != nullptr);
    CHECK_EQ(fireball->range, 1200.f);
    const auto slots = b.slots_of(5491);
    CHECK(!slots.empty());
    CHECK_EQ(int(slots[0]->weapon), 12);
    CHECK_EQ(int(slots[0]->profession), 6);
    CHECK_EQ(int(slots[0]->slot), 1);
    CHECK_EQ(int(slots[0]->element), 1);
    const SkillTimeline t = line_of(*fireball);
    CHECK_EQ(t.flights.size(), size_t(1));
    CHECK(plays(t, On::Projectile));
    CHECK(t.flights[0].begin > 0.1);
    // A Guardian's greatsword chain, from any of its hits.
    CHECK(b.chain_of(9139) == (std::vector<uint32_t>{9137, 9138, 9139}));
    CHECK(b.chain_of(9137) == (std::vector<uint32_t>{9137, 9138, 9139}));
    CHECK_EQ(int(b.slots_of(9138).at(0)->profession), 1);
}

// Well known skills of all nine professions: one effect of each as the files have it, and where and when it plays.
CM_TEST(skill_book_dat, effects_of_known_skills) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    struct Known {
        uint32_t skill, moment, place, model;
        const char *clip, *point;
        float scale, speed;
        On on;
        int hand;   ///< -1 the body
    };
    using enum On;
    const Known known[] = {
        // Guardian: Whirling Wrath, Binding Blade, Symbol of Resolution, Zealot's Defense
        {9081, 0x8000, 0x1, 57192, "warmupc", "rgriphand", 2, 1, Caster, 0},
        {9081, 0x80000, 0x80, 57469, "warmupcc", "righthand", 1, 1, Caster, -1},
        {9081, 0x2000, 0x1, 57330, "projectiles", "projectile", 1, 1, Projectile, -1},
        {9081, 0x400, 0x2, 339280, "hitt", "fxtip", 1, 1, Caster, 0},
        {9147, 0x100, 0x4, 57323, "impacts", "aura", 1, 1, Target, -1},
        {9146, 0x20, 0x1, 52747, "castc", "root", 1, 1, Caster, 0},
        {9107, 0x2000, 0x1, 57237, "projectiles", "projectile", 1, 1, Projectile, -1},
        // Warrior: Hundred Blades, Arcing Slice, Earthshaker
        {14554, 0x100, 0x8, 218548, "hitt", "aura", 1, 1, Target, -1},
        {14375, 0x80000, 0x1, 52738, "warmupc", "skillfx", 1, 1, Caster, -1},
        {14512, 0x8, 0x80, 54711, "impacts", "root", 1, 1.5f, Caster, -1},
        // Engineer: Grenade, Flame Turret
        {5882, 0x2000, 0x1, 56455, "projectiles", "projectile", 1, 1, Projectile, -1},
        {5987, 0x2000, 0x1, 59029, "projectiles", "projectile", 1, 1, Projectile, -1},
        // Ranger: Barrage, Rapid Fire, Maul
        {12469, 0x20, 0x1, 58845, "castw", "fxtip", 1, 1, Caster, 0},
        {12509, 0x4000, 0x1, 52685, "hitt", "aura", 1, 1, Ground, -1},
        {12509, 0x100, 0x8, 52823, "hitt", "aura", 2, 1, Target, -1},
        {12525, 0x80000, 0x1, 59040, "warmupc", "root", 1.5f, 1, Caster, -1},
        // Thief: Heartseeker, Backstab, Shadow Shot
        {13097, 0x100000, 0x1, 59188, "warmupw", "fxtip", 1, 1, Caster, 0},
        {13005, 0x8000, 0x1, 59183, "warmupc", "fxtip", 1, 1, Caster, 0},
        {13040, 0x80, 0x1, 43960, "castw", "fxtip", 1, 1, Caster, 1},
        // Elementalist: Fireball, Meteor Shower, Eruption, Lava Font, Arcane Wave
        {5491, 0x2000, 0x1, 1423594, "projectiles", "projectile", 1, 1, Projectile, -1},
        {5501, 0x80000, 0x1, 55556, "warmupcc", "lefthand", 1, 1, Caster, -1},
        {5528, 0x80000, 0x1, 55708, "warmupcw", "lefthand", 0.6f, 1, Caster, -1},
        {5548, 0x2000, 0x1, 55142, "projectiles", "projectile", 0.5f, 1, Projectile, -1},
        {5638, 0x8, 0x80, 56064, "impacts", "root", 1, 1.5f, Caster, -1},
        // Mesmer: Null Field, Blurred Frenzy
        {10203, 0x8, 0x1, 57883, "warmupw", "lefthand", 1, 1, Caster, -1},
        {10334, 0x100, 0x4, 58055, "hitt", "aura", 1, 1, Target, -1},
        // Necromancer: Grasping Dead, Deathly Swarm
        {10532, 0x100, 0x4, 54853, "hitt", "root", 2, 1, Target, -1},
        {10705, 0x8, 0x10, 58178, "warmupw", "lefthand", 1, 1, Caster, -1},
        // Revenant: Coalescence of Ruin, Drop the Hammer, Phase Traversal
        {28253, 0x100, 0x8, 959402, "hitt", "", 1, 1, Target, -1},
        {28110, 0x8000, 0x1, 959411, "warmupc", "", 1, 1, Caster, 0},
        {28231, 0x80000, 0x1, 959573, "on", "aura", 1, 1, Caster, -1},
    };
    for (const Known& k : known) {
        const BookSkill* s = b.find(k.skill);
        CHECK(s != nullptr);
        const SkillTimeline t = line_of(*s);
        const uint64_t point = *k.point ? cm::tokenizeBoneName(k.point) : 0;
        const auto part = std::ranges::find_if(t.parts, [&](const SkillPart& p) {
            return p.moment == k.moment && p.model == k.model && p.clip == cm::tokenizeBoneName(k.clip) && p.bone == point;
        });
        if (part == t.parts.end()) std::printf("  skill %u has no model %u at 0x%x\n", k.skill, k.model, k.moment);
        CHECK(part != t.parts.end());
        CHECK_EQ(part->place, k.place);
        CHECK_NEAR(part->scale, k.scale, 1e-4f);
        CHECK_NEAR(part->speed, k.speed, 1e-4f);
        CHECK_EQ(weapon_of(part->moment), k.hand);
        const auto item = std::ranges::find(t.items, int(part - t.parts.begin()), &SkillItem::part);
        if (item == t.items.end() || item->on != k.on) std::printf("  skill %u, model %u does not play there\n", k.skill, k.model);
        CHECK(item != t.items.end());
        CHECK(item->on == k.on);
        // Its moment: with the cast, or not before the skill fires.
        if (k.moment & (moment::kCast | moment::kCastWeapon)) CHECK(item->begin == 0.0 && item->stopped);
        else CHECK(item->begin > 0.0);
        if (k.on == Target && !t.flights.empty()) CHECK_NEAR(item->begin, t.flights[0].end, 1e-6);
        // Its place: only an edge is fixed, the rest goes along.
        const ItemSpot spot = item_spot(t, *item, item->begin);
        if (k.on == Caster || k.on == Target) {
            const bool edge = k.hand < 0 && (k.place & place::kEdges);
            CHECK_EQ(spot.on_bone, !edge);
            CHECK_EQ(spot.half_up, edge);
        }
    }
}

// The parts without a plain model, on known skills of all nine professions: beams, streaks, glows, shakes, a picture.
CM_TEST(skill_book_dat, beams_streaks_and_glows_of_known_skills) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const auto find = [&](uint32_t skill, uint32_t moments, uint32_t kind) -> const SkillPart* {
        const BookSkill* s = b.find(skill);
        if (!s) return nullptr;
        const auto at = std::ranges::find_if(s->parts, [&](const SkillPart& p) { return p.kind == kind && p.moment == moments; });
        if (at == s->parts.end()) std::printf("  skill %u has no effect of kind %u at 0x%x\n", skill, kind, moments);
        return at == s->parts.end() ? nullptr : &*at;
    };
    const auto token = [](const char* name) { return *name ? cm::tokenizeBoneName(name) : 0; };
    struct Beam {
        uint32_t skill, moment, model;
        int to;
        const char *start, *system, *node, *point;
        size_t ties;
    };
    for (const Beam& k : {
             Beam{9149, 0x80000, 57301, 2, "wristr", "system01", "fluxat", "aura", 2},           // Guardian: Wrath
             {9193, 0x80000, 56940, 0, "rgriphand", "system01", "targetnode", "aura", 1},        // Wrathful Grasp: at its own model
             {31710, 0x100000, 1111900, 2, "fxtip", "system", "fluxbg02", "aura", 3},            // Ranger: Solar Beam
             {44087, 0x100000, 619439, 2, "fxtip", "system", "fluxbg02", "aura", 1},             // Thief: Malicious Death's Judgment
             {5526, 0x80000, 55300, 2, "righthand", "coresys", "cstepa02", "aura", 4},           // Elementalist: Arc Lightning
             {10219, 0x100000, 57107, 2, "rgriphand", "system01", "nodeatarget", "aura", 2},     // Mesmer: Spatial Surge
             {10219, 0x40, 57107, 1, "rgriphand", "system02", "rhandtarget", "fxwristr", 2},     // from the staff to the own hands
             {27505, 0x100000, 959637, 2, "rgriphand", "mainsystem", "linesstart", "aura", 3}, // Revenant: Banish Enchantment
         }) {
        const SkillPart* p = find(k.skill, k.moment, 4);
        CHECK(p != nullptr);
        CHECK_EQ(p->model, k.model);
        CHECK_EQ(int(p->to), k.to);
        CHECK_EQ(p->bone, token(k.start));
        CHECK_EQ(p->ties.size(), k.ties);
        CHECK_EQ(p->ties.at(0).system, token(k.system));
        CHECK_EQ(p->ties[0].node, token(k.node));
        CHECK_EQ(p->ties[0].point, token(k.point));
        const SkillTimeline t = line_of(*b.find(k.skill));
        CHECK(std::ranges::any_of(t.items, [&](const SkillItem& i) { return t.parts[size_t(i.part)].model == k.model; }));
    }
    // Ice Beam and Plasma Beam: over there by the model's joint `obstacle`, on the point the entry itself names.
    for (const uint32_t id : {73061u, 43576u}) {
        const SkillPart* p = find(id, 0x100000, 4);
        CHECK(p != nullptr);
        CHECK(p->to == 2 && p->to_bone == token("aura"));
    }
    struct Streak { uint32_t skill, model; };
    // Guardian Leap of Faith, Warrior Hushblade, Engineer Radiant Arc, Ranger Unleashed Wild Swing, Thief Flanking Dive,
    // Elementalist Stonestrike, Mesmer Mind Slash, Necromancer Dusk Strike.
    for (const Streak& k : {Streak{9080, 57242}, {45160, 1765613}, {40160, 1764150}, {63335, 2502864}, {13069, 53376}, {62683, 2490983}, {10170, 57979}, {29705, 904574}}) {
        const SkillPart* p = find(k.skill, moment::kStreakMain, 10);
        CHECK(p != nullptr);
        CHECK_EQ(p->model, k.model);
        const SkillTimeline t = line_of(*b.find(k.skill));
        const auto item = std::ranges::find_if(t.items, [&](const SkillItem& i) { return t.parts[size_t(i.part)].model == k.model; });
        CHECK(item != t.items.end());
        CHECK(item->stopped && item->end > item->begin && item->on == On::Caster);   // from its own mark to its own end
    }
    // The white flash of a hit: a 20th of a second.
    for (const uint32_t id : {9190u, 14353u, 5983u, 13125u, 10334u, 10694u, 27063u}) {
        const SkillPart* p = find(id, moment::kHitTarget, 5);
        CHECK(p != nullptr && p->glow != nullptr);
        CHECK(p->glow->way == GlowWay::Twice && p->last_ms == 50 && p->glow->in_ms == 0 && p->glow->out_ms == 0);
        for (const float c : p->glow->color) CHECK_EQ(c, 1.f);
    }
    struct Shake { uint32_t skill; float reach, peak, level; };
    // Guardian Whirling Wrath, Warrior Arcing Slice, Ranger Bumble, Thief Stab, Necromancer Gravedigger.
    for (const Shake& k : {Shake{9081, 180, 4, 0}, {14375, 240, 10, 5}, {75771, 240, 20, 10}, {13119, 180, 4, 0}, {30163, 180, 4, 0}}) {
        const SkillPart* p = find(k.skill, moment::kHitWeapon, 8);
        CHECK(p != nullptr && p->shake != nullptr);
        CHECK(!p->shake->push && p->shake->reach == k.reach && p->shake->peak == k.peak && p->shake->level == k.level);
        CHECK(rattle_strength(*p->shake, 0.03) > 0);   // all rise in 50 ms
        CHECK_EQ(rattle_strength(*p->shake, 3), 0.f);
    }
    const SkillPart* push = find(14353, moment::kHitWeapon, 9);   // Eviscerate
    CHECK(push != nullptr && push->shake != nullptr);
    CHECK(push->shake->push && push->shake->speed == 1500.f && push->shake->weaker);
    CHECK(push_length(*push->shake) < 1);
    const SkillPart* picture = find(41575, 0x8, 2);               // Tail Swipe
    CHECK(picture != nullptr);
    CHECK(picture->picture != 0 && picture->size[0] == 60.f && picture->last_ms == 5000);
}

// The aiming circle: its radius and its reach, as the game's own description gives them.
CM_TEST(skill_book_dat, circles_of_known_skills) {
    const SkillBook& b = book();
    struct Ring { uint32_t skill; float radius, range; };
    // Meteor Shower, Lava Font, Eruption, Null Field, Barrage, Well of Suffering, Earthshaker.
    for (const Ring& r : {Ring{5501, 360, 1200}, {5548, 180, 1200}, {5528, 300, 1200}, {10203, 240, 900}, {12469, 360, 1500}, {10546, 240, 900}, {14512, 240, 600}}) {
        const BookSkill* s = b.find(r.skill);
        CHECK(s != nullptr);
        CHECK(s->has_ring());
        CHECK_EQ(s->radius, r.radius);
        CHECK_EQ(s->range, r.range);
    }
    CHECK(!b.find(9081)->has_ring());
}

// Areas with another look for enemies: a symbol, a mark on the ground, a field.
CM_TEST(skill_book_dat, friends_and_foes_see_other_effects) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    for (const uint32_t id : {9146u, 5528u, 10203u, 12469u}) {
        const BookSkill* s = b.find(id);
        CHECK(s != nullptr);
        const auto models = [&](bool foe) {
            TimelineOptions o;
            o.foe = foe;
            const SkillTimeline t = make_timeline(*s, find_sequence(sequences(), s->sequence[s->way()], s->variant[s->way()]), {}, nullptr, o);
            CHECK(t.two_sides);
            std::set<std::pair<uint32_t, uint64_t>> out;
            for (const SkillPart& p : t.parts) out.emplace(p.model, p.clip);
            return out;
        };
        CHECK(models(false) != models(true));
    }
}

// The bodies' own size for their effects, from their rig files.
CM_TEST(skill_book_dat, effects_grow_with_the_body) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    for (const ex::CharacterBody& b : ex::character_bodies()) {
        const std::string race = b.race;
        const float want = race == "norn" ? 1.5f : race == "charr" ? 1.33f : race == "asura" ? 0.75f : 1.f;
        CHECK_NEAR(ex::body_scale(dat, b.model), want, 0.005f);
    }
}

// The count the help page and the notes give, over the skills of the weapons.
CM_TEST(skill_book_dat, how_many_weapon_skills_show) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    std::set<uint32_t> ids;
    for (const BookSlot& s : b.slots)
        if (s.profession)
            for (const uint32_t id : b.chain_of(s.skill)) ids.insert(id);
    size_t shown[3] = {}, animated = 0, found = 0;
    for (const uint32_t id : ids) {
        const BookSkill& s = *b.find(id);
        const SkillTimeline t = line_of(s);
        ++shown[int(how_much_shown(t))];
        animated += s.sequence[s.way()] != 0;
        found += find_sequence(sequences(), s.sequence[s.way()], s.variant[s.way()]) != nullptr;
        CHECK(t.total >= 0 && t.total < 60);
        for (const SkillItem& i : t.items) CHECK(i.end >= i.begin);
    }
    std::printf("  %zu weapon skills: %zu fully, %zu partly, %zu nothing; %zu name an animation, %zu have it\n", ids.size(),
                shown[2], shown[1], shown[0], animated, found);
    CHECK(ids.size() > 600);
    CHECK(found + 2 > animated);   // one names a clip the table of clips does not have
    CHECK(shown[2] + shown[1] > ids.size() * 9 / 10);
}

// The same over every skill a player's profession has: weapons, heals, utilities, elites, kits, forms. Boons and the
// like are not counted, nor what has no name in the files.
CM_TEST(skill_book_dat, how_many_player_skills_show) {
    const SkillBook& b = book();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat& dat = shared_dat();
    namespace cmap = castlemist::cmap;
    std::vector<MftData> entries;
    std::vector<uint32_t> files;
    for (uint32_t file = 1282830; file <= 1282861; ++file)
        if (const uint32_t base = get_by_base_id(dat, file); base && base <= dat.mft_data_list.size()) {
            entries.push_back(dat.mft_data_list[base - 1]);
            files.push_back(file);
        }
    cmap::clear();
    const cmap::TextSource texts = cmap::text_source_of(dat);
    cmap::build(dat.file_info.file_path, entries, files, nullptr, &texts);
    size_t shown[3] = {}, all = 0, moves = 0;
    std::map<SkillNote, size_t> notes, why[2];
    size_t right[4] = {};   ///< the effects, by PartShown
    std::vector<uint32_t> nothing;
    cmap::professions()->each([&](uint32_t type, uint32_t id, uint16_t) {
        const BookSkill* s = type == 64 ? b.find(id) : nullptr;
        if (!s || s->buff || cmap::text_names()->name(64, id).empty()) return;
        const SkillTimeline t = line_of(*s);
        const Shown how = how_much_shown(t);
        ++all, ++shown[int(how)];
        if (how == Shown::Nothing) nothing.push_back(id);
        for (const SkillNote n : t.notes) ++notes[n];
        for (const SkillPart& p : t.parts) {
            const PartVerdict v = judge_part(t, p);
            ++right[int(v.how)];
            if (v.how == PartShown::Partly || v.how == PartShown::Not) ++why[v.how == PartShown::Not][v.why];
        }
        moves += s->sequence[s->way()] != 0;
    });
    cmap::clear();
    std::printf("  %zu player skills: %zu fully, %zu partly, %zu nothing; %zu with an animation\n", all, shown[2], shown[1], shown[0], moves);
    for (const auto& [n, count] : notes) std::printf("    %5zu  %s\n", count, skill_note_text(n));
    std::printf("  their effects: %zu right, %zu partly, %zu not shown; %zu belong to a critical hit or a boon\n", right[0], right[1], right[2], right[3]);
    for (const bool no : {false, true})
        for (const auto& [n, count] : why[no]) std::printf("    %5zu  %s: %s\n", count, no ? "not" : "partly", skill_note_text(n));
    for (size_t i = 0; i < std::min<size_t>(nothing.size(), 12); ++i) std::printf(" %u", nothing[i]);
    std::printf("\n");
    CHECK(all > 1500);
    CHECK(shown[2] + shown[1] > all * 8 / 10);
    CHECK(right[0] > (right[0] + right[1] + right[2]) / 2);
}
