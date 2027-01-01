/// @file
/// @brief Tools > Stories behind the shell's window (castlemist/ui/shell_stories.h).

#include "castlemist/ui/shell_stories.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <set>
#include <unordered_set>
#include <utility>

namespace castlemist::ui::shell {

using story::Choice;
using story::kNone;
using story::Quest;
using story::Stories;
using story::Story;
using Tool = StoryTool;
using Go = StoryTool::Tile::Go;
using Block = StoryTool::Block;
using SideKind = StoryTool::SideRow::Kind;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kPicturesWaiting = 200;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 6;
constexpr int kPictureJob = 1;
constexpr char kDot[] = " \xC2\xB7 ";
constexpr char kReading[] = "\xE2\x80\xA6";   // for a name that is still read

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

void join(std::string& to, const std::string& more, const char* between = kDot) {
    if (!more.empty()) to += (to.empty() ? "" : between) + more;
}

/// The quests that share a place in the story with this one, itself too.
size_t ways(const Stories& a, const Quest& q) {
    if (!q.stage || q.story == kNone) return 1;
    return static_cast<size_t>(std::ranges::count_if(a.stories[q.story].quests, [&](uint32_t i) { return a.quests[i].stage == q.stage; }));
}

} // namespace

// ---------------------------------------------------------------- pure --

std::string quest_players(const Stories& all, const Quest& q) {
    const std::string race = q.story == kNone ? "" : lower_text(story::race_name(all.stories[q.story].race));
    const std::string players = race.empty() ? "players" : race + " players";
    if (q.choice == Choice::None) return race.empty() ? "" : players;
    if (!story::is_order(q.choice)) return players + " who help the " + story::choice_name(q.choice);
    return players + " of the " + story::choice_name(q.choice);
}

std::shared_ptr<const NamedStories> name_stories(std::shared_ptr<const Stories> all, story::Texts texts) {
    auto out = std::make_shared<NamedStories>();
    const Stories& a = *all;
    texts.quests.resize(a.quests.size());
    for (const Story& s : a.stories) {
        std::string name = texts.text(s.name_text);
        out->open_story.push_back(!name.empty());
        if (name.empty()) name = "Story " + std::to_string(s.id);
        // Five stories have one name: each race has its own.
        if (const std::string race = lower_text(story::race_name(s.race)); !race.empty()) name += " (" + race + ")";
        out->stories.push_back(std::move(name));
    }
    for (size_t i = 0; i < a.quests.size(); ++i) {
        const Quest& q = a.quests[i];
        std::string key = texts.quests[i].text;
        const auto add = [&](const std::string& more) {
            if (!more.empty()) key += "\n" + more;
        };
        if (q.story != kNone) {
            const Story& s = a.stories[q.story];
            add(out->stories[q.story]), add(texts.text(s.about_text)), add(texts.text(s.when_text));
            if (s.season != kNone) add(texts.text(a.seasons[s.season].name_text));
            if (q.act != kNone) add(texts.text(s.acts[q.act].name_text));
        }
        if (q.choice != Choice::None) add(story::choice_name(q.choice));
        for (const story::Letter& l : q.letters) add(texts.text(l.title_text)), add(texts.text(l.from_text)), add(texts.text(l.text));
        std::set<std::string> once;   // the areas come again and again
        for (const story::Step& s : q.steps) {
            if (s.map != kNone) once.insert(texts.text(a.maps[s.map].name_text));
            for (const uint32_t t : {s.active_text, s.done_text, s.extra_text}) once.insert(texts.text(t));
            for (const story::Goal& g : s.goals) once.insert(texts.text(g.text)), once.insert(texts.text(g.area_text));
        }
        for (const uint32_t m : q.own_maps) {
            once.insert(texts.text(a.maps[m].name_text));
            for (const uint32_t s : a.maps[m].scenes) {
                for (const story::Person& p : a.scenes[s].cast) once.insert(texts.name(p));
                for (const auto& l : a.scenes[s].lines) once.insert(texts.text(l.text));
            }
        }
        for (const std::string& t : once) add(t);
        out->keys.push_back(lower_text(key));
    }
    out->all = std::move(all);
    out->texts = std::move(texts);
    return out;
}

