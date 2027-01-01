/// @file
/// @brief The stories out of the content packs (castlemist/format/stories.h).
///
/// The offsets were found in the archive of 2026-12-29 and checked against the web API's seasons,
/// stories and quests (docs/research/gw2-stories.md).

#include "castlemist/format/stories.h"

#include "castlemist/format/content_names.h"
#include "castlemist/format/content_schema.h"
#include "content_pack_view.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <tuple>
#include <unordered_set>

namespace castlemist::story {
namespace {

namespace cs = castlemist::cschema;
using cs::kNoRef;
using cs::Ref;

enum Type : uint32_t { kCutscene = 7, kInstanceEntry = 34, kScene = 41, kLetter = 43, kMap = 45, kProgress = 53, kQuest = 57, kArea = 63,
                       kCreature = 67, kStory = 68, kLine = 141, kPlayerSlot = 175, kSpeakerSlot = 176, kStep = 341, kGoal = 343, kSeason = 389,
                       kAct = 485 };
constexpr uint32_t kActBytes = 20, kStepBytes = 112, kGoalBytes = 96, kInstance = 4;

// What one pack has. Its pointers are followed once every pack is read.

/// So many objects, one behind the other.
struct Run {
    Ref first = kNoRef;
    uint32_t count = 0;
    Ref at(uint32_t i, uint32_t stride) const { return first + uint64_t{i} * stride; }
};
struct FoundSeason {
    Season s;
    Ref at = kNoRef;
};
struct FoundStory {
    Story s;
    Ref at = kNoRef, season = kNoRef, first = kNoRef;
    Run acts;
};
struct FoundQuest {
    Quest q;
    Ref at = kNoRef, story = kNoRef, act = kNoRef, needs = kNoRef, gives = kNoRef;
    Run steps;
    std::vector<Ref> next;
    uint32_t folder = kNone;
};
struct FoundStep {
    Step s;
    Ref map = kNoRef;
    std::vector<Ref> entries;
    Run goals;
};
struct FoundGoal {
    Goal g;
    Ref area = kNoRef;
};
struct FoundMap {
    Map m;
    Ref at = kNoRef;
};
struct FoundLetter {
    Letter l;
    Ref quest = kNoRef;
};
struct FoundScene {
    Scene s;
    std::vector<Ref> creatures;   ///< by place in its cast
    uint32_t folder = kNone;
};
struct FoundCutscene {
    Cutscene c;
    uint32_t folder = kNone;
};
struct FoundSpoken {
    Ref line = kNoRef, who = kNoRef;
    uint32_t folder = kNone;
};
struct FoundCreature {
    uint32_t id = 0, name_text = 0;
};
struct FoundSpeaker {
    uint32_t name_text = 0;
    bool player = false;
};
struct Part {
    std::vector<FoundSeason> seasons;
    std::vector<FoundStory> stories;
    std::vector<FoundQuest> quests;
    std::vector<std::pair<Ref, uint32_t>> acts, areas, progress, lines;   ///< to a text or a number
    std::vector<std::pair<Ref, FoundStep>> steps;
    std::vector<std::pair<Ref, FoundGoal>> goals;
    std::vector<std::pair<Ref, Ref>> entries;                             ///< of an instance, its map
    std::vector<FoundMap> maps;
    std::vector<FoundLetter> letters;
    std::vector<FoundScene> scenes;
    std::vector<FoundCutscene> cutscenes;
    std::vector<FoundSpoken> spoken;
    std::vector<std::pair<Ref, FoundCreature>> creatures;
    std::vector<std::pair<Ref, FoundSpeaker>> speakers;
};

/// The folders of the content, and the maps' links to them: those are strings, which a pack's view has not.
struct Folders {
    std::vector<cs::ContentNamespace> rows;
    std::vector<std::vector<std::pair<uint32_t, std::string>>> codes;     ///< by pack: place in it, code
};

std::string guid_text(std::span<const uint8_t> b) {
    if (b.size() < 16) return {};
    char out[37];
    std::snprintf(out, sizeof out, "%02X%02X%02X%02X-%02X%02X-%02X%02X-%02X%02X-%02X%02X%02X%02X%02X%02X", b[3], b[2], b[1], b[0], b[5], b[4], b[7], b[6],
                  b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return out;
}

std::string code_text(const cs::ContentNamespace& n) {
    std::string out;
    for (const char16_t c : n.name_code) out += c < 0x80 ? static_cast<char>(c) : '?';
    return out;
}

Run run(const cs::Pack& p, uint32_t row, uint32_t pointer, uint32_t count) {
    const Ref first = p.link(row, pointer);
    const uint32_t n = p.u32(row, count);
    return first == kNoRef || n > cs::kMaxList ? Run{} : Run{first, n};
}

FoundScene read_scene(const cs::Pack& p, uint32_t row) {
    FoundScene f;
    f.s.id = p.u32(row, 40);
    f.s.file = p.file(row, 48);
    if (const auto cast = p.list_start(row, 72))
        for (uint32_t i = 0, n = std::min(p.u32(row, 80), cs::kMaxList); i < n; ++i) {
            const uint32_t at = cast->second + 72 * i;
            Person who;
            who.slot = p.u32(cast->first, at);
            who.race = p.u32(cast->first, at + 8);
            who.sex = p.u32(cast->first, at + 12);
            who.name_text = p.u32(cast->first, at + 24);
            f.creatures.push_back(p.link(cast->first, at + 16));
            // The player's place says any race and either sex, and names nobody.
            who.player = f.creatures.back() == kNoRef && !who.name_text && who.race == kEveryRace && who.sex == 2;
            f.s.cast.push_back(who);
        }
    if (const auto lines = p.list_start(row, 56))
        for (uint32_t i = 0, n = std::min(p.u32(row, 64), cs::kMaxList); i < n; ++i) {
            const uint32_t at = lines->second + 96 * i, slot = p.u32(lines->first, at + 16), text = p.u32(lines->first, at + 20);
            const auto who = std::ranges::find(f.s.cast, slot, &Person::slot);
            if (text) f.s.lines.push_back({text, who == f.s.cast.end() ? kNone : static_cast<uint32_t>(who - f.s.cast.begin())});
        }
    return f;
}

Part read_part(const cs::Pack& p, uint32_t number) {
    Part out;
    const uint32_t pack_file = cs::CONTENT_ROOT_FILE_ID + number;
    for (uint32_t row = 0; row < p.rows().size(); ++row) {
        const Ref r = p.ref(row);
        const cs::ContentObjectId place{pack_file, p.rows()[row].offset};
        const uint32_t folder = p.rows()[row].namespace_index;
        const auto u32 = [&](uint32_t at) { return p.u32(row, at); };
        switch (p.rows()[row].type) {
        case kSeason: {
            FoundSeason f;
            f.at = r, f.s.place = place, f.s.api_id = guid_text(p.bytes(row));
            f.s.name_text = u32(44), f.s.order = u32(52), f.s.picture = p.file(row, 56);
            out.seasons.push_back(std::move(f));
            break;
        }
        case kStory: {
            FoundStory f;
            Story& s = f.s;
            s.place = place, s.id = u32(40), s.name_text = u32(44), s.about_text = u32(48), s.level = u32(52), s.race = u32(64);
            s.need_text = u32(80), s.order = u32(144), s.picture = p.file(row, 152), s.when_text = u32(192);
            s.unlocks = p.link(row, 96) != kNoRef;
            f.at = r, f.season = p.link(row, 56), f.first = p.link(row, 88), f.acts = run(p, row, 112, 120);
            out.stories.push_back(std::move(f));
            break;
        }
        case kAct: out.acts.emplace_back(r, u32(16)); break;
        case kQuest: {
            FoundQuest f;
            Quest& q = f.q;
            q.place = place, q.id = u32(40), q.name_text = u32(44), q.level = u32(80), q.picture = p.file(row, 72);
            f.at = r, f.folder = folder, f.story = p.link(row, 56), f.act = p.link(row, 64), f.needs = p.link(row, 152), f.gives = p.link(row, 160);
            f.steps = run(p, row, 168, 176);
            f.next = p.list(row, 120, 128, 24);
            out.quests.push_back(std::move(f));
            break;
        }
        case kStep: {
            FoundStep f;
            f.s.active_text = u32(64), f.s.done_text = u32(68), f.s.extra_text = u32(72);
            f.map = p.link(row, 40), f.entries = p.list(row, 24, 32, 8), f.goals = run(p, row, 80, 88);
            out.steps.emplace_back(r, std::move(f));
            break;
        }
        case kGoal: out.goals.emplace_back(r, FoundGoal{{u32(20), u32(40), u32(72), 0}, p.link(row, 56)}); break;
        case kInstanceEntry: out.entries.emplace_back(r, p.link(row, 48)); break;
        case kArea: out.areas.emplace_back(r, u32(48)); break;
        case kProgress: out.progress.emplace_back(r, u32(40)); break;
        case kMap: {
            FoundMap f;
            f.m.id = u32(40), f.m.place = place, f.m.instance = u32(44) == kInstance;
            f.m.file = p.file(row, 104), f.m.picture = p.file(row, 120), f.m.name_text = u32(360);
            f.at = r;
            out.maps.push_back(std::move(f));
            break;
        }
        case kLetter:
            if (const Ref quest = p.link(row, 72); quest != kNoRef) out.letters.push_back({{u32(40), place, u32(120), u32(116), u32(112)}, quest});
            break;
        case kScene:
            out.scenes.push_back(read_scene(p, row));
            out.scenes.back().s.place = place, out.scenes.back().folder = folder;
            break;
        case kCutscene: {
            FoundCutscene f;
            f.c.id = u32(40), f.c.place = place, f.c.file = p.file(row, 48), f.c.lines = p.words(row, 64, 72);
            f.folder = folder;
            std::erase(f.c.lines, 0u);
            out.cutscenes.push_back(std::move(f));
            break;
        }
        case kCreature: out.creatures.emplace_back(r, FoundCreature{u32(40), u32(404)}); break;
        case kLine: out.lines.emplace_back(r, u32(16)); break;
        case kPlayerSlot:
        case kSpeakerSlot: {
            const bool player = p.rows()[row].type == kPlayerSlot;
            out.speakers.emplace_back(r, FoundSpeaker{player ? 0 : u32(72), player});
            // A script's pairs of a line and who says it lie behind its people's own fields: the line, and
            // 24 bytes on the person. What each pointer goes to is looked at once every pack is read.
            const size_t end = p.bytes(row).size();
            for (uint32_t at = 0; at + 32 <= end; at += 8)
                if (const Ref line = p.link(row, at); line != kNoRef)
                    if (const Ref who = p.link(row, at + 24); who != kNoRef) out.spoken.push_back({line, who, folder});
            break;
        }
        default: break;
        }
    }
    return out;
}

/// "Season 03" and "Episode 02" out of a folder's path: 302; 0 when it has not both.
uint32_t episode_in(std::string_view path) {
    if (path.find("Living World.") == std::string_view::npos) return 0;
    const auto number = [&](std::string_view word) {
        const size_t at = path.find(word);
        uint32_t n = 0;
        if (at == std::string_view::npos) return n;
        for (size_t i = at + word.size(); i < path.size() && path[i] >= '0' && path[i] <= '9' && n < 100; ++i) n = n * 10 + static_cast<uint32_t>(path[i] - '0');
        return n;
    };
    const uint32_t season = number(".Season "), episode = number(".Episode ");
    return season && episode ? season * 100 + episode : 0;
}

/// Makes the lists of what every pack has.
class Joiner {
public:
    Joiner(std::vector<Part>& parts, const Folders& folders) : parts_(parts), folders_(folders) {
        for (const Part& p : parts_) {
            for (const auto& [at, x] : p.steps) steps_.emplace(at, &x);
            for (const auto& [at, x] : p.goals) goals_.emplace(at, &x);
            creatures_.insert(p.creatures.begin(), p.creatures.end());
            speakers_.insert(p.speakers.begin(), p.speakers.end());
            entries_.insert(p.entries.begin(), p.entries.end());
            acts_.insert(p.acts.begin(), p.acts.end());
            areas_.insert(p.areas.begin(), p.areas.end());
            progress_.insert(p.progress.begin(), p.progress.end());
            lines_.insert(p.lines.begin(), p.lines.end());
        }
    }

    Stories join() {
        add_seasons_and_stories();
        add_maps();
        add_quests();
        for (uint32_t s = 0; s < out_.stories.size(); ++s) put_in_order(s);
        add_choices();
        add_what_lies_in_maps();
        add_episode_cutscenes();
        return std::move(out_);
    }

private:
    using Places = std::unordered_map<Ref, uint32_t>;
    std::vector<Part>& parts_;
    const Folders& folders_;
    std::unordered_map<Ref, const FoundStep*> steps_;
    std::unordered_map<Ref, const FoundGoal*> goals_;
    std::unordered_map<Ref, FoundCreature> creatures_;
    std::unordered_map<Ref, FoundSpeaker> speakers_;
    std::unordered_map<Ref, Ref> entries_;
    Places acts_, areas_, progress_, lines_;                 // to a text or a number
    Places story_at_, quest_at_, map_at_;                    // to a place in the lists
    std::unordered_map<Ref, std::pair<uint32_t, uint32_t>> act_at_;   // to a story and its act
    std::unordered_map<uint32_t, uint32_t> map_of_folder_;
    std::vector<Ref> first_quest_;                           // by story
    std::vector<uint32_t> needs_, gives_, quest_folder_;     // by quest
    Stories out_;

    static uint32_t place(const Places& by, Ref r) {
        const auto it = r == kNoRef ? by.end() : by.find(r);
        return it == by.end() ? kNone : it->second;
    }
    static uint32_t value(const Places& by, Ref r) {
        const uint32_t v = place(by, r);
        return v == kNone ? 0 : v;
    }
    template <class Found>
    std::vector<Found*> all(std::vector<Found> Part::*list) {
        std::vector<Found*> out;
        for (Part& p : parts_)
            for (Found& f : p.*list) out.push_back(&f);
        return out;
    }

    void add_seasons_and_stories() {
        auto seasons = all(&Part::seasons);
        std::ranges::sort(seasons, {}, [](const FoundSeason* f) { return std::pair{f->s.order, f->at}; });
        Places season_at;
        for (FoundSeason* f : seasons) {
            season_at.emplace(f->at, static_cast<uint32_t>(out_.seasons.size()));
            out_.seasons.push_back(std::move(f->s));
        }
        auto found = all(&Part::stories);
        for (FoundStory* f : found) f->s.season = place(season_at, f->season);
        std::ranges::sort(found, {}, [](const FoundStory* f) {
            const bool loose = f->s.season == kNone;
            return std::tuple{f->s.season, loose ? 0 : f->s.order, loose ? 0 : f->s.race, f->s.id};
        });
        for (FoundStory* f : found) {
            const auto at = static_cast<uint32_t>(out_.stories.size());
            for (uint32_t i = 0; i < f->acts.count; ++i) {
                const Ref act = f->acts.at(i, kActBytes);
                act_at_.emplace(act, std::pair{at, i});
                f->s.acts.push_back({value(acts_, act), {}});
            }
            if (f->s.season != kNone) out_.seasons[f->s.season].stories.push_back(at);
            story_at_.emplace(f->at, at);
            first_quest_.push_back(f->first);
            out_.stories.push_back(std::move(f->s));
        }
    }

    /// Only those that a quest's step uses.
    void add_maps() {
        std::unordered_set<Ref> used;
        for (const FoundQuest* q : all(&Part::quests))
            for (uint32_t i = 0; i < q->steps.count; ++i)
                if (const auto s = steps_.find(q->steps.at(i, kStepBytes)); s != steps_.end()) {
                    used.insert(s->second->map);
                    for (const Ref e : s->second->entries)
                        if (const auto map = entries_.find(e); map != entries_.end()) used.insert(map->second);
                }
        auto found = all(&Part::maps);
        std::erase_if(found, [&](const FoundMap* f) { return !used.contains(f->at); });
        std::ranges::sort(found, {}, [](const FoundMap* f) { return f->m.id; });
        // A map names its folder by the code alone; a code that two folders have names neither.
        std::unordered_map<std::string, uint32_t> row_of;
        for (uint32_t i = 0; i < folders_.rows.size(); ++i)
            if (const auto [it, fresh] = row_of.try_emplace(code_text(folders_.rows[i]), i); !fresh) it->second = kNone;
        for (FoundMap* f : found) {
            const auto at = static_cast<uint32_t>(out_.maps.size());
            map_at_.emplace(f->at, at);
            constexpr uint32_t kWorldFolder = 216;
            const size_t pack = f->at >> 32;
            if (f->m.instance && pack < folders_.codes.size()) {
                const auto& codes = folders_.codes[pack];
                const uint32_t field = static_cast<uint32_t>(f->at) + kWorldFolder;
                const auto code = std::ranges::lower_bound(codes, field, {}, [](const auto& c) { return c.first; });
                if (code != codes.end() && code->first == field)
                    if (const auto row = row_of.find(code->second); row != row_of.end() && row->second != kNone) map_of_folder_.emplace(row->second, at);
            }
            out_.maps.push_back(std::move(f->m));
        }
    }

    void add_quests() {
        auto found = all(&Part::quests);
        std::ranges::sort(found, {}, [](const FoundQuest* f) { return f->q.id; });
        for (uint32_t i = 0; i < found.size(); ++i) quest_at_.emplace(found[i]->at, i);
        for (FoundQuest* f : found) {
            const auto at = static_cast<uint32_t>(out_.quests.size());
            Quest& q = f->q;
            q.story = place(story_at_, f->story);
            if (const auto act = act_at_.find(f->act); act != act_at_.end() && act->second.first == q.story) q.act = act->second.second;
            for (const Ref r : f->next)
                if (const uint32_t to = place(quest_at_, r); to != kNone && std::ranges::find(q.next, to) == q.next.end()) q.next.push_back(to);
            needs_.push_back(value(progress_, f->needs)), gives_.push_back(value(progress_, f->gives));
            quest_folder_.push_back(f->folder);
            for (uint32_t i = 0; i < f->steps.count; ++i)
                if (const auto s = steps_.find(f->steps.at(i, kStepBytes)); s != steps_.end()) q.steps.push_back(step(*s->second));
            const auto own = [&](uint32_t map) {
                if (map == kNone || !out_.maps[map].instance || std::ranges::find(q.own_maps, map) != q.own_maps.end()) return;
                q.own_maps.push_back(map);
                out_.maps[map].quests.push_back(at);
            };
            for (const Step& s : q.steps) {
                for (const uint32_t map : s.inside) own(map);
                own(s.map);
            }
            out_.quests.push_back(std::move(q));
        }
        for (uint32_t i = 0; i < out_.quests.size(); ++i)
            for (const uint32_t to : out_.quests[i].next) out_.quests[to].before.push_back(i);
        for (FoundLetter* f : all(&Part::letters))
            if (const uint32_t at = place(quest_at_, f->quest); at != kNone) out_.quests[at].letters.push_back(f->l);
        for (Quest& q : out_.quests) std::ranges::sort(q.letters, {}, &Letter::id);
    }

    Step step(const FoundStep& f) const {
        Step s = f.s;
        s.map = place(map_at_, f.map);
        for (const Ref e : f.entries)
            if (const auto map = entries_.find(e); map != entries_.end())
                if (const uint32_t at = place(map_at_, map->second); at != kNone && std::ranges::find(s.inside, at) == s.inside.end()) s.inside.push_back(at);
        for (uint32_t i = 0; i < f.goals.count; ++i)
            if (const auto g = goals_.find(f.goals.at(i, kGoalBytes)); g != goals_.end()) {
                s.goals.push_back(g->second->g);
                s.goals.back().area_text = value(areas_, g->second->area);
            }
        std::ranges::stable_sort(s.goals, {}, &Goal::number);
        return s;
    }

    /// A story's quests as one plays them: each stands as far on as the longest way there from the first.
    void put_in_order(uint32_t self) {
        std::vector<uint32_t> members, done;
        for (uint32_t i = 0; i < out_.quests.size(); ++i)
            if (out_.quests[i].story == self) members.push_back(i);
        const auto mine = [&](uint32_t i) { return i != kNone && out_.quests[i].story == self; };
        // Depth first, so each one is done after all it leads to; a way back to one under way is let go of.
        std::unordered_map<uint32_t, int> seen;   // 1 under way, 2 done
        std::unordered_map<uint32_t, std::vector<uint32_t>> ways;
        std::vector<std::pair<uint32_t, size_t>> path;
        if (const uint32_t first = place(quest_at_, first_quest_[self]); mine(first)) {
            path.emplace_back(first, 0), seen[first] = 1;
            out_.quests[first].stage = 1;
        }
        while (!path.empty()) {
            auto& [at, i] = path.back();
            if (i == out_.quests[at].next.size()) {
                seen[at] = 2;
                done.push_back(at);
                path.pop_back();
                continue;
            }
            const uint32_t to = out_.quests[at].next[i++];
            if (!mine(to) || seen[to] == 1) continue;
            ways[at].push_back(to);
            if (!seen[to]) seen[to] = 1, path.emplace_back(to, 0);
        }
        for (size_t i = done.size(); i-- > 0;)
            for (const uint32_t to : ways[done[i]]) out_.quests[to].stage = std::max(out_.quests[to].stage, out_.quests[done[i]].stage + 1);
        std::ranges::sort(members, {}, [&](uint32_t i) {
            const Quest& q = out_.quests[i];
            return std::tuple{q.stage == 0, q.act + 1, q.stage, q.id};   // one in no act comes first
        });
        Story& s = out_.stories[self];
        s.quests = std::move(members);
        s.in_chain = static_cast<uint32_t>(done.size());
        for (const uint32_t i : s.quests)
            if (const uint32_t act = out_.quests[i].act; act != kNone) s.acts[act].quests.push_back(i);
    }

    void add_choices() {
        // The numbers of the progress that a choice gives, each checked on the quests that give or need it.
        static constexpr std::pair<uint32_t, Choice> kGiven[] = {{671, Choice::Vigil}, {673, Choice::Whispers}, {674, Choice::Priory}, {675, Choice::Grawl},
                                                                 {676, Choice::Hylek}, {677, Choice::Ogre}, {678, Choice::Quaggan}, {679, Choice::Skritt}};
        for (uint32_t i = 0; i < out_.quests.size(); ++i) {
            for (const auto& [number, choice] : kGiven)
                if (needs_[i] == number || gives_[i] == number) out_.quests[i].choice = choice;
            if (!needs_[i]) continue;
            for (uint32_t k = 0; k < out_.quests.size(); ++k)
                if (gives_[k] == needs_[i]) out_.quests[i].unlocked_by.push_back(k);
        }
        // What only quests of one choice lead to is of that choice too.
        for (const Story& s : out_.stories) {
            std::vector<uint32_t> by_stage = s.quests;
            std::ranges::stable_sort(by_stage, {}, [&](uint32_t i) { return out_.quests[i].stage; });
            for (const uint32_t i : by_stage) {
                Quest& q = out_.quests[i];
                if (q.choice != Choice::None || !q.stage) continue;
                Choice c = Choice::None;
                bool one = true;
                for (const uint32_t b : q.before) {
                    const Quest& from = out_.quests[b];
                    if (!from.stage || from.stage >= q.stage) continue;   // a way back
                    one = one && from.choice != Choice::None && (c == Choice::None || c == from.choice);
                    c = from.choice;
                }
                if (one) q.choice = c;
            }
        }
    }

    /// The map whose folder a folder is in; kNone.
    uint32_t map_at_folder(uint32_t folder) const {
        for (size_t steps = 0; folder < folders_.rows.size() && steps < 64; ++steps) {
            if (const auto it = map_of_folder_.find(folder); it != map_of_folder_.end()) return it->second;
            folder = folders_.rows[folder].parent_index.value_or(kNone);
        }
        return kNone;
    }

    void add_what_lies_in_maps() {
        for (FoundScene* f : all(&Part::scenes)) {
            for (size_t i = 0; i < f->s.cast.size(); ++i)
                if (const auto c = creatures_.find(f->creatures[i]); f->creatures[i] != kNoRef && c != creatures_.end()) {
                    f->s.cast[i].creature = c->second.id;
                    f->s.cast[i].creature_text = c->second.name_text;
                }
            if (const uint32_t map = map_at_folder(f->folder); map != kNone) out_.maps[map].scenes.push_back(static_cast<uint32_t>(out_.scenes.size()));
            out_.scenes.push_back(std::move(f->s));
        }
        for (FoundCutscene* f : all(&Part::cutscenes)) {
            if (const uint32_t map = map_at_folder(f->folder); map != kNone) out_.maps[map].cutscenes.push_back(static_cast<uint32_t>(out_.cutscenes.size()));
            out_.cutscenes.push_back(f->c);
        }
        std::vector<std::unordered_set<uint32_t>> seen(out_.maps.size());
        std::unordered_map<uint32_t, uint32_t> of_folder;   // many lines share a folder
        for (const FoundSpoken* f : all(&Part::spoken)) {
            const auto [map, fresh] = of_folder.emplace(f->folder, kNone);
            if (fresh) map->second = map_at_folder(f->folder);
            if (map->second == kNone) continue;
            const uint32_t text = value(lines_, f->line);
            const auto who = speakers_.find(f->who);
            if (!text || who == speakers_.end() || !seen[map->second].insert(text).second) continue;
            out_.maps[map->second].spoken.push_back({text, who->second.name_text, who->second.player});
        }
        for (Map& m : out_.maps) {
            std::ranges::stable_sort(m.scenes, {}, [&](uint32_t i) { return out_.scenes[i].id; });
            std::ranges::stable_sort(m.cutscenes, {}, [&](uint32_t i) { return out_.cutscenes[i].id; });
            std::ranges::sort(m.spoken, {}, &Spoken::text);
        }
    }

    void add_episode_cutscenes() {
        out_.episode_cutscenes.resize(out_.stories.size());
        const auto names = cs::known_namespace_names_by_code(folders_.rows);
        std::unordered_map<uint32_t, uint32_t> kept;
        const auto episode = [&](uint32_t folder) {
            const auto [it, fresh] = kept.emplace(folder, 0u);
            // A folder without a name is in the episode of the one above it.
            for (uint32_t f = folder, steps = 0; fresh && f < folders_.rows.size() && steps < 64; ++steps) {
                if (const auto name = names.find(code_text(folders_.rows[f])); name != names.end()) {
                    it->second = episode_in(name->second);
                    break;
                }
                f = folders_.rows[f].parent_index.value_or(kNone);
            }
            return it->second;
        };
        std::map<uint32_t, std::vector<uint32_t>> stories;
        for (uint32_t i = 0; i < out_.stories.size(); ++i) {
            const Story& s = out_.stories[i];
            if (s.season == kNone || s.quests.empty()) continue;
            const uint32_t e = episode(quest_folder_[s.quests.front()]);
            if (e && std::ranges::all_of(s.quests, [&](uint32_t q) { return episode(quest_folder_[q]) == e; })) stories[e].push_back(i);
        }
        std::vector<bool> placed(out_.cutscenes.size());
        for (const Map& m : out_.maps)
            for (const uint32_t c : m.cutscenes) placed[c] = true;
        uint32_t at = 0;
        for (const FoundCutscene* f : all(&Part::cutscenes)) {
            const uint32_t c = at++;
            if (placed[c]) continue;
            if (const auto of = stories.find(episode(f->folder)); of != stories.end())
                for (const uint32_t s : of->second) out_.episode_cutscenes[s].push_back(c);
        }
        for (auto& list : out_.episode_cutscenes) std::ranges::stable_sort(list, {}, [&](uint32_t i) { return out_.cutscenes[i].id; });
    }
};

} // namespace

const char* race_name(uint32_t race) {
    static constexpr const char* k[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    return race < std::size(k) ? k[race] : "";
}

const char* choice_name(Choice choice) {
    static constexpr const char* k[] = {"", "Vigil", "Order of Whispers", "Durmand Priory", "grawl", "hylek", "ogres", "quaggans", "skritt"};
    return k[static_cast<size_t>(choice)];
}

uint32_t Stories::find_quest(uint32_t id) const {
    const auto it = std::ranges::lower_bound(quests, id, {}, &Quest::id);
    return it != quests.end() && it->id == id ? static_cast<uint32_t>(it - quests.begin()) : kNone;
}

uint32_t Stories::find_story(uint32_t id) const {
    const auto it = std::ranges::find(stories, id, &Story::id);
    return it != stories.end() ? static_cast<uint32_t>(it - stories.begin()) : kNone;
}

uint32_t Stories::main_map(const Quest& q) const {
    if (!q.own_maps.empty()) return q.own_maps.front();
    for (const Step& s : q.steps)
        if (s.map != kNone) return s.map;
    return kNone;
}

uint32_t Stories::picture_of(const Quest& q) const {
    if (q.picture) return q.picture;
    for (const uint32_t m : q.own_maps)
        if (maps[m].picture) return maps[m].picture;
    for (const Step& s : q.steps)
        if (s.map != kNone && maps[s.map].picture) return maps[s.map].picture;
    return 0;
}

Stories load_stories(const cs::ReadContentPack& read_pack, const std::function<void(size_t)>& progress, const std::function<bool()>& stop) {
    Folders folders;
    std::mutex lock;
    const auto read = [&](uint32_t file) {
        std::vector<uint8_t> bytes = read_pack(file);
        if (bytes.empty() || file < cs::CONTENT_ROOT_FILE_ID) return bytes;
        auto codes = cs::read_content_folder_codes(bytes);
        std::optional<cs::ContentMetadata> meta;
        if (file == cs::CONTENT_ROOT_FILE_ID) meta = cs::parse_content_metadata(bytes);
        const size_t number = file - cs::CONTENT_ROOT_FILE_ID;
        const std::lock_guard hold(lock);
        if (folders.codes.size() <= number) folders.codes.resize(number + 1);
        folders.codes[number] = std::move(codes);
        if (meta && meta->namespaces) folders.rows = std::move(*meta->namespaces);
        return bytes;
    };
    auto got = cs::read_pack_parts<Part>(read, read_part, progress, stop);
    Stories out;
    if (got.stopped || !got.error.empty()) {
        out.stopped = got.stopped, out.error = got.error;
        return out;
    }
    out = Joiner(got.parts, folders).join();
    if (out.quests.empty()) out.error = "This archive has no stories.";
    return out;
}

// --------------------------------------------------------------- texts --

const std::string& Texts::text(uint32_t number) const {
    static const std::string none;
    const auto it = number ? by_number.find(number) : by_number.end();
    return it == by_number.end() || it->second.locked ? none : it->second.text;
}

bool Texts::locked(uint32_t number) const {
    const auto it = number ? by_number.find(number) : by_number.end();
    return it != by_number.end() && it->second.locked;
}

std::string shown_name(const QuestName& n) {
    if (!n.text.empty()) return n.text;
    return n.locked ? "Locked (text " + std::to_string(n.locked) + ")" : "No name";
}

std::string quest_name_of_map(const std::string& map) {
    if (map.empty() || map.back() == ')' || map.front() == '?') return {};
    std::string out = map.substr(0, std::min(map.find(": "), map.find("\xE2\x80\x94")));
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out == "Operation" ? map : out;   // the one name with a colon of its own
}

std::string quest_name_of_story(const std::string& story) {
    const size_t digits = story.find_first_not_of("0123456789");
    return digits && digits != std::string::npos && story.compare(digits, 2, ". ") == 0 ? story.substr(digits + 2) : story;
}

Texts read_texts(const Stories& all, const cmap::TextSource& source, const std::function<bool()>& stop) {
    Texts out;
    std::vector<uint32_t> want;
    const auto add = [&](auto... texts) { (want.push_back(texts), ...); };
    const auto add_all = [&](const std::vector<uint32_t>& texts) { want.insert(want.end(), texts.begin(), texts.end()); };
    for (const Season& s : all.seasons) add(s.name_text);
    for (const Story& s : all.stories) {
        add(s.name_text, s.about_text, s.when_text, s.need_text);
        for (const Act& a : s.acts) add(a.name_text);
    }
    for (const Quest& q : all.quests) {
        add(q.name_text);
        for (const Letter& l : q.letters) add(l.title_text, l.from_text, l.text);
        for (const Step& s : q.steps) {
            add(s.active_text, s.done_text, s.extra_text);
            for (const Goal& g : s.goals) add(g.text, g.area_text);
        }
    }
    for (const Map& m : all.maps) {
        add(m.name_text);
        for (const uint32_t i : m.scenes) {
            for (const Person& p : all.scenes[i].cast) add(p.name_text, p.creature_text);
            for (const Scene::Line& l : all.scenes[i].lines) add(l.text);
        }
        for (const uint32_t c : m.cutscenes) add_all(all.cutscenes[c].lines);
    }
    for (const auto& list : all.episode_cutscenes)
        for (const uint32_t c : list) add_all(all.cutscenes[c].lines);
    std::ranges::sort(want);   // so each text file is read once
    want.erase(std::unique(want.begin(), want.end()), want.end());
    cmap::GameTexts reader(source);
    std::unordered_set<uint32_t> letters;   // these have paragraphs
    for (const Quest& q : all.quests)
        for (const Letter& l : q.letters) letters.insert(l.text);
    for (const uint32_t t : want) {
        if (stop && stop()) return {};
        if (t) out.by_number.emplace(t, letters.contains(t) ? reader.read_lines(t) : reader.read(t));
    }

    const auto line = [](const std::string& text) { return text.substr(0, text.find('\n')); };
    out.quests.resize(all.quests.size());
    for (const Story& s : all.stories)
        if (const uint32_t q = all.only_quest(s); q != kNone && !out.text(s.name_text).empty())
            out.quests[q] = {quest_name_of_story(line(out.text(s.name_text))), QuestName::From::Story, 0};
    for (size_t i = 0; i < all.quests.size(); ++i) {
        const Quest& q = all.quests[i];
        QuestName& n = out.quests[i];
        if (const std::string& own = out.text(q.name_text); !own.empty()) n = {line(own), QuestName::From::Own, 0};
        for (const uint32_t m : q.own_maps) {
            if (!n.text.empty()) break;
            if (all.maps[m].quests.size() != 1) continue;
            if (std::string name = quest_name_of_map(out.text(all.maps[m].name_text)); !name.empty()) n = {std::move(name), QuestName::From::Map, 0};
        }
        if (out.locked(q.name_text)) n.locked = q.name_text;
    }
    // A map's name that several quests would get is a place's ("Meeting my Mentor").
    std::unordered_map<std::string, size_t> many;
    for (const QuestName& n : out.quests) ++many[n.text];
    for (QuestName& n : out.quests)
        if (n.from == QuestName::From::Map && many[n.text] > 1) n.text.clear(), n.from = QuestName::From::None;
    return out;
}

void add_known_names(const Stories& all, Texts& texts, const KnownName& known) {
    const auto add = [&](uint32_t text, Named what, uint32_t id, const std::string& api_id) {
        if (!text || !texts.text(text).empty()) return;
        if (std::string name = known(what, id, api_id); !name.empty()) texts.by_number[text] = {std::move(name), false};
    };
    for (const Season& s : all.seasons) add(s.name_text, Named::Season, 0, s.api_id);
    for (const Story& s : all.stories) add(s.name_text, Named::Story, s.id, {});
    for (size_t i = 0; i < std::min(texts.quests.size(), all.quests.size()); ++i) {
        QuestName& n = texts.quests[i];
        if (n.from != QuestName::From::None && n.from != QuestName::From::Map) continue;
        if (std::string name = known(Named::Quest, all.quests[i].id, {}); !name.empty()) n = {std::move(name), QuestName::From::Known, 0};
    }
}

} // namespace castlemist::story
