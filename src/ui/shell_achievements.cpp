/// @file
/// @brief Tools > Achievements behind the shell's window (castlemist/ui/shell_achievements.h).

#include "castlemist/ui/shell_achievements.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <numeric>
#include <utility>

namespace castlemist::ui::shell {

using achieve::Achievement;
using achieve::Achievements;
using achieve::kNone;
using achieve::Thing;
using Tool = AchievementTool;
using Go = AchievementTool::Tile::Go;
using Block = AchievementTool::Block;
using SideKind = AchievementTool::SideRow::Kind;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kPicturesWaiting = 700;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 8;
constexpr int kTextJob = 1, kPictureJob = 1;   // each on its own worker
constexpr char kDot[] = " \xC2\xB7 ";

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

size_t section_size(const Achievements& a, AchieveSection s) {
    switch (s) {
    case AchieveSection::Achievements: return a.list.size();
    case AchieveSection::Titles: return a.titles.size();
    case AchieveSection::Masteries: return a.masteries.size();
    case AchieveSection::Points: return a.points.size();
    }
    return 0;
}

uint32_t section_id(const Achievements& a, AchieveSection s, uint32_t at) {
    switch (s) {
    case AchieveSection::Achievements: return a.list[at].id;
    case AchieveSection::Titles: return a.titles[at].id;
    case AchieveSection::Masteries: return a.masteries[at].id;
    case AchieveSection::Points: return a.points[at].id;
    }
    return 0;
}

uint32_t region_of(const Achievements& a, AchieveSection s, uint32_t at) {
    return s == AchieveSection::Masteries ? a.masteries[at].region : s == AchieveSection::Points ? a.points[at].region : kNone;
}

/// Whether an achievement gives or asks for the item or skin of a link.
bool has_thing(const Achievements& a, const Achievement& x, Thing::Kind kind, uint32_t id) {
    const auto is = [&](uint32_t t) {
        return t != kNone && ((a.things[t].kind == kind && a.things[t].id == id) || (kind == Thing::Kind::Item && a.things[t].item == id));
    };
    return is(x.gift.thing) || is(x.daily_extra.thing) || std::ranges::any_of(x.tiers, [&](const achieve::Tier& t) { return is(t.gift.thing); }) ||
           std::ranges::any_of(x.steps, [&](const achieve::Step& s) { return std::ranges::any_of(s.things, is); });
}

} // namespace

// ---------------------------------------------------------------- pure --

std::shared_ptr<const NamedAchievements> name_list(std::shared_ptr<const Achievements> all, achieve::Names names) {
    auto out = std::make_shared<NamedAchievements>();
    const Achievements& a = *all;
    names.list.resize(a.list.size()), names.categories.resize(a.categories.size()), names.groups.resize(a.groups.size());
    names.titles.resize(a.titles.size()), names.regions.resize(a.regions.size()), names.masteries.resize(a.masteries.size());
    names.points.resize(a.points.size()), names.things.resize(a.things.size());
    for (size_t s = 0; s < kAchieveSections; ++s) {
        out->order[s].resize(section_size(a, static_cast<AchieveSection>(s)));
        std::iota(out->order[s].begin(), out->order[s].end(), 0u);
    }
    const auto keys = [&](AchieveSection s) -> std::vector<std::string>& { return out->keys[static_cast<size_t>(s)]; };
    for (const achieve::Name& n : names.list) keys(AchieveSection::Achievements).push_back(lower_text(n.text));
    for (const achieve::Name& n : names.titles) keys(AchieveSection::Titles).push_back(lower_text(n.text));
    for (size_t i = 0; i < a.masteries.size(); ++i) {
        const uint32_t r = a.masteries[i].region;
        keys(AchieveSection::Masteries).push_back(lower_text(names.masteries[i].text + "\n" + (r == kNone ? "" : names.regions[r].text)));
    }
    for (size_t i = 0; i < a.points.size(); ++i) {
        std::string key = names.points[i].text;
        if (const uint32_t r = a.points[i].region; r != kNone) key += "\n" + names.regions[r].text;
        for (const uint32_t g : a.points[i].givers) key += "\n" + names.list[g].text;
        keys(AchieveSection::Points).push_back(lower_text(key));
    }
    // Titles from A to Z, those without a name last; the rest by region, as the game orders them.
    const std::vector<std::string>& titles = keys(AchieveSection::Titles);
    std::ranges::stable_sort(out->order[1], {}, [&](uint32_t i) { return std::pair{titles[i].empty(), std::string_view(titles[i])}; });
    std::ranges::stable_sort(out->order[2], {}, [&](uint32_t i) { return std::pair{a.masteries[i].region, a.masteries[i].order}; });
    std::ranges::stable_sort(out->order[3], {}, [&](uint32_t i) { return a.points[i].region; });
    out->all = std::move(all);
    out->names = std::move(names);
    return out;
}