StoryView view_stories(const NamedStories& named, const StoryQuery& q) {
    using By = LinkSearch::By;
    const Stories& a = *named.all;
    StoryView out;
    out.seasons.resize(a.seasons.size()), out.stories.resize(a.stories.size());
    if (q.search.by == By::OtherLink || q.search.by == By::Link) return out;   // no quest has one
    const auto played = [&](const Quest& x, const Story& s) {
        if (q.race != StoryQuery::kAny && s.race != story::kEveryRace && s.race != static_cast<uint32_t>(q.race)) return false;
        static constexpr Choice kOrders[] = {Choice::Vigil, Choice::Whispers, Choice::Priory};
        return q.order == StoryQuery::kAny || !story::is_order(x.choice) || x.choice == kOrders[q.order];
    };
    const auto found = [&](uint32_t i) {
        if (q.search.by == By::Id && (a.quests[i].id == q.search.id || (a.quests[i].story != kNone && a.stories[a.quests[i].story].id == q.search.id))) return true;
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return named.keys[i].find(w) != std::string::npos; });
    };
    const bool one = q.story != StoryQuery::kAny;
    for (uint32_t si = 0; si < a.stories.size(); ++si) {
        const Story& s = a.stories[si];
        const bool shown = one ? q.story == static_cast<int>(si)
                               : q.season == StoryQuery::kAny || (q.season == StoryQuery::kLoose ? s.season == kNone : s.season == static_cast<uint32_t>(q.season));
        uint32_t act = kNone;
        bool started = false, loose = false;
        for (const uint32_t i : s.quests) {
            const Quest& x = a.quests[i];
            if (!found(i) || !played(x, s)) continue;
            ++out.all, ++out.stories[si];
            ++(s.season == kNone ? out.loose : out.seasons[s.season]);
            if (!shown) continue;
            if (!started && !one) out.lines.push_back({kNone, si, kNone, false});
            started = true;
            if (!x.stage && s.in_chain) {
                if (!loose) out.lines.push_back({kNone, si, kNone, true});
                loose = true;
            } else if (x.act != act && x.act != kNone) {
                out.lines.push_back({kNone, si, act = x.act, false});
            }
            out.lines.push_back({i, si, x.act, false});
            ++out.quests;
        }
    }
    return out;
}

// ---------------------------------------------------------------- tool --

struct StoryTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the list, the texts, and the timers
    ToolWorker pictures;
    ~Impl() { *stop = true; }
};

StoryTool::StoryTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

StoryTool::~StoryTool() = default;

void StoryTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void StoryTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void StoryTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_;
    archive_ = host_.archive();
    all_.reset();
    view_ = {};
    // The places at the left are those of the old archive.
    query_.season = query_.story = StoryQuery::kAny;
    quest_ = story_ = kNone;
    picked_ = {};
    picked_row_ = -1;
    pictures_ = char_editor::RecentCache<Picture, uint64_t>{kPicturesKept};
    wanted_.clear();
    error_.clear();
    reading_ = naming_ = false;
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The list is read from it.";
        return emit(Rows | Side | Status | Detail);
    }
    reading_ = true;
    packs_total_ = source_->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Rows | Side | Status | Detail);
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<Stories>();
        std::shared_ptr<const NamedStories> bare;
        try {
            *got = story::load_stories([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; }, [&] { return stop->load(); });
            bare = shell::name_stories(got, {});
        } catch (const std::exception& e) {
            *got = {};
            got->error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, bare, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.list = ms;
            error_ = got->error;
            if (got->quests.empty() || !bare) return emit(Rows | Side | Status);
            all_ = bare;   // with its numbers, until the texts are read
            naming_ = true;
            // The first story is what one starts with.
            if (query_.search.by == LinkSearch::By::Nothing && !got->seasons.empty()) query_.season = 0;
            list(Top);
            name();
        };
    });
}

void StoryTool::name() {
    naming_ = true;
    if (host_.names_epoch) epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, all = all_->all, source = source_, known = host_.known_name, generation = read_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedStories> named;
        try {
            story::Texts texts = story::read_texts(*all, source->texts, [&] { return stop->load(); });
            if (known) story::add_known_names(*all, texts, known);
            named = shell::name_stories(all, std::move(texts));
        } catch (const std::exception&) {   // the numbers stay
        }
        return [this, named, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            naming_ = false;
            times_.texts = ms;
            if (named) all_ = named;
            list();
        };
    });
}

void StoryTool::list(unsigned also) {
    if (!all_) return emit(Rows | Side | Status | also);
    if (show_waiting()) return;
    view_ = view_stories(*all_, query_);
    const auto at = quest_ == kNone ? view_.lines.end() : std::ranges::find(view_.lines, quest_, &StoryView::Line::quest);
    picked_row_ = at == view_.lines.end() ? -1 : static_cast<int>(at - view_.lines.begin());
    emit(Rows | Side | Status | also);
    show_picked();
}

// ------------------------------------------------------------- the left --

std::vector<Tool::SideRow> StoryTool::side() const {
    std::vector<SideRow> out;
    out.push_back({SideKind::All, -1, "All stories", view_.all, query_.season == StoryQuery::kAny && query_.story == StoryQuery::kAny});
    if (!all_) return out;
    const Stories& a = *all_->all;
    const auto stories = [&](const auto& of) {
        for (const uint32_t i : of)
            out.push_back({SideKind::Story, static_cast<int>(i), story_name(i), view_.stories[i], query_.story == static_cast<int>(i), true});
    };
    for (size_t s = 0; s < a.seasons.size(); ++s) {
        const bool open = query_.season == static_cast<int>(s);
        std::string name = all_->texts.text(a.seasons[s].name_text);
        if (name.empty()) name = naming_ ? kReading : "Season " + std::to_string(s + 1);
        out.push_back({SideKind::Season, static_cast<int>(s), std::move(name), view_.seasons[s], open && query_.story == StoryQuery::kAny, false, open, true});
        if (open) stories(a.seasons[s].stories);
    }
    std::vector<uint32_t> loose;
    for (uint32_t i = 0; i < a.stories.size(); ++i)
        if (a.stories[i].season == kNone && !a.stories[i].quests.empty()) loose.push_back(i);
    if (!loose.empty()) {
        const bool open = query_.season == StoryQuery::kLoose;
        out.push_back({SideKind::Loose, -1, "In no season", view_.loose, open && query_.story == StoryQuery::kAny, false, open, true});
        if (open) stories(loose);
    }
    return out;
}

void StoryTool::pick_side(SideRow::Kind kind, int at) {
    if (!all_) return;
    const Stories& a = *all_->all;
    const auto season = [&](int s) {
        const bool again = query_.season == s && query_.story == StoryQuery::kAny;
        query_.season = again ? StoryQuery::kAny : s;
        query_.story = StoryQuery::kAny;
        quest_ = story_ = kNone;
    };
    switch (kind) {
    case SideKind::All: query_.season = query_.story = StoryQuery::kAny, quest_ = story_ = kNone; break;
    case SideKind::Season:
        if (at < 0 || static_cast<size_t>(at) >= a.seasons.size()) return;
        season(at);
        break;
    case SideKind::Loose: season(StoryQuery::kLoose); break;
    case SideKind::Story: {
        if (at < 0 || static_cast<size_t>(at) >= a.stories.size()) return;
        const uint32_t s = a.stories[static_cast<size_t>(at)].season;
        query_.season = s == kNone ? StoryQuery::kLoose : static_cast<int>(s);
        query_.story = at;
        quest_ = kNone, story_ = static_cast<uint32_t>(at);
        break;
    }
    }
    list(Top);
}

void StoryTool::search(const std::string& typed) {
    wait_.clear();
    if (typed == typed_) return;
    const bool began = typed_.empty();
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    // A search is of all stories, until one is picked again.
    if (began) query_.season = query_.story = StoryQuery::kAny;
    list(Top);
}

void StoryTool::only_for(int race, int order) {
    if (race == query_.race && order == query_.order) return;
    query_.race = race, query_.order = order;
    list(Top);
}

// ------------------------------------------------------------- the list --

std::string StoryTool::quest_name(uint32_t at) const {
    const story::QuestName& n = all_->texts.quests[at];
    if (!n.text.empty()) return n.text;
    if (naming_) return kReading;
    return n.locked ? "Name locked in the files" : "Quest without a name";
}

std::string StoryTool::story_name(uint32_t at) const { return naming_ && !all_->open_story[at] ? kReading : all_->stories[at]; }

std::string StoryTool::map_name(uint32_t at) const {
    const story::Map& m = all_->all->maps[at];
    if (const std::string& name = all_->texts.text(m.name_text); !name.empty()) return name;
    return naming_ ? std::string() : "Map " + std::to_string(m.id);
}