AchieveView view_achievements(const NamedAchievements& named, const AchieveQuery& q) {
    using By = LinkSearch::By;
    const Achievements& a = *named.all;
    AchieveView out;
    out.section = q.section;
    out.groups.resize(a.groups.size()), out.categories.resize(a.categories.size());
    out.masteries.resize(a.regions.size()), out.points.resize(a.regions.size());
    if (q.search.by == By::OtherLink) return out;
    const bool link = q.search.by == By::Link;
    const auto found = [&](AchieveSection s, uint32_t i) {
        if (q.loose && (s != AchieveSection::Achievements || !a.list[i].categories.empty())) return false;
        if (link) {
            if (s != AchieveSection::Achievements) return false;
            if (q.search.kind == chat::kAchievementLinks) return a.list[i].id == q.search.id;
            return (q.search.kind == chat::kItemLinks && has_thing(a, a.list[i], Thing::Kind::Item, q.search.id)) ||
                   (q.search.kind == chat::kSkinLinks && has_thing(a, a.list[i], Thing::Kind::Skin, q.search.id));
        }
        if (q.search.by == By::Id && section_id(a, s, i) == q.search.id) return true;
        const std::string& key = named.keys[static_cast<size_t>(s)][i];
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return key.find(w) != std::string::npos; });
    };
    if (link) out.section = AchieveSection::Achievements;   // it shows what it is of, whatever is picked at the left

    std::vector<bool> here(a.list.size());
    for (size_t s = 0; s < kAchieveSections; ++s) {
        const auto section = static_cast<AchieveSection>(s);
        for (const uint32_t i : named.order[s]) {
            if (!found(section, i)) continue;
            ++out.sections[s];
            if (section == AchieveSection::Achievements) here[i] = true;
            const uint32_t region = region_of(a, section, i);
            if (region != kNone) ++(section == AchieveSection::Masteries ? out.masteries : out.points)[region];
            if (section != out.section) continue;
            const bool all = section != AchieveSection::Achievements ? q.region < 0 || region == static_cast<uint32_t>(q.region)
                                                                     : link || q.loose || (q.group == AchieveQuery::kAny && q.category < 0);
            if (all) out.rows.push_back(i);
        }
    }
    // An achievement can be in several categories of one group: there it counts, and shows, once.
    std::vector<uint32_t> seen(a.list.size(), kNone);
    const auto walk = [&](uint32_t mark, const std::vector<uint32_t>& categories, bool take) {
        size_t n = 0;
        for (const uint32_t c : categories) {
            for (const uint32_t i : a.categories[c].members) {
                if (!here[i]) continue;
                ++out.categories[c];
                if (seen[i] == mark) continue;
                seen[i] = mark, ++n;
                if (take && q.category < 0) out.rows.push_back(i);
            }
            if (take && q.category == static_cast<int>(c))
                std::ranges::copy_if(a.categories[c].members, std::back_inserter(out.rows), [&](uint32_t i) { return here[i]; });
        }
        return n;
    };
    const bool pick = out.section == AchieveSection::Achievements && !link && !q.loose;
    for (uint32_t g = 0; g < a.groups.size(); ++g) out.groups[g] = walk(g, a.groups[g].categories, pick && q.group == static_cast<int>(g));
    std::vector<uint32_t> none;
    for (uint32_t c = 0; c < a.categories.size(); ++c)
        if (a.categories[c].group == kNone) none.push_back(c);
    out.no_group = walk(static_cast<uint32_t>(a.groups.size()), none, pick && q.group == AchieveQuery::kNoGroup);

    if (q.search.by == By::Id)   // the number itself before the names with that number in them
        std::ranges::stable_partition(out.rows, [&](uint32_t i) { return section_id(a, out.section, i) == q.search.id; });
    return out;
}

std::string coins_text(uint32_t copper) {
    std::string out;
    const auto add = [&](uint32_t n, const char* what) {
        if (n) out += (out.empty() ? "" : " ") + format_count(n) + " " + what;
    };
    add(copper / 10000, "gold"), add(copper / 100 % 100, "silver"), add(copper % 100, "copper");
    return out;
}

std::string tier_lines(const std::vector<achieve::Tier>& tiers, const std::function<std::string(const achieve::Gift&)>& gift_name) {
    constexpr size_t kMany = 5;   // tiers that go on alike: one line
    std::string out;
    for (size_t i = 0; i < tiers.size();) {
        const achieve::Tier& t = tiers[i];
        const uint32_t step = t.count - (i ? tiers[i - 1].count : 0);
        size_t end = i + 1;
        while (!t.gift && end < tiers.size() && tiers[end].points == t.points && !tiers[end].gift && tiers[end].count - tiers[end - 1].count == step) ++end;
        const std::string points = t.points ? kDot + counted(t.points, "point", "points") : std::string();
        if (!out.empty()) out += "\n";
        if (i == 0 && end - i >= kMany) {
            out += (step == 1 ? "Each one" : "Every " + format_count(step)) + " up to " + format_count(tiers[end - 1].count) + points;
            i = end;
            continue;
        }
        out += format_count(t.count) + points;
        if (t.gift) out += kDot + gift_name(t.gift);
        ++i;
    }
    return out;
}

// ---------------------------------------------------------------- tool --

struct AchievementTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the texts, and the timers
    ToolWorker pictures;
    ~Impl() { *stop = true; }
};

AchievementTool::AchievementTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

AchievementTool::~AchievementTool() = default;

void AchievementTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void AchievementTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void AchievementTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_, ++text_gen_;
    archive_ = host_.archive();
    maps_ = host_.maps_serial();
    all_.reset();
    view_ = {};
    // The places at the left are those of the old archive.
    query_.group = query_.category = query_.region = AchieveQuery::kAny;
    spot_ = {};
    picked_ = {};
    picked_row_ = -1;
    texts_.clear();
    pictures_ = char_editor::RecentCache<Picture, uint64_t>{kPicturesKept};
    wanted_.clear();
    error_.clear();
    reading_ = naming_ = asking_texts_ = false;
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The list is read from it.";
        return emit(Rows | Side | Status | Detail);
    }
    host_.prepare(impl_->worker.window());
    reading_ = true;
    packs_total_ = source_->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Rows | Side | Status | Detail);
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<Achievements>();
        std::shared_ptr<const NamedAchievements> bare;
        try {
            *got = achieve::load_achievements([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
                                              [&] { return stop->load(); });
            bare = shell::name_list(got, {});
        } catch (const std::exception& e) {
            *got = {};
            got->error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, bare, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.list = ms;
            error_ = got->error;
            if (got->list.empty()) return emit(Rows | Side | Status);
            all_ = bare;   // with its numbers, until the names are read
            naming_ = true;
            list(Top);
            name();
        };
    });
}

void AchievementTool::name() {
    if (!all_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, all = all_->all, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedAchievements> named;
        try {
            named = shell::name_list(all, achieve::name_achievements(*all, source->texts, known, [&] { return stop->load(); }));
        } catch (const std::exception&) {   // the numbers stay
        }
        return [this, named, generation, ms = now_ms() - t] {
            if (generation != name_gen_) return;
            naming_ = false;
            times_.names = ms;
            if (named) all_ = named;
            list();
        };
    });
}

void AchievementTool::list(unsigned also) {
    if (!all_) return emit(Rows | Side | Status | also);
    if (show_waiting()) return;
    view_ = view_achievements(*all_, query_);
    const auto at = !spot_.any() || spot_.section != view_.section ? view_.rows.end() : std::ranges::find(view_.rows, spot_.at);
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status | also);
    if (query_.search.by == LinkSearch::By::Link && query_.search.kind == chat::kAchievementLinks && !view_.rows.empty() && picked_row_ < 0) return pick(0);
    show_picked();
}

// ------------------------------------------------------------- the left --

std::vector<Tool::SideRow> AchievementTool::side() const {
    std::vector<SideRow> out;
    const auto n = [&](Section s) { return view_.sections[static_cast<size_t>(s)]; };
    const AchieveQuery& q = query_;
    const bool list = q.section == Section::Achievements;
    out.push_back({SideKind::All, -1, "All achievements", n(Section::Achievements), list && q.group == AchieveQuery::kAny});
    if (all_) {
        const Achievements& a = *all_->all;
        // What has nothing under the search is left out; the one that is picked stays.
        const auto categories = [&](bool open, const std::vector<uint32_t>& of) {
            if (!open) return;
            for (const uint32_t c : of)
                if (view_.categories[c] || q.category == static_cast<int>(c))
                    out.push_back({SideKind::Category, static_cast<int>(c), shown(all_->names.categories[c]), view_.categories[c], q.category == static_cast<int>(c), true});
        };
        for (size_t g = 0; g < a.groups.size(); ++g) {
            const bool open = list && q.group == static_cast<int>(g);
            if (!view_.groups[g] && !open) continue;
            out.push_back({SideKind::Group, static_cast<int>(g), shown(all_->names.groups[g]), view_.groups[g], open && q.category < 0, false, open, true});
            categories(open, a.groups[g].categories);
        }
        std::vector<uint32_t> none;
        for (uint32_t c = 0; c < a.categories.size(); ++c)
            if (a.categories[c].group == kNone) none.push_back(c);
        if (const bool open = list && q.group == AchieveQuery::kNoGroup; view_.no_group || open) {
            out.push_back({SideKind::NoGroup, -1, "In no group", view_.no_group, open && q.category < 0, false, open, true});
            categories(open, none);
        }
    }
    if (n(Section::Titles) || q.section == Section::Titles) out.push_back({SideKind::Titles, -1, "Titles", n(Section::Titles), q.section == Section::Titles});
    for (const auto& [kind, section, label] : {std::tuple{SideKind::Masteries, Section::Masteries, "Masteries"}, std::tuple{SideKind::Points, Section::Points, "Mastery points"}}) {
        const bool open = q.section == section;
        if (!n(section) && !open) continue;
        out.push_back({kind, -1, label, n(section), open && q.region < 0, false, open, true});
        if (!open || !all_) continue;
        for (size_t r = 0; r < all_->all->regions.size(); ++r) {
            const size_t count = (section == Section::Points ? view_.points : view_.masteries)[r];
            if (count || q.region == static_cast<int>(r))
                out.push_back({SideKind::Region, static_cast<int>(r), shown(all_->names.regions[r]), count, q.region == static_cast<int>(r), true});
        }
    }
    return out;
}