Tool::Row StoryTool::row(size_t i) const {
    Row out;
    if (i >= view_.lines.size()) return out;
    const Stories& a = *all_->all;
    const StoryView::Line& line = view_.lines[i];
    if (line.quest == kNone) {
        out.head = true;
        out.faint = line.loose || line.act != kNone;
        if (line.loose) out.name = "No other quest leads to these";
        else if (line.act == kNone) out.name = story_name(line.story);
        else out.name = all_->texts.text(a.stories[line.story].acts[line.act].name_text);
        return out;
    }
    const Quest& q = a.quests[line.quest];
    out.name = quest_name(line.quest);
    out.faint = all_->texts.quests[line.quest].text.empty();
    if (q.stage) out.number = std::to_string(q.stage);
    out.file = a.picture_of(q);
    if (const uint32_t m = a.main_map(q); m != kNone) out.about = map_name(m);
    if (out.about == out.name) out.about.clear();
    if (out.faint && !naming_) join(out.about, "quest " + std::to_string(q.id));
    if (q.level) join(out.about, "level " + std::to_string(q.level));
    if (q.choice != Choice::None) join(out.about, story::choice_name(q.choice));
    if (const size_t n = ways(a, q); n > 1) join(out.about, "one of " + std::to_string(n) + " ways");
    return out;
}

uint32_t StoryTool::id_of(size_t row) const {
    return row < view_.lines.size() && view_.lines[row].quest != kNone ? all_->all->quests[view_.lines[row].quest].id : 0;
}

// ------------------------------------------------------------- pictures --

const Tool::Picture* StoryTool::picture(uint32_t file, int side) {
    if (!file || !all_) return nullptr;
    const uint64_t key = sized_key(file, side);
    if (const Picture* there = pictures_.find(key)) return there;
    std::erase(wanted_, key);
    wanted_.push_back(key);
    if (wanted_.size() > kPicturesWaiting) wanted_.erase(wanted_.begin());
    if (!drawing_ && !picture_timer_) {
        picture_timer_ = true;
        impl_->worker.set_timer(kPictureTimer, kPictureMs);
    }
    return nullptr;
}

void StoryTool::next_pictures() {
    picture_timer_ = false;
    if (drawing_ || wanted_.empty()) return;
    // The newest first: they are what is on show.
    std::vector<uint64_t> now;
    while (!wanted_.empty() && now.size() < kPicturesAtOnce) now.push_back(wanted_.back()), wanted_.pop_back();
    drawing_ = true;
    impl_->pictures.post(kPictureJob, host_.dat_path(), [this, now = std::move(now), draw = host_.picture, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<uint64_t, Picture>>>();
        for (const uint64_t key : now) {
            Picture p;
            try {
                p = draw(dat, file_of_key(key), side_of_key(key));
            } catch (const std::exception&) {   // it stays without a picture
            }
            out->emplace_back(key, std::move(p));
        }
        return [this, out, generation] {
            drawing_ = false;
            if (generation == read_gen_)
                for (auto& [key, p] : *out) {
                    pictures_.put(key, std::move(p));
                    if (on_picture) on_picture(file_of_key(key));
                }
            next_pictures();
        };
    });
}

// ------------------------------------------------------------- the picked --

void StoryTool::pick(int row) {
    if (row < 0 || static_cast<size_t>(row) >= view_.lines.size()) return;
    wait_.clear();
    const StoryView::Line& line = view_.lines[static_cast<size_t>(row)];
    quest_ = line.quest;
    story_ = line.story;
    picked_row_ = quest_ == kNone ? -1 : row;
    show_picked();
}

void StoryTool::step(int by) {
    const auto n = static_cast<int>(view_.lines.size());
    int at = picked_row_ < 0 ? (by > 0 ? -1 : n) : picked_row_;
    for (at += by; at >= 0 && at < n; at += by)
        if (view_.lines[static_cast<size_t>(at)].quest != kNone) return pick(at);
}