void AchievementTool::pick_side(SideRow::Kind kind, int at) {
    AchieveQuery q = query_;
    const auto section = [&](Section s) { q.section = s, q.group = q.category = q.region = AchieveQuery::kAny; };
    const auto group = [&](int g) {
        const bool again = q.section == Section::Achievements && q.group == g && q.category < 0;
        section(Section::Achievements);
        if (!again) q.group = g;
    };
    switch (kind) {
    case SideKind::All: section(Section::Achievements); break;
    case SideKind::Group: group(at); break;
    case SideKind::NoGroup: group(AchieveQuery::kNoGroup); break;
    case SideKind::Category: {
        if (!all_ || at < 0 || static_cast<size_t>(at) >= all_->all->categories.size()) return;
        const uint32_t g = all_->all->categories[static_cast<size_t>(at)].group;
        section(Section::Achievements);
        q.group = g == kNone ? AchieveQuery::kNoGroup : static_cast<int>(g);
        q.category = at;
        break;
    }
    case SideKind::Titles: section(Section::Titles); break;
    case SideKind::Masteries: section(Section::Masteries); break;
    case SideKind::Points: section(Section::Points); break;
    case SideKind::Region: q.region = at; break;
    }
    q.loose = q.loose && kind == SideKind::All;   // the filter is of all achievements
    query_ = std::move(q);
    list(Top);
}

void AchievementTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list(Top);
}

void AchievementTool::only_loose(bool on) {
    if (on == query_.loose) return;
    query_.loose = on;
    if (on) query_.section = Section::Achievements, query_.group = query_.category = query_.region = AchieveQuery::kAny;
    list(Top);
}

// ------------------------------------------------------------- the list --

std::string AchievementTool::shown(const achieve::Name& name) const {
    return name.text.empty() && naming_ ? "\xE2\x80\xA6" : achieve::shown_name(name);
}

Tool::Row AchievementTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const Achievements& a = *all_->all;
    const uint32_t at = view_.rows[i];
    const auto called = [&](const achieve::Name& n) { out.name = shown(n), out.faint = faint(n); };
    switch (view_.section) {
    case Section::Achievements: {
        const Achievement& x = a.list[at];
        called(all_->names.list[at]);
        out.about = std::to_string(x.id);
        if (const uint32_t p = x.points()) out.about += kDot + counted(p, "point", "points");
        if (x.daily()) out.about += std::string(kDot) + "daily";
        if (x.weekly()) out.about += std::string(kDot) + "weekly";
        if (x.has(Achievement::Hidden)) out.about += std::string(kDot) + "hidden";
        out.file = a.icon_of(x);
        break;
    }
    case Section::Titles: {
        const achieve::Title& t = a.titles[at];
        called(all_->names.titles[at]);
        out.about = std::to_string(t.id) + kDot + (t.givers.empty() ? "no achievement gives it" : counted(t.givers.size(), "achievement", "achievements"));
        break;
    }
    case Section::Masteries: {
        const achieve::Mastery& m = a.masteries[at];
        called(all_->names.masteries[at]);
        out.about = std::to_string(m.id) + kDot + counted(m.levels.size(), "level", "levels");
        if (m.region != kNone) out.about += kDot + shown(all_->names.regions[m.region]);
        if (!m.levels.empty()) out.file = m.levels.front().icon;
        break;
    }
    case Section::Points: {
        const achieve::MasteryPoint& p = a.points[at];
        out.name = "Mastery point " + std::to_string(p.id);
        out.about = all_->names.points[at].text;
        if (out.about.empty() && p.map) out.about = host_.map_name(p.map);
        if (out.about.empty() && !p.givers.empty()) out.about = all_->names.list[p.givers.front()].text;
        if (p.region != kNone) {
            out.about += (out.about.empty() ? "" : kDot) + shown(all_->names.regions[p.region]);
            out.file = a.regions[p.region].icon;
        }
        break;
    }
    }
    return out;
}

uint32_t AchievementTool::id_of(size_t row) const { return row < view_.rows.size() ? section_id(*all_->all, view_.section, view_.rows[row]) : 0; }

// ------------------------------------------------------------- pictures --