void StoryTool::show_quest(uint32_t at) {
    if (!all_ || at >= all_->all->quests.size()) return;
    const auto row_of = [&] { return std::ranges::find(view_.lines, at, &StoryView::Line::quest) - view_.lines.begin(); };
    if (static_cast<size_t>(row_of()) == view_.lines.size()) {
        const uint32_t s = all_->all->quests[at].story;
        typed_.clear();
        query_ = {};
        if (s != kNone) {
            const uint32_t season = all_->all->stories[s].season;
            query_.season = season == kNone ? StoryQuery::kLoose : static_cast<int>(season);
            query_.story = static_cast<int>(s);
        }
        list();
    }
    pick(static_cast<int>(row_of()));
    emit(Top);
}

void StoryTool::show_story(uint32_t at) {
    if (!all_ || at >= all_->all->stories.size()) return;
    typed_.clear();
    query_ = {};
    pick_side(SideKind::Story, static_cast<int>(at));
}

std::optional<character::FavoriteThing> StoryTool::picked_thing() const {
    if (!all_ || !picked_.any) return std::nullopt;
    return favorite_thing(picked_.what == Picked::What::Quest ? favorite::kQuest : favorite::kStory, favorite_id(picked_.id), picked_.title, picked_.file);
}

void StoryTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (all_) list();
}

bool StoryTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const bool quest = want->first == favorite::kQuest;
    const uint32_t id = favorite_number(want->second);
    const uint32_t at = quest ? all_->all->find_quest(id) : all_->all->find_story(id);
    if (at == kNone) return wait_.missing(*want), false;
    quest ? show_quest(at) : show_story(at);
    emit(Rows | Side | Status);
    return true;
}

Tool::Tile StoryTool::quest_tile(uint32_t at) const {
    const Stories& a = *all_->all;
    const Quest& q = a.quests[at];
    Tile t;
    t.name = quest_name(at);
    t.faint = all_->texts.quests[at].text.empty();
    t.sub = q.choice == Choice::None ? "Quest " + std::to_string(q.id) : "Only for " + quest_players(a, q);
    t.file = a.picture_of(q);
    t.go = Go::Quest, t.at = at;
    return t;
}

Tool::Tile StoryTool::map_tile(uint32_t at) const {
    const story::Map& m = all_->all->maps[at];
    Tile t;
    t.name = map_name(at);
    t.sub = !m.instance ? "Open to everyone" : m.quests.size() > 1 ? "Used by " + counted(m.quests.size(), "quest", "quests") : "Only for this quest";
    t.file = m.picture;
    if (m.file) t.go = Go::Map, t.at = m.file;
    return t;
}

void StoryTool::add_ways(const char* one, const char* many, const std::vector<uint32_t>& quests) {
    if (quests.empty()) return;
    head(quests.size() == 1 ? one : many);
    Block b{Block::Kind::Rows, {}, {}};
    for (const uint32_t i : quests) b.tiles.push_back(quest_tile(i));
    picked_.blocks.push_back(std::move(b));
}

void StoryTool::add_steps(const Quest& q) {
    if (q.steps.empty()) return;
    const story::Texts& x = all_->texts;
    head("Steps" + std::string(kDot) + format_count(q.steps.size()));
    Block b{Block::Kind::Rows, {}, {}};
    size_t texts = 0, open = 0;
    for (size_t i = 0; i < q.steps.size(); ++i) {
        const story::Step& s = q.steps[i];
        Tile t;
        t.name = std::to_string(i + 1) + ". " + (s.map == kNone ? "Anywhere" : map_name(s.map));
        std::vector<std::string> areas;
        const auto say = [&](uint32_t text) {
            if (!text) return;
            ++texts;
            if (const std::string& words = x.text(text); !words.empty()) ++open, join(t.about, words, "\n");
        };
        say(s.active_text), say(s.extra_text);
        for (const story::Goal& g : s.goals) {
            say(g.text);
            if (const std::string& area = x.text(g.area_text); !area.empty() && std::ranges::find(areas, area) == areas.end()) areas.push_back(area);
        }
        say(s.done_text);
        if (!s.goals.empty()) t.sub = counted(s.goals.size(), "goal", "goals");
        std::string in;
        for (size_t k = 0; k < areas.size() && k < 4; ++k) join(in, areas[k], ", ");
        if (areas.size() > 4) in += " and " + format_count(areas.size() - 4) + " more";
        if (!in.empty()) t.sub += (t.sub.empty() ? "In " : " in ") + in;
        if (s.map != kNone && all_->all->maps[s.map].file) t.go = Go::Map, t.at = all_->all->maps[s.map].file;
        b.tiles.push_back(std::move(t));
    }
    picked_.blocks.push_back(std::move(b));
    if (texts && !naming_ && open < texts) words(open ? "Some of their words are locked in the files." : "Their words are locked in the files.", true);
}