const Tool::Picture* AchievementTool::picture(uint32_t file, int side) {
    if (!file || !all_ || side <= 0) return nullptr;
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

void AchievementTool::next_pictures() {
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

void AchievementTool::pick(int row) {
    const bool there = row >= 0 && static_cast<size_t>(row) < view_.rows.size();
    picked_row_ = there ? row : -1;
    pick_spot(there ? Spot{view_.section, view_.rows[static_cast<size_t>(row)]} : Spot{});
}

void AchievementTool::pick_spot(Spot spot) {
    wait_.clear();
    if (spot == spot_) return emit(Detail);
    spot_ = spot;
    texts_.clear();
    ask_texts();
    show_picked();
    emit(Status);
}

/// Shows one of a list: in the row it has now, else with its own list at the left.
void AchievementTool::show(Section section, uint32_t at) {
    if (!all_ || at >= section_size(*all_->all, section)) return;
    const auto row_of = [&]() -> int {
        if (view_.section != section) return -1;
        const auto it = std::ranges::find(view_.rows, at);
        return it == view_.rows.end() ? -1 : static_cast<int>(it - view_.rows.begin());
    };
    if (row_of() < 0) {
        typed_.clear();
        query_ = {};
        query_.section = section;
        if (section == Section::Achievements)
            if (const auto& in = all_->all->list[at].categories; !in.empty()) {
                const uint32_t g = all_->all->categories[in.front()].group;
                query_.category = static_cast<int>(in.front());
                query_.group = g == kNone ? AchieveQuery::kNoGroup : static_cast<int>(g);
            }
        list();
    }
    pick(row_of());
    emit(Top);
}

namespace {
constexpr const char* kFavoriteKinds[kAchieveSections] = {favorite::kAchievement, favorite::kTitle, favorite::kMastery, favorite::kMasteryPoint};
} // namespace

std::optional<character::FavoriteThing> AchievementTool::picked_thing() const {
    if (!all_ || !spot_.any()) return std::nullopt;
    const Achievements& a = *all_->all;
    const uint32_t id = section_id(a, spot_.section, spot_.at);
    std::string name;
    switch (spot_.section) {
    case Section::Achievements: name = all_->names.list[spot_.at].text; break;
    case Section::Titles: name = all_->names.titles[spot_.at].text; break;
    case Section::Masteries: name = all_->names.masteries[spot_.at].text; break;
    case Section::Points:
        name = all_->names.points[spot_.at].text;
        if (name.empty()) name = picked_.title;
        break;
    }
    return favorite_thing(kFavoriteKinds[static_cast<size_t>(spot_.section)], favorite_id(id), std::move(name), picked_.file);
}

void AchievementTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (all_) list();
}

bool AchievementTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const auto* kind = std::ranges::find_if(kFavoriteKinds, [&](const char* k) { return want->first == k; });
    if (kind == std::end(kFavoriteKinds)) return false;
    const auto section = static_cast<Section>(kind - std::begin(kFavoriteKinds));
    for (uint32_t i = 0; i < section_size(*all_->all, section); ++i)
        if (section_id(*all_->all, section, i) == favorite_number(want->second)) return show(section, i), true;
    wait_.missing(*want);
    return false;
}