void StoryTool::add_scenes(const Quest& q) {
    const Stories& a = *all_->all;
    std::vector<uint32_t> scenes;
    for (const uint32_t m : q.own_maps) scenes.insert(scenes.end(), a.maps[m].scenes.begin(), a.maps[m].scenes.end());
    if (scenes.empty()) return;
    head("Talk scenes" + std::string(kDot) + format_count(scenes.size()));
    Block b{Block::Kind::Rows, {}, {}};
    size_t lines = 0, open = 0;
    std::set<std::string> people;
    std::unordered_set<uint32_t> nameless;
    for (size_t i = 0; i < scenes.size(); ++i) {
        const story::Scene& s = a.scenes[scenes[i]];
        Tile t;
        t.name = "Scene " + std::to_string(i + 1);
        t.sub = counted(s.lines.size(), "line", "lines");
        std::string who;
        size_t more = 0;
        for (const story::Person& p : s.cast) {
            if (p.player) {
                join(who, "the player", ", ");
            } else if (const std::string& name = all_->texts.name(p); !name.empty()) {
                join(who, name, ", ");
                people.insert(name);
            } else {
                ++more;
                nameless.insert(p.creature ? p.creature : p.name_text);
            }
        }
        if (more) who += (who.empty() ? "" : " and ") + counted(more, who.empty() ? "person" : "other", who.empty() ? "people" : "others");
        if (!who.empty()) t.sub += " by " + who;
        for (const auto& l : s.lines) {
            ++lines;
            const std::string& words = all_->texts.text(l.text);
            if (words.empty()) continue;
            ++open;
            const story::Person* p = l.who == kNone ? nullptr : &s.cast[l.who];
            const std::string name = !p ? "" : p->player ? "You" : all_->texts.name(*p);
            join(t.about, (name.empty() ? "" : name + ": ") + words, "\n");
        }
        if (!s.lines.empty()) t.go = Go::Lines, t.at = scenes[i];
        b.tiles.push_back(std::move(t));
    }
    picked_.blocks.push_back(std::move(b));
    if (naming_) return;
    if (lines > open) words(open ? "Some of their words are locked in the files. You can still hear them: click a scene." : "Their words are locked in the files. You can still hear them: click a scene.", true);
    if (people.empty() && nameless.empty()) return;
    head("People in its scenes");
    Block who{Block::Kind::Rows, {}, {}};
    for (const std::string& name : people) {
        Tile t;
        t.name = name;
        t.go = Go::Person;
        who.tiles.push_back(std::move(t));
    }
    if (!who.tiles.empty()) picked_.blocks.push_back(std::move(who));
    if (!nameless.empty()) words((people.empty() ? "" : "And ") + counted(nameless.size(), "person", "people") + (nameless.size() == 1 ? " whose name is locked in the files." : " whose names are locked in the files."), true);
}

void StoryTool::add_cutscenes(const std::vector<uint32_t>& cutscenes, const char* title, const char* note) {
    if (cutscenes.empty()) return;
    head(title + std::string(kDot) + format_count(cutscenes.size()));
    Block b{Block::Kind::Rows, {}, {}};
    for (size_t i = 0; i < cutscenes.size(); ++i) {
        const story::Cutscene& c = all_->all->cutscenes[cutscenes[i]];
        Tile t;
        t.name = "Cutscene " + std::to_string(i + 1);
        t.sub = "File " + std::to_string(c.file);
        if (!c.lines.empty()) t.sub += kDot + counted(c.lines.size(), "line", "lines");
        for (const uint32_t l : c.lines) join(t.about, all_->texts.text(l), "\n");
        if (c.file) t.go = Go::File, t.at = c.file;
        b.tiles.push_back(std::move(t));
    }
    picked_.blocks.push_back(std::move(b));
    if (note && *note) words(note, true);
}