std::vector<uint32_t> AchievementTool::texts_of(const Spot& spot) const {
    std::vector<uint32_t> out;
    const Achievements& a = *all_->all;
    if (spot.section == Section::Achievements) {
        const Achievement& x = a.list[spot.at];
        out = {x.task_text, x.count_text, x.about_text, x.locked_text};
        for (const achieve::Step& s : x.steps) out.push_back(s.text);
    } else if (spot.section == Section::Masteries) {
        const achieve::Mastery& m = a.masteries[spot.at];
        out.push_back(m.need_text);
        for (const achieve::MasteryLevel& l : m.levels) out.insert(out.end(), {l.name_text, l.about_text, l.how_text});
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    std::erase(out, 0u);
    return out;
}

void AchievementTool::ask_texts() {
    ++text_gen_;
    asking_texts_ = false;
    if (!spot_.any() || !all_ || !host_.read_texts) return;
    std::vector<uint32_t> want = texts_of(spot_);
    if (want.empty()) return;
    asking_texts_ = true;
    impl_->worker.post(kTextJob, host_.dat_path(), [this, want = std::move(want), read = host_.read_texts, generation = text_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        std::vector<cmap::GameText> got;
        try {
            got = read(dat, want);
        } catch (const std::exception&) {   // the details stay without them
        }
        got.resize(want.size());
        return [this, want, got = std::move(got), generation] {
            if (generation != text_gen_) return;
            asking_texts_ = false;
            for (size_t i = 0; i < want.size(); ++i) texts_[want[i]] = got[i];
            show_picked();
        };
    });
}

std::string AchievementTool::text(uint32_t number, bool& locked) const {
    const auto it = number ? texts_.find(number) : texts_.end();
    if (it == texts_.end()) return {};
    locked = it->second.locked;
    return it->second.text;
}

const cschema::ContentObjectId* AchievementTool::place_of(const Spot& spot) const {
    if (!all_ || !spot.any()) return nullptr;
    const Achievements& a = *all_->all;
    switch (spot.section) {
    case Section::Achievements: return &a.list[spot.at].place;
    case Section::Titles: return &a.titles[spot.at].place;
    case Section::Masteries: return &a.masteries[spot.at].place;
    case Section::Points: return &a.points[spot.at].place;
    }
    return nullptr;
}

std::string AchievementTool::category_path(uint32_t category) const {
    const uint32_t g = all_->all->categories[category].group;
    return g == kNone ? "In no group" : shown(all_->names.groups[g]);
}

Tool::Tile AchievementTool::achievement_tile(uint32_t at) const {
    const Achievement& x = all_->all->list[at];
    Tile t;
    t.name = shown(all_->names.list[at]);
    t.faint = faint(all_->names.list[at]);
    t.sub = "Achievement " + std::to_string(x.id);
    t.file = all_->all->icon_of(x);
    t.go = Go::Achievement, t.at = at;
    return t;
}

Tool::Tile AchievementTool::thing_tile(uint32_t thing, uint32_t count) const {
    const Thing& x = all_->all->things[thing];
    if (x.kind == Thing::Kind::Achievement)
        if (const uint32_t at = all_->all->find(x.id); at != kNone) return achievement_tile(at);
    Tile t;
    const achieve::Name& name = all_->names.things[thing];
    t.name = shown(name);
    if (count > 1 && !t.name.empty()) t.name = format_count(count) + " \xC3\x97 " + t.name;
    t.faint = faint(name);
    t.sub = achieve::thing_word(x.kind);
    if (x.id) t.sub += " " + std::to_string(x.id);
    t.file = x.icon;
    if (!x.link().empty()) t.go = Go::Thing, t.at = thing;
    return t;
}

void AchievementTool::add_text(uint32_t number, Block::Kind kind, const Achievement& a, bool counts, const char* before) {
    bool locked = false;
    const std::string t = text(number, locked);
    if (!locked && !t.empty()) picked_.blocks.push_back({kind, before + achieve::fill_goal(t, a.goal(), counts), {}});
}

void AchievementTool::add_givers(const std::vector<uint32_t>& givers) {
    Block b{Block::Kind::Tiles, {}, {}};
    for (const uint32_t g : givers) b.tiles.push_back(achievement_tile(g));
    if (givers.empty()) return picked_.blocks.push_back({Block::Kind::Faint, "No achievement gives it.", {}});
    picked_.blocks.push_back({Block::Kind::Head, givers.size() == 1 ? "This achievement gives it" : "Any of these achievements gives it", {}});
    picked_.blocks.push_back(std::move(b));
}

/// A step is a thing to have, or words, or neither: then only its number is known.
void AchievementTool::add_steps(const Achievement& a) {
    if (a.steps.empty()) return;
    const bool things = std::ranges::any_of(a.steps, [](const achieve::Step& s) { return !s.things.empty(); });
    std::string head = things ? "What to get or do" : "Steps";
    head += kDot + (a.needed && a.needed < a.steps.size() ? format_count(a.needed) + " of " + format_count(a.steps.size()) + " will do" : format_count(a.steps.size()));
    picked_.blocks.push_back({Block::Kind::Head, head, {}});
    Block b{things ? Block::Kind::Tiles : Block::Kind::Rows, {}, {}};
    for (size_t i = 0; i < a.steps.size(); ++i) {
        const achieve::Step& s = a.steps[i];
        bool locked = false;
        const std::string words = text(s.text, locked);
        Tile t;
        if (!s.things.empty()) {
            t = thing_tile(s.things.front(), 1);
            if (s.things.size() > 1) t.sub += " or " + format_count(s.things.size() - 1) + " more";
            if (t.faint && !words.empty()) t.name = words, t.faint = false;
            else t.about = words;
        } else {
            t.name = !words.empty() ? words : locked ? "Locked (text " + std::to_string(s.text) + ")" : "Step " + std::to_string(i + 1);
            t.faint = words.empty();
        }
        b.tiles.push_back(std::move(t));
    }
    picked_.blocks.push_back(std::move(b));
}

void AchievementTool::show_achievement(uint32_t at) {
    const Achievements& a = *all_->all;
    const Achievement& x = a.list[at];
    Picked& p = picked_;
    p.title = shown(all_->names.list[at]);
    p.line = "Achievement " + std::to_string(x.id);
    if (const uint32_t n = x.points()) p.line += kDot + counted(n, "point", "points");
    if (x.daily()) p.line += std::string(kDot) + "daily";
    if (x.weekly()) p.line += std::string(kDot) + "weekly";
    if (x.repeats) p.line += std::string(kDot) + "can be done again" + (x.point_cap ? " for up to " + counted(x.point_cap, "point", "points") : "");
    p.file = a.icon_of(x);
    p.link = x.link();
    p.wiki = {WikiKind::Achievement, x.id, all_->names.list[at].text};
    if (x.has(Achievement::Hidden)) p.blocks.push_back({Block::Kind::Faint, "The game hides it until it is done.", {}});
    add_text(x.task_text, Block::Kind::Text, x, false);
    add_text(x.count_text, Block::Kind::Text, x, true);
    add_text(x.about_text, Block::Kind::Faint, x, false);
    add_text(x.locked_text, Block::Kind::Faint, x, false, "Before it is unlocked: ");
    size_t locked = 0;
    for (const uint32_t t : {x.task_text, x.count_text, x.about_text, x.locked_text}) {
        const auto it = t ? texts_.find(t) : texts_.end();
        locked += it != texts_.end() && it->second.locked;
    }
    if (locked) p.blocks.push_back({Block::Kind::Faint, locked == 1 ? "One of its texts is locked." : format_count(locked) + " of its texts are locked.", {}});

    if (!x.tiers.empty()) {
        p.blocks.push_back({Block::Kind::Head, x.tiers.size() == 1 ? "Goal" : "Tiers", {}});
        p.blocks.push_back({Block::Kind::Text, tier_lines(x.tiers, [&](const achieve::Gift& g) { return thing_tile(g.thing, g.count).name; }), {}});
    }
    Block gifts{Block::Kind::Tiles, {}, {}};
    if (x.gift) gifts.tiles.push_back(thing_tile(x.gift.thing, x.gift.count));
    for (const achieve::Tier& t : x.tiers)
        if (t.gift) {
            gifts.tiles.push_back(thing_tile(t.gift.thing, t.gift.count));
            gifts.tiles.back().sub = "at " + format_count(t.count);
        }
    if (x.daily_extra) {
        gifts.tiles.push_back(thing_tile(x.daily_extra.thing, 1));
        gifts.tiles.back().sub = "Daily bonus";
    }
    if (x.title != kNone) {
        const achieve::Name& n = all_->names.titles[x.title];
        gifts.tiles.push_back({shown(n), "Title", {}, 0, faint(n), Go::Title, x.title});
    }
    if (x.point != kNone) {
        const uint32_t r = a.points[x.point].region;
        gifts.tiles.push_back({"Mastery point", r == kNone ? std::string() : shown(all_->names.regions[r]), {}, r == kNone ? 0 : a.regions[r].icon, false, Go::Point, x.point});
    }
    if (x.coins) gifts.tiles.push_back({coins_text(x.coins), "Coins", {}, 0, false, Go::Nowhere, 0});
    if (!gifts.tiles.empty()) {
        p.blocks.push_back({Block::Kind::Head, "Rewards", {}});
        p.blocks.push_back(std::move(gifts));
    }
    add_steps(x);
    if (x.before != kNone) {
        p.blocks.push_back({Block::Kind::Head, "Do this one first", {}});
        p.blocks.push_back({Block::Kind::Tiles, {}, {achievement_tile(x.before)}});
    }
    if (x.categories.empty()) {
        p.blocks.push_back({Block::Kind::Faint, "It is not in any category.", {}});
    } else {
        p.blocks.push_back({Block::Kind::Head, x.categories.size() == 1 ? "Category" : "Categories", {}});
        Block in{Block::Kind::Rows, {}, {}};
        for (const uint32_t c : x.categories) {
            const achieve::Name& n = all_->names.categories[c];
            in.tiles.push_back({shown(n), category_path(c), {}, a.categories[c].icon, faint(n), Go::Category, c});
        }
        p.blocks.push_back(std::move(in));
    }
}

void AchievementTool::show_title(uint32_t at) {
    const achieve::Title& t = all_->all->titles[at];
    picked_.title = shown(all_->names.titles[at]);
    picked_.line = "Title " + std::to_string(t.id);
    picked_.wiki = {WikiKind::Title, t.id, all_->names.titles[at].text, t.givers.empty() ? 0 : all_->all->list[t.givers.front()].id};
    add_givers(t.givers);
}

void AchievementTool::show_mastery(uint32_t at) {
    const achieve::Mastery& m = all_->all->masteries[at];
    Picked& p = picked_;
    p.title = shown(all_->names.masteries[at]);
    p.line = "Mastery " + std::to_string(m.id);
    p.wiki = {WikiKind::Mastery, m.id, all_->names.masteries[at].text};
    if (m.region != kNone) p.line += kDot + shown(all_->names.regions[m.region]);
    if (!m.levels.empty()) p.file = m.levels.front().icon;
    static const Achievement none;
    add_text(m.need_text, Block::Kind::Text, none, false);
    if (m.levels.empty()) return p.blocks.push_back({Block::Kind::Faint, "It has no levels.", {}});
    p.blocks.push_back({Block::Kind::Head, "Levels", {}});
    Block b{Block::Kind::Rows, {}, {}};
    for (size_t i = 0; i < m.levels.size(); ++i) {
        const achieve::MasteryLevel& l = m.levels[i];
        bool locked = false, skip = false;
        Tile t;
        t.name = text(l.name_text, locked);
        t.faint = t.name.empty();
        if (t.name.empty()) t.name = locked ? "Locked (text " + std::to_string(l.name_text) + ")" : "Level " + std::to_string(i + 1);
        t.sub = counted(l.points, "point", "points") + kDot + format_count(l.experience) + " experience";
        t.about = text(l.about_text, skip);
        if (const std::string how = text(l.how_text, skip); !how.empty()) t.about += (t.about.empty() ? "" : "\n") + how;
        t.file = l.icon;
        b.tiles.push_back(std::move(t));
    }
    p.blocks.push_back(std::move(b));
}

void AchievementTool::show_point(uint32_t at) {
    const achieve::MasteryPoint& m = all_->all->points[at];
    Picked& p = picked_;
    p.title = "Mastery point " + std::to_string(m.id);
    if (m.region != kNone) {
        p.line = shown(all_->names.regions[m.region]);
        p.file = all_->all->regions[m.region].icon;
    }
    if (m.on_map) {
        std::string where = all_->names.points[at].text;
        if (const std::string map = m.map ? host_.map_name(m.map) : std::string(); !map.empty()) where += (where.empty() ? "" : ", ") + map;
        p.blocks.push_back({Block::Kind::Text, where.empty() ? "It has a place on a map." : "Its place: " + where, {}});
        p.can_map = m.map != 0;
    } else {
        p.blocks.push_back({Block::Kind::Faint, "It has no place on a map.", {}});
    }
    add_givers(m.givers);
}

void AchievementTool::show_picked() {
    const std::string wrong = std::move(picked_.wrong);
    picked_ = {};
    if (all_ && spot_.any()) {
        picked_.any = true;
        switch (spot_.section) {
        case Section::Achievements: show_achievement(spot_.at); break;
        case Section::Titles: show_title(spot_.at); break;
        case Section::Masteries: show_mastery(spot_.at); break;
        case Section::Points: show_point(spot_.at); break;
        }
        if (picked_.can_map) picked_.wrong = wrong;
    }
    emit(Detail);
}

void AchievementTool::go(size_t block, size_t tile) {
    if (block >= picked_.blocks.size() || tile >= picked_.blocks[block].tiles.size()) return;
    const Tile t = picked_.blocks[block].tiles[tile];   // a copy: what it shows takes the place of the blocks
    switch (t.go) {
    case Go::Nowhere: return;
    case Go::Thing: return host_.open_thing(all_->all->things[t.at]);
    case Go::Achievement: return show(Section::Achievements, t.at);
    case Go::Title: return show(Section::Titles, t.at);
    case Go::Point: return show(Section::Points, t.at);
    case Go::Category:
        typed_.clear(), query_.search = {};   // its own list, not what is left of it under a search
        return pick_side(SideKind::Category, static_cast<int>(t.at));
    }
}

void AchievementTool::open_object() {
    if (const auto* place = place_of(spot_)) host_.open_object(*place);
}

void AchievementTool::open_map() {
    if (!picked_.can_map) return;
    const achieve::MasteryPoint& p = all_->all->points[spot_.at];
    picked_.wrong = host_.open_map(p.map, p.pos) ? "" : "This map's file is not known yet. Try again in a moment.";
    emit(Detail);
}

// --------------------------------------------------------------- the rest --

void AchievementTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (const uint64_t maps = host_.maps_serial(); maps != maps_) {
        maps_ = maps;
        if (spot_.any() && spot_.section == Section::Points) show_picked();
    }
    if (all_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float AchievementTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string AchievementTool::status() const {
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    static constexpr std::pair<const char*, const char*> kWords[kAchieveSections] = {
        {"achievement", "achievements"}, {"title", "titles"}, {"mastery", "masteries"}, {"mastery point", "mastery points"}};
    const auto& [one, many] = kWords[static_cast<size_t>(view_.section)];
    std::string out = counted(view_.rows.size(), one, many);
    if (const size_t all = section_size(*all_->all, view_.section); view_.rows.size() != all) out += " of " + format_count(all);
    if (naming_) out += std::string(kDot) + "reading the names...";
    return out;
}

std::string AchievementTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink)
        return query_.search.link.ok ? "This link is not of an achievement, an item or a skin." : "This is not a chat link that can be read.";
    if (query_.search.by == By::Link)
        return query_.search.kind == chat::kAchievementLinks ? "No achievement has this link."
                                                             : query_.search.kind == chat::kItemLinks || query_.search.kind == chat::kSkinLinks
                                                                   ? "No achievement gives or needs this one."
                                                                   : "This link is not of an achievement, an item or a skin.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