/// Every text one can hear in a quest's own maps, each once.
static std::vector<uint32_t> heard(const Stories& a, const Quest& q) {
    std::vector<uint32_t> out;
    for (const uint32_t m : q.own_maps) {
        for (const uint32_t s : a.maps[m].scenes)
            for (const auto& l : a.scenes[s].lines) out.push_back(l.text);
        for (const uint32_t c : a.maps[m].cutscenes) out.insert(out.end(), a.cutscenes[c].lines.begin(), a.cutscenes[c].lines.end());
        for (const story::Spoken& s : a.maps[m].spoken) out.push_back(s.text);
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

void StoryTool::add_lines(const Quest& q) {
    const size_t n = heard(*all_->all, q).size();
    if (!n) return;
    head("Everything people say");
    Tile t;
    t.name = "Show its " + counted(n, "line", "lines") + " in Spoken lines";
    t.sub = "There you can hear those that have a voice.";
    t.go = Go::Lines, t.at = kNone;
    picked_.blocks.push_back({Block::Kind::Rows, {}, {std::move(t)}});
}

void StoryTool::show_story_details(uint32_t at) {
    const Stories& a = *all_->all;
    const story::Texts& x = all_->texts;
    const Story& s = a.stories[at];
    Picked& p = picked_;
    p.what = Picked::What::Story, p.id = s.id;
    p.wiki = {WikiKind::Story, s.id, x.text(s.name_text)};
    p.title = all_->stories[at];
    p.line = "Story " + std::to_string(s.id);
    join(p.line, x.text(s.when_text));
    if (s.level) join(p.line, "level " + std::to_string(s.level));
    join(p.line, counted(s.quests.size(), "quest", "quests"));
    p.file = s.picture;
    if (const std::string& about = x.text(s.about_text); !about.empty()) words(about);
    else if (x.locked(s.about_text)) words("What it is about is locked in the files.", true);
    if (const std::string race = lower_text(story::race_name(s.race)); !race.empty()) words("Only for " + race + " players.");
    if (const std::string& need = x.text(s.need_text); !need.empty()) words(need);
    if (s.unlocks) words("It has to be unlocked before one can play it.", true);
    if (s.season == kNone) words("No season has this story. It may be old, or only for tests.", true);
    if (s.quests.empty()) return words("The files have no quest of it.", true);
    if (const auto first = std::ranges::find(s.quests, 1u, [&](uint32_t i) { return a.quests[i].stage; }); first != s.quests.end()) add_ways("It starts with", "", {*first});
    if (!a.episode_cutscenes[at].empty())
        add_cutscenes(a.episode_cutscenes[at], "Cutscenes of this episode",
                      "Their folder has the name of this episode, so they are most likely of this story. The files do not say of which quest.");
}

void StoryTool::show_quest_details(uint32_t at) {
    const Stories& a = *all_->all;
    const story::Texts& x = all_->texts;
    const Quest& q = a.quests[at];
    const story::QuestName& name = x.quests[at];
    Picked& p = picked_;
    p.what = Picked::What::Quest, p.id = q.id;
    // Its map's name is mostly the same, which is not enough to link a page.
    if (name.from != story::QuestName::From::Map) p.wiki = {WikiKind::Quest, q.id, name.text};
    p.title = quest_name(at);
    p.line = "Quest " + std::to_string(q.id);
    if (q.level) join(p.line, "level " + std::to_string(q.level));
    if (q.story != kNone) join(p.line, all_->stories[q.story]);
    if (q.act != kNone) join(p.line, x.text(a.stories[q.story].acts[q.act].name_text));
    p.file = a.picture_of(q);
    if (name.from == story::QuestName::From::Known) words("Its name is locked in the files. This one comes from the game's web API.", true);
    if (name.from == story::QuestName::From::Map) words("Its name is locked in the files. This is the name of its map, which is mostly the same.", true);
    if (const std::string who = quest_players(a, q); !who.empty()) words("Only for " + who + ".");
    if (const size_t n = ways(a, q); n > 1)
        words("One of " + format_count(n) + " quests for this part of the story. Which one a player gets depends on their character and on what they chose before.", true);
    // The only quest of a story: the story's text is its own.
    if (q.story != kNone && a.only_quest(a.stories[q.story]) == at)
        if (const std::string& about = x.text(a.stories[q.story].about_text); !about.empty()) words(about);
    add_ways("Before it", "Before it, one of these", q.before);
    add_ways("After it", "After it, one of these", q.next);
    // One's own maps first, then the open ones it leads through.
    std::vector<uint32_t> maps = q.own_maps;
    for (const story::Step& s : q.steps)
        if (s.map != kNone && std::ranges::find(maps, s.map) == maps.end()) maps.push_back(s.map);
    if (!maps.empty()) {
        head(maps.size() == 1 ? "Map" : "Maps");
        Block b{Block::Kind::Tiles, {}, {}};
        for (const uint32_t m : maps) b.tiles.push_back(map_tile(m));
        p.blocks.push_back(std::move(b));
    }
    add_steps(q);
    if (!q.letters.empty()) {
        head(q.letters.size() == 1 ? "Letter" : "Letters");
        Block b{Block::Kind::Rows, {}, {}};
        for (const story::Letter& l : q.letters) {
            Tile t;
            t.name = x.text(l.title_text);
            t.faint = t.name.empty();
            if (t.faint) t.name = "Letter " + std::to_string(l.id);
            if (const std::string& from = x.text(l.from_text); !from.empty()) t.sub = "From " + from;
            t.about = x.text(l.text);
            if (t.about.empty() && x.locked(l.text)) t.sub += (t.sub.empty() ? "" : kDot) + std::string("its words are locked in the files");
            b.tiles.push_back(std::move(t));
        }
        p.blocks.push_back(std::move(b));
    }
    std::vector<uint32_t> cutscenes;
    for (const uint32_t m : q.own_maps) cutscenes.insert(cutscenes.end(), a.maps[m].cutscenes.begin(), a.maps[m].cutscenes.end());
    add_cutscenes(cutscenes, "Cutscenes", "");
    add_scenes(q);
    add_lines(q);
}

void StoryTool::show_picked() {
    picked_ = {};
    if (all_ && (quest_ != kNone || story_ != kNone)) {
        picked_.any = true;
        if (quest_ != kNone) show_quest_details(quest_);
        else show_story_details(story_);
        const auto quest = [](const StoryView::Line& l) { return l.quest != kNone; };
        const auto row = picked_row_ < 0 ? view_.lines.end() : view_.lines.begin() + picked_row_;
        picked_.can_before = picked_row_ > 0 && std::any_of(view_.lines.begin(), row, quest);
        picked_.can_after = std::any_of(picked_row_ < 0 ? view_.lines.begin() : row + 1, view_.lines.end(), quest);
    }
    emit(Detail);
}

void StoryTool::go(size_t block, size_t tile) {
    if (block >= picked_.blocks.size() || tile >= picked_.blocks[block].tiles.size()) return;
    const Tile t = picked_.blocks[block].tiles[tile];   // a copy: what it shows takes the place of the blocks
    switch (t.go) {
    case Go::Nowhere: return;
    case Go::Quest: return show_quest(t.at);
    case Go::Map: return host_.open_map(t.at);
    case Go::File: return host_.open_file(t.at);
    case Go::Person: return host_.open_person(t.name);
    case Go::Lines: {
        const Stories& a = *all_->all;
        if (quest_ == kNone) return;
        const std::string name = all_->texts.quests[quest_].text.empty() ? "quest " + std::to_string(a.quests[quest_].id) : all_->texts.quests[quest_].text;
        if (t.at == kNone) return host_.open_lines(name, heard(a, a.quests[quest_]));
        std::vector<uint32_t> texts;
        for (const auto& l : a.scenes[t.at].lines) texts.push_back(l.text);
        std::ranges::sort(texts);
        return host_.open_lines(name + ", " + lower_text(t.name), std::move(texts));
    }
    }
}

void StoryTool::open_object() {
    if (!all_) return;
    if (quest_ != kNone) host_.open_object(all_->all->quests[quest_].place);
    else if (story_ != kNone) host_.open_object(all_->all->stories[story_].place);
}

// --------------------------------------------------------------- the rest --

void StoryTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (all_ && !naming_ && host_.names_epoch && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float StoryTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string StoryTool::status() const {
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    std::string out = counted(view_.quests, "quest", "quests");
    if (const size_t all = all_->all->quests.size(); view_.quests != all) out += " of " + format_count(all);
    if (naming_) out += std::string(kDot) + "reading the texts...";
    return out;
}

std::string StoryTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::Link || query_.search.by == By::OtherLink) return "Quests have no chat links. Type a name, a number or a word.";
    if (query_.search.by == By::Nothing && query_.season >= 0 && all_ && all_->all->seasons[static_cast<size_t>(query_.season)].stories.empty())
        return "The files name this season, but no story of it.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
