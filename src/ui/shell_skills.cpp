/// @file
/// @brief Tools > Skill preview behind the shell's window (castlemist/ui/shell_skills.h). The lists and the clock are
///        shell_skill_list.cpp; what the app gives is shell_skill_host.cpp.

#include "castlemist/ui/shell_skills.h"

#include "detail/app_state.h"
#include "detail/skill_poses.h"
#include "detail/tool_worker.h"

#include "castlemist/format/content_text_names.h"

#include <unordered_set>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <exception>
#include <future>

namespace castlemist::ui::shell {

namespace ch = castlemist::character;
namespace fx = castlemist::skillfx;
namespace rn = castlemist::render;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kIconTimer = 2;
constexpr UINT kWatchMs = 1000, kIconMs = 40;
constexpr int kListJob = 1, kIconJob = 2;
constexpr size_t kIconsWaiting = 64, kIconsAtOnce = 12;
constexpr double kLongestStep = 0.25;   // seconds between two ticks; more is a jump

std::string numbers_line(const fx::BookSkill& s) {
    std::string out;
    if (s.range > 0) out += "Range " + std::to_string(static_cast<int>(s.range + 0.5f)) + ". ";
    if (s.radius > 0) out += "Radius " + std::to_string(static_cast<int>(s.radius + 0.5f)) + ". ";
    if (s.recharge_ms >= 100) {
        char b[32];
        std::snprintf(b, sizeof b, "%g s", static_cast<double>(s.recharge_ms) / 1000);
        out += "Recharge " + std::string(b) + ". ";
    }
    if (!out.empty()) out.pop_back();
    return out;
}

std::string part_words(const fx::SkillPart& p, const fx::SkillItem& i) {
    namespace m = fx::moment;
    const std::string what = p.kind == 0 ? "Sound" : p.kind == 2 ? "Picture on the ground" : p.kind == 4 ? "Beam" : p.kind == 5 ? "Glow on the body"
                           : p.kind == 7 ? "Screen color" : p.kind == 8 ? "Camera shake" : p.kind == 9 ? "Push of the camera" : p.kind == 10 ? "Weapon streak" : "Effect";
    const int hand = fx::weapon_of(p.moment);
    if (p.shake) return what;
    if (p.kind == 5 && i.on == fx::On::Target) return "Glow on the target";
    if (p.kind == 5 && i.on == fx::On::Caster) return what;
    if (p.kind == 2) return what;
    if (i.on == fx::On::Projectile) return what + " of the shot";
    if (p.moment & (m::kHitTarget | m::kHitCritical)) return what + " of the hit";
    if (i.on == fx::On::Target) return what + " on the target";
    if (i.on == fx::On::Ground) return what + " on the ground";
    if (hand == 0) return what + " on the weapon";
    if (hand == 1) return what + " on the off hand's weapon";
    return what + " on the character";
}

std::string part_line(const fx::SkillPart& p, const fx::SkillItem& i) {
    return part_words(p, i) + (p.own_only ? " (only you)" : "");
}

} // namespace

struct SkillTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<bool>> cancel = std::make_shared<std::atomic<bool>>(false);
    ToolWorker worker;
    ~Impl() { *stop = true; *cancel = true; }
};

SkillTool::SkillTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

SkillTool::~SkillTool() {
    alive_.reset();
    sounds_.reset();
    stage_.reset();
}

void SkillTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void SkillTool::start() {
    refresh_who();
    if (host_.read_bar) kept_ = bar_from_text(host_.read_bar());
    bar_open_ = kept_.open;
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void SkillTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    *impl_->cancel = true;
    impl_->cancel = std::make_shared<std::atomic<bool>>(false);
    facts_.reset();
    counts_.clear();
    query_.filters.clear();
    scanning_ = comparing_ = false;
    second_ = 0;
    ++read_gen_, ++list_gen_;
    archive_ = host_.archive();
    sounds_.reset();
    stage_.reset();
    drawing_ = false;
    book_.reset();
    minds_.reset();
    page_ = {};
    bars_.reset();
    builds_.reset();
    bar_ = {};
    bar_texts_.clear();
    bar_begun_ = from_bar_ = false;
    bar_place_ = -1;
    list_.reset();
    rows_.clear();
    picked_row_ = -1;
    skill_ = creature_ = 0;
    detail_ = {};
    clock_.at = clock_.total = 0;
    icons_ = char_editor::RecentCache<Icon, uint64_t>{icons_.limit()};
    wanted_icons_.clear();
    shown_at_.clear();
    error_.clear();
    naming_ = false;
    if (host_.kept && host_.kept->book && host_.kept->archive == archive_) {
        const Kept& k = *host_.kept;
        reading_ = false;
        book_ = k.book, minds_ = k.minds, bars_ = k.bars, facts_ = k.facts, builds_ = k.builds;
        bar_texts_ = k.bar_texts;
        host_.prepare(impl_->worker.window());
        gather();
        return emit(~0u);
    }
    std::shared_ptr<ContentTreeSource> source = host_.source();
    reading_ = source != nullptr;
    if (!source) {
        error_ = "Open Gw2.dat first (File menu). The skills are read from it.";
        return emit(~0u);
    }
    host_.prepare(impl_->worker.window());
    emit(~0u);
    impl_->worker.run([this, source, generation = read_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        auto packs = std::make_shared<cntc::PackSet>();
        auto book = std::make_shared<fx::SkillBook>();
        std::string why;
        try {
            *packs = fx::read_content_packs([&](uint32_t file) { return source->read_pack(file); }, [&] { return stop->load(); });
            if (!*stop) *book = fx::read_skill_book(*packs);
        } catch (const std::exception& e) {
            why = std::string("The skills did not read: ") + e.what();
        }
        return [this, packs, book, why, generation, source] {
            if (generation != read_gen_) return;
            reading_ = false;
            error_ = !why.empty() ? why : book->skills.empty() ? "This archive has no skills." : "";
            if (error_.empty()) {
                book_ = book;
                read_rest(packs, source->texts);
            }
            gather();   // the list needs no more than the book
            emit(Rows | Status | Detail);
        };
    });
}

// What the creatures do and the skill bars, which the list does not wait for. The facts are read after them.
void SkillTool::read_rest(std::shared_ptr<cntc::PackSet> packs, cmap::TextSource source) {
    scanning_ = true;
    impl_->worker.run([this, packs = std::move(packs), source = std::move(source), generation = read_gen_, cancel = impl_->cancel]() mutable -> ToolWorker::Done {
        auto minds = std::make_shared<fx::CreatureMinds>();
        auto bars = std::make_shared<fx::SkillBars>();
        auto texts = std::make_shared<std::unordered_map<uint32_t, std::string>>();
        auto builds = std::make_shared<BuildTool::Data>();
        std::vector<std::shared_ptr<const cntc::Pack>> shared;
        std::string why;
        try {
            if (!*cancel) {
                auto beside = std::async(std::launch::async, [&] { *minds = fx::read_creature_minds(*packs); });
                *bars = fx::read_skill_bars(*packs);
                beside.get();
            }
            cmap::GameTexts names(source);
            const auto keep = [&](uint32_t id) {
                if (cmap::GameText t = names.read(id); id && !t.locked && !t.text.empty()) texts->emplace(id, std::move(t.text));
            };
            for (const auto& s : bars->specs) keep(s.name);
            for (const auto& p : bars->pets) keep(p.name);
            for (const auto& [boon, text] : bars->boon_names) keep(text);
            for (auto& pack : packs->packs) shared.push_back(std::make_shared<const cntc::Pack>(std::move(pack)));
            if (!*cancel) builds->book = build::read_build_book(shared);
            if (!*cancel) builds->names = build::read_names(builds->book, names);
        } catch (const std::exception& e) {
            why = std::string("The skill bars did not read: ") + e.what();
        }
        return [this, minds, bars, texts, builds, why, generation, cancel, shared = std::move(shared), source = std::move(source)]() mutable {
            if (generation != read_gen_ || *cancel) return;
            scanning_ = false;
            if (!why.empty()) {
                error_ = why;
                return emit(Rows | Status);
            }
            minds_ = minds;
            bars_ = bars;
            bar_texts_ = std::move(*texts);
            builds_ = builds;
            scan(std::move(shared), std::move(source));
            if (page_) build_page();
            build_bar();
            emit(Rows | Status | Detail | (page_ ? unsigned(Page) : 0u));
        };
    });
}

// Reuse the preview's packs. Only the finished table stays when this worker returns.
void SkillTool::scan(std::vector<std::shared_ptr<const cntc::Pack>> packs, cmap::TextSource texts) {
    scanning_ = true;
    impl_->worker.run([this, packs = std::move(packs), texts = std::move(texts), timing = host_.timing ? host_.timing() : nullptr,
                       generation = read_gen_, cancel = impl_->cancel]() mutable -> ToolWorker::Done {
        auto facts = std::make_shared<skills::Table>();
        try {
            const auto times = timing && !*cancel ? timing() : skills::Times{};
            if (!*cancel) {
                tooltip::Tooltips tips(std::move(packs), 0, std::move(texts), cmap::GameTexts::kKeepAll);
                *facts = skills::read(tips, times, [&] { return cancel->load(); });
            }
        } catch (const std::exception&) {
            // A bad pack must not take the preview away.
        }
        return [this, facts, generation, cancel] {
            if (generation != read_gen_ || *cancel) return;
            scanning_ = false;
            if (facts->empty()) error_ = "Could not read the facts. You can still search by name.";
            else {
                facts_ = facts;
                if (host_.kept) *host_.kept = {archive_, book_, minds_, bars_, bar_texts_, facts_, builds_};
                gather();
            }
            emit(Rows | Status);
        };
    });
}

void SkillTool::stop_scan() {
    *impl_->cancel = true;
    scanning_ = false;
    error_ = "Reading facts stopped. Reopen this window to try again.";
    emit(Rows | Status);
}

const skills::Skill* SkillTool::facts(uint32_t id) const {
    if (!facts_) return nullptr;
    const auto it = facts_->find(id);
    return it == facts_->end() ? nullptr : &it->second;
}

std::string SkillTool::title(uint32_t id) const {
    std::string name = host_.name(kSkillType, id);
    if (name.empty()) {
        if (const auto* s = facts(id)) return s->name;
        return "Skill " + std::to_string(id);
    }
    return name + "  #" + std::to_string(id);
}

void SkillTool::compare(bool on) {
    comparing_ = on && facts(skill_);
    second_ = 0;
    if (comparing_) play(false);
    list();
    emit(Detail);
}

// The names, on a worker.
void SkillTool::gather() {
    if (!book_ || naming_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    map_was_ready_ = host_.map_ready();
    // The professions are the content map's: held while the worker asks for them.
    std::shared_ptr<void> guard = map_was_ready_ && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->worker.run([this, book = book_, name = host_.name, professions = map_was_ready_ ? host_.professions : nullptr, guard,
                       facts = facts_, generation = read_gen_]() mutable -> ToolWorker::Done {
        auto list = std::make_shared<SkillList>(list_skills(*book, name, professions));
        if (facts) {
            list->facts = facts;
            std::map<std::string, uint32_t> weapons;
            for (const auto& w : skill_weapons()) weapons.emplace(lower_text(w.name), 1u << w.type);
            // A skill can have facts even without a preview or a readable name.
            std::unordered_set<uint32_t> have;
            for (const auto& e : list->entries)
                if (!e.creature) have.insert(e.skill);
            const size_t start = list->entries.size();
            for (const auto& [id, s] : *facts) {
                if (have.contains(id) || s.tags.empty()) continue;
                SkillEntry e;
                e.skill = id;
                e.facts_only = true;
                e.name = name(kSkillType, id);
                if (e.name.empty()) e.name = s.name;
                e.key = lower_text(e.name);
                if (professions) e.professions = professions(id);
                for (const auto& tag : s.tags) {
                    for (int p = 1; p <= 9; ++p)
                        if (tag == skill_profession(p)) e.professions |= static_cast<uint16_t>(1u << (p - 1));
                    if (const auto it = weapons.find(lower_text(tag)); it != weapons.end()) e.weapons |= it->second;
                }
                e.about = "Skill " + std::to_string(id);
                list->entries.push_back(std::move(e));
            }
            std::sort(list->entries.begin() + static_cast<std::ptrdiff_t>(start), list->entries.end(),
                      [](const auto& a, const auto& b) { return a.skill < b.skill; });
        }
        guard.reset();
        return [this, list, generation] {
            if (generation != read_gen_) return;
            naming_ = false;
            if (list->facts != facts_) return gather();
            list_ = list;
            this->list();
            if (page_) build_page();
            show_waiting();
            build_bar();
            if (stage_wanted_) open_stage();   // asked for before the names were there
        };
    });
    emit(Status);
}

void SkillTool::list() {
    ++list_gen_;
    if (!list_) return emit(Status);
    impl_->worker.post(kListJob, "", [this, list = list_, q = query_, generation = list_gen_](Gw2Dat*) -> ToolWorker::Done {
        uint32_t id = 0;
        auto rows = std::make_shared<std::vector<uint32_t>>(find_skills(*list, q, &id));
        Counts counts;
        if (list->facts) {
            // Count every choice a filter would reveal, including skills without a preview.
            const bool extra = q.filters.empty() && q.typed.empty();
            const auto all = extra ? find_skills(*list, q, nullptr, true) : std::vector<uint32_t>();
            for (const auto row : extra ? all : *rows) {
                const auto it = list->facts->find(list->entries[row].skill);
                if (it == list->facts->end()) continue;
                const auto& s = it->second;
                for (size_t i = 0; i < s.tags.size(); ++i) {
                    auto& count = counts[s.tags[i]];
                    count.first = s.groups[i];
                    ++count.second;
                }
            }
        }
        return [this, rows, id, generation, typed = q.typed, counts = std::move(counts)]() mutable {
            if (generation != list_gen_) return;
            counts_ = std::move(counts);
            rows_ = std::move(*rows);
            shown_at_.clear();
            picked_row_ = -1;
            for (size_t i = 0; i < rows_.size() && picked_row_ < 0; ++i)
                if (const SkillEntry& e = list_->entries[rows_[i]]; e.skill == (comparing_ ? second_ : skill_) && (comparing_ || e.creature == creature_)) picked_row_ = static_cast<int>(i);
            emit(Rows | Status);
            if (std::exchange(reveal_, false) && picked_row_ >= 0) emit(Reveal);
            // A pasted link shows its skill at once, one with a locked name too.
            if (id && typed.find('&') != std::string::npos && (comparing_ ? second_ : skill_) != id) pick_skill(id);
        };
    });
}

void SkillTool::search(SkillQuery query) {
    if (query == query_) return;
    wait_.clear();
    query_ = std::move(query);
    emit(Top);
    list();
}

SkillTool::Row SkillTool::row(size_t at) const {
    if (!list_ || at >= rows_.size()) return {};
    const SkillEntry& e = list_->entries[rows_[at]];
    return {e.name, e.about, e.skill, e.creature};
}

const SkillTool::Icon* SkillTool::icon(size_t at, int side) {
    if (!list_ || at >= rows_.size()) return nullptr;
    const uint32_t skill = list_->entries[rows_[at]].skill;
    shown_at_[skill] = at;
    return want_icon(skill, side);
}

const SkillTool::Icon* SkillTool::want_icon(uint32_t key, int side) {
    const uint64_t sized = sized_key(key, side);
    if (const Icon* there = icons_.find(sized)) return there;
    const bool file = !(key & kSkinIcon) && key & (kFileIcon | kBackIcon);
    if (!file && !host_.map_ready()) return nullptr;
    std::vector<uint32_t> files = file ? std::vector{key & ~(kFileIcon | kBackIcon)} : key & kSkinIcon ? char_editor::icon_order(host_.files(cmap::CONTENT_TYPE_SKIN, key & ~kSkinIcon)) : host_.files(kSkillType, key);
    if (files.empty()) return nullptr;
    std::erase_if(wanted_icons_, [&](const auto& w) { return w.first == sized; });
    wanted_icons_.emplace_back(sized, std::move(files));
    if (wanted_icons_.size() > kIconsWaiting) wanted_icons_.erase(wanted_icons_.begin());
    if (!decoding_ && !icon_timer_) {
        icon_timer_ = true;
        impl_->worker.set_timer(kIconTimer, kIconMs);
    }
    return nullptr;
}

void SkillTool::next_icons() {
    icon_timer_ = false;
    if (decoding_ || wanted_icons_.empty()) return;
    // The newest first: they are what is on show.
    const size_t n = std::min(kIconsAtOnce, wanted_icons_.size());
    std::vector<std::pair<uint64_t, std::vector<uint32_t>>> now(wanted_icons_.end() - static_cast<std::ptrdiff_t>(n), wanted_icons_.end());
    wanted_icons_.resize(wanted_icons_.size() - n);
    decoding_ = true;
    impl_->worker.post(kIconJob, host_.dat_path(), [this, now = std::move(now), read = host_.read_icon, draw = host_.build_picture, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto icons = std::make_shared<std::vector<std::pair<uint64_t, Icon>>>();
        for (const auto& [key, files] : now) {
            const uint32_t skill = file_of_key(key);
            Icon icon;
            try {
                if (skill & kSkinIcon || !(skill & (kFileIcon | kBackIcon))) icon = read(dat, files, side_of_key(key));
                else if (draw) icon = draw(dat, files.front(), side_of_key(key));
            } catch (const std::exception&) {   // it stays without a picture
            }
            icons->emplace_back(key, std::move(icon));
        }
        return [this, icons, generation] {
            decoding_ = false;
            if (generation == read_gen_)
                for (auto& [key, icon] : *icons) {
                    icons_.put(key, std::move(icon));
                    if (const auto at = shown_at_.find(file_of_key(key)); at != shown_at_.end() && on_row) on_row(at->second);
                }
            // A row on show asks again while its picture is made.
            std::erase_if(wanted_icons_, [this](const auto& w) { return icons_.find(w.first) != nullptr; });
            if (bar_open_ && generation == read_gen_) emit(Bar);
            next_icons();
        };
    });
}

void SkillTool::timer(UINT_PTR id) {
    if (id == kIconTimer) return next_icons();
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (!book_ || reading_ || naming_) return;
    const bool ready = host_.map_ready();
    if (host_.names_epoch() != epoch_ || (ready && !map_was_ready_)) gather();
}

// ------------------------------------------------------- the skill picked --

void SkillTool::pick(int row) {
    if (!list_ || row < 0 || static_cast<size_t>(row) >= rows_.size()) return;
    const SkillEntry& e = list_->entries[rows_[static_cast<size_t>(row)]];
    picked_row_ = row;
    wait_.clear();
    pick_skill(e.skill, e.creature);
}

std::optional<character::FavoriteThing> SkillTool::picked_thing() const {
    if (!skill_ || is_own_show(skill_)) return std::nullopt;
    const std::vector<uint32_t> files = host_.files && host_.map_ready() ? host_.files(kSkillType, skill_) : std::vector<uint32_t>();
    return favorite_thing(favorite::kSkill, favorite_id(skill_), detail_.name, files.empty() ? 0 : files.front());
}

void SkillTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    show_waiting();
}

void SkillTool::show_waiting() {
    if (!list_) return;
    const auto want = wait_.take();
    if (!want) return;
    const uint32_t id = favorite_number(want->second);
    // The player's row of it before a creature's.
    const SkillEntry* found = nullptr;
    for (const SkillEntry& e : list_->entries)
        if (e.skill == id && (!found || (found->creature && !e.creature))) found = &e;
    if (!found) {
        wait_.missing(*want);
        return emit(Status);
    }
    const uint32_t at = static_cast<uint32_t>(found - list_->entries.data());
    if (comparing_) compare(false);
    if (page_) close_creature();   // the list is what shows it
    if (bar_open_) close_bar(false);
    const auto row = std::ranges::find(rows_, at);
    picked_row_ = row == rows_.end() ? -1 : static_cast<int>(row - rows_.begin());
    pick_skill(found->skill, found->creature);
    if (picked_row_ >= 0) return emit(Reveal);
    // One with facts alone is only listed under its number.
    SkillQuery all;
    if (found->facts_only) all.typed = std::to_string(id);
    reveal_ = true;
    if (all == query_) return list();
    query_ = std::move(all);
    emit(Top);
    list();
}

void SkillTool::pick_skill(uint32_t skill, uint32_t creature) {
    if (comparing_) {
        second_ = skill;
        return emit(Rows | Detail);
    }
    if (picked_row_ >= 0 && list_) {
        const SkillEntry& e = list_->entries[rows_[static_cast<size_t>(picked_row_)]];
        if (e.skill != skill || e.creature != creature) picked_row_ = -1;
    }
    if (skill == skill_ && creature == creature_ && stage_ && !from_bar_) {
        if (is_own_show(skill) && stage_->state().ready) replay();
        return emit(Rows);
    }
    skill_ = skill;
    creature_ = creature;
    from_bar_ = false;
    open_stage();
    emit(Rows);
}

// ------------------------------------------------------ a creature's page --

void SkillTool::build_page() {
    const uint32_t id = page_.creature;
    const fx::CreatureMind* who = minds_ ? minds_->find(id) : nullptr;
    if (!who || !book_) {
        page_ = {.creature = id, .name = host_.name(kCreatureType, id)};
        if (page_.name.empty()) page_.name = "Creature " + std::to_string(id);
        if (minds_) page_.acts = behaviour_words(nullptr, 0);
        return;
    }
    page_ = creature_page(*who, *minds_, *book_, page_rank_ < 0 ? who->rank : page_rank_, host_.name);
    page_stage_ = std::clamp(page_stage_, 0, std::max(0, static_cast<int>(page_.stages.size()) - 1));
}

void SkillTool::open_creature(uint32_t creature, uint32_t skill) {
    if (!creature) return close_creature();
    if (comparing_) compare(false);
    if (bar_open_) close_bar(false);
    if (page_.creature != creature) {
        page_ = {.creature = creature};
        page_rank_ = -1;
        page_stage_ = 0;
    }
    build_page();
    emit(Page);
    if (skill) pick_skill(skill, creature);
}

void SkillTool::close_creature() {
    page_ = {};
    dirty_ = true;
    if (is_own_show(skill_)) end_own_show();
    emit(Page);
}

// What only a creature's page or the skill bar can play ends with it.
void SkillTool::end_own_show() {
    skill_ = creature_ = 0;
    stage_wanted_ = false;
    detail_ = {};
    clock_.at = clock_.total = 0;
    clock_.playing = false;
    sounds_.reset();
    stage_.reset();
    drawing_ = false;
    emit(Detail | Stage | Clock | Status);
}

int SkillTool::page_row() const {
    if (!page_ || page_.creature != creature_) return -1;
    uint32_t now = skill_;
    if (fighting()) {
        const auto s = show();
        const int n = s ? s->cast_at(clock_.at) : -1;
        if (n < 0 || s->step_at(clock_.at)) return -1;
        now = s->casts[static_cast<size_t>(n)].line.skill;
    }
    for (size_t i = 0; i < page_.skills.size(); ++i)
        if (page_.skills[i].skill == now) return static_cast<int>(i);
    return -1;
}

void SkillTool::play_page_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= page_.skills.size()) return;
    const uint32_t skill = page_.skills[static_cast<size_t>(row)].skill;
    if (skill == skill_ && creature_ == page_.creature && stage().ready) return replay();
    pick_skill(skill, page_.creature);
}

void SkillTool::replay() {
    seek(0);
    play(true);
}

void SkillTool::watch_fight(bool on) {
    if (!page_) return;
    if (!on) {
        seek(0);
        return play(false);
    }
    if (fighting() && stage().ready) return play(true);
    pick_skill(kFightShow, page_.creature);
}

void SkillTool::set_fight_rank(int rank) {
    if (!page_ || rank == page_.rank) return;
    page_rank_ = rank;
    build_page();
    if (fighting()) open_stage();
    emit(Page);
}

void SkillTool::set_fight_stage(int stage) {
    if (stage == page_stage_) return;
    page_stage_ = stage;
    if (fighting()) open_stage();
    emit(Page);
}

void SkillTool::next_skill() {
    const auto s = show();
    if (!s || s->casts.empty()) return;
    const auto next = std::ranges::find_if(s->casts, [&](const auto& c) { return c.begin > clock_.at + 1e-3; });
    seek(next != s->casts.end() ? next->begin : s->casts.front().begin);
    play(true);
}

std::string SkillTool::fight_now() const {
    const auto s = fighting() ? show() : nullptr;
    if (!s) return {};
    if (const fx::SkillStep* step = s->step_at(clock_.at)) {
        switch (step->kind) {
            case fx::SkillStep::Run: return "Runs closer";
            case fx::SkillStep::Walk: return "Walks closer";
            case fx::SkillStep::Turn: return "Turns to the golem";
            case fx::SkillStep::Stand: return {};
        }
    }
    const int row = page_row();
    return row >= 0 ? page_.skills[static_cast<size_t>(row)].name : std::string();
}

void SkillTool::set_home_rings(bool on) {
    if (on == home_rings_) return;
    home_rings_ = on;
    pitch_ = on ? 0.6f : kPitch;   // flat on the ground they are not seen from the side
    zoom_ = 1;
    view_.away = 0;
    dirty_ = true;
    emit(Page | Clock);
}

float SkillTool::followed(double seconds) const {
    const auto s = show();
    if (!s || s->steps.empty()) return 0.f;
    // The middle of a moment before and after, so that a leap does not jerk the picture.
    constexpr int kParts = 6;
    float sum = 0;
    for (int i = -kParts; i <= kParts; ++i) sum += s->travelled(std::clamp(seconds + i * 0.1, 0.0, s->total));
    return sum / (2 * kParts + 1);
}

std::vector<std::string> SkillTool::who_names() const {
    std::vector<std::string> out;
    for (const Who& w : people_) out.push_back(w.label);
    out.push_back("A plain human");
    return out;
}

void SkillTool::refresh_who() {
    const size_t at = static_cast<size_t>(who_);
    const std::string was = at < people_.size() ? people_[at].label : "";
    const bool plain = who_ > 0 && at == people_.size();
    people_ = host_.characters ? host_.characters() : std::vector<Who>();
    who_ = plain ? static_cast<int>(people_.size()) : 0;
    for (size_t i = 0; !was.empty() && i < people_.size(); ++i)
        if (people_[i].label == was) who_ = static_cast<int>(i);
    emit(Options);
}

bool SkillTool::who_changed() const {
    if (!host_.characters) return false;
    const std::vector<Who> now = host_.characters();
    return !std::ranges::equal(now, people_, [](const Who& a, const Who& b) { return a.label == b.label; });
}

void SkillTool::set_who(int who) {
    who_ = std::clamp(who, 0, static_cast<int>(people_.size()));
    emit(Options);
    if (skill_) open_stage();
}

void SkillTool::set_whole_chain(bool on) {
    if (on == whole_chain_) return;
    whole_chain_ = on;
    emit(Options);
    if (skill_ && book_ && book_->chain_of(skill_).size() > 1) open_stage();
}

void SkillTool::set_foe(bool on) {
    if (on == foe_) return;
    foe_ = on;
    emit(Options);
    if (has_two_sides() || stage().loading) open_stage();   // one that loads may turn out to have them
}

bool SkillTool::has_two_sides() const {
    const auto s = show();
    return s && std::ranges::any_of(s->casts, [](const auto& c) { return c.line.two_sides; });
}

void SkillTool::set_critical(bool on) {
    if (on == critical_) return;
    critical_ = on;
    emit(Options);
    if (has_critical() || stage().loading) open_stage();
}

bool SkillTool::has_critical() const {
    const auto s = show();
    return s && std::ranges::any_of(s->casts, [](const auto& c) {
        return c.line.two_hits && std::ranges::any_of(c.line.items, [](const fx::SkillItem& i) { return i.on == fx::On::Target; });
    });
}

void SkillTool::set_rings(bool on) {
    rings_ = on;
    dirty_ = true;
    emit(Options | Clock);
}

bool SkillTool::has_rings() const {
    const auto s = show();
    return s && std::ranges::any_of(s->casts, [](const auto& c) { return c.line.aim.any; });
}

void SkillTool::set_shake(bool on) {
    shake_ = on;
    dirty_ = true;
    emit(Options | Clock);
}

bool SkillTool::has_shake() const {
    const auto s = show();
    return s && std::ranges::any_of(s->casts, [&](const auto& c) {
        return std::ranges::any_of(c.line.items, [&](const fx::SkillItem& i) {
            const auto& shake = c.line.parts[static_cast<size_t>(i.part)].shake;
            return shake && (!foe_ || shake->everybody);
        });
    });
}

void SkillTool::set_plain_race(const std::string& race) {
    if (race == plain_race_) return;
    plain_race_ = race;
    if (skill_) open_stage();
}

StageOrder SkillTool::order_for(uint32_t skill, uint32_t creature) {
    StageOrder o;
    o.book = book_;
    o.foe = foe_;
    o.critical = critical_;
    o.skills = whole_chain_ && !creature ? book_->chain_of(skill) : std::vector<uint32_t>{skill};
    Who w;
    if (creature) {
        w = host_.creature(creature);
        plays_ = w.label;
        o.caster = std::move(w.caster);
        const fx::CreatureMind* mind = minds_ ? minds_->find(creature) : nullptr;
        if (!mind) return o;
        if (mind->size > 0) o.caster.size = mind->size;
        if (skill == kFightShow) {
            const fx::Mind* list = minds_->mind_of(*mind);
            o.fight = fx::FightOrder{.who = *mind, .mind = list ? *list : fx::Mind{}, .rank = page_rank_ < 0 ? mind->rank : page_rank_, .stage = page_stage_ - 1};
            o.skills.clear();
            for (const fx::MindSkill& s : o.fight->mind.skills)
                if (std::ranges::find(o.skills, s.skill) == o.skills.end()) o.skills.push_back(s.skill);
            if (o.skills.empty()) o.skills = mind->weapon;
        } else if (is_own_show(skill)) {
            if (const fx::MindShow* s = minds_->show(skill == kHideShow ? mind->hides : mind->appears)) o.own.push_back(fx::as_skill(*s, skill));
        }
        return o;
    }
    refresh_who();   // as it is now: it may wear something else by now
    w = static_cast<size_t>(who_) < people_.size() ? people_[static_cast<size_t>(who_)] : host_.plain_character(plain_race_);
    plays_ = w.label;
    if (from_bar_) return bar_order(std::move(w));
    SkillHands hands = hands_for(*book_, skill, query_.who);
    // The character's own weapon where it fits, else a plain one.
    const auto own = [&](std::initializer_list<const char*> slots, int type) -> std::optional<ch::ManifestPiece> {
        for (const char* slot : slots)
            for (const ch::ManifestPiece& p : w.caster.manifest.pieces)
                if (p.slot == slot && !p.file_ids.empty())
                    if (const int t = host_.weapon_type(p.skin_id); t >= 0 && (type < 0 || t == type)) return p;
        return std::nullopt;
    };
    if (hands.main >= 0) {
        o.main = own({"WeaponA1", "WeaponB1", "WeaponA2", "WeaponB2", "WeaponAquaticA", "WeaponAquaticB"}, hands.main);
        if (!o.main) o.main = host_.weapon(static_cast<uint8_t>(hands.main));
    }
    o.main_left = hands.main == 2 || hands.main == 3;
    if (hands.off >= 0) {
        o.off = own({"WeaponA2", "WeaponB2", "WeaponA1", "WeaponB1"}, hands.off);
        if (!o.off) o.off = host_.weapon(static_cast<uint8_t>(hands.off));
    }
    if (hands.main < 0) {   // the free hand holds what the character has there
        const auto mine = own({"WeaponA1"}, -1);
        const SkillWeapon* kind = mine ? skill_weapon(static_cast<uint8_t>(host_.weapon_type(mine->skin_id))) : nullptr;
        if (kind && (hands.off < 0 || !kind->two_handed)) {
            o.main = mine;
            if (hands.off < 0) {
                hands.stance = kind->stance;
                o.main_left = kind->type == 2 || kind->type == 3;
                if (!kind->two_handed) o.off = own({"WeaponA2"}, -1);
            }
        }
    }
    o.stance = hands.stance;
    // The weapon the skill belongs to; the free hand may hold one too.
    o.skin = o.main && !(hands.main < 0 && hands.off >= 0) ? o.main->skin_id : o.off ? o.off->skin_id : 0;
    o.caster = std::move(w.caster);
    return o;
}

void SkillTool::open_stage() {
    stage_wanted_ = skill_ != 0;
    if (!skill_ || !book_ || !list_) return;
    detail_ = {};
    detail_.any = true;
    skill_name_ = skill_ == kFiveShow ? "All five weapon skills" : skill_ == kStandShow ? (bar_play_.form ? host_.name(kSkillType, bar_play_.form) : "No kit or form") : is_own_show(skill_) ? page_.name : host_.name(kSkillType, skill_);
    if (skill_name_.empty()) skill_name_ = "Skill " + std::to_string(skill_);
    detail_.name = skill_name_;
    if (!is_own_show(skill_) && !book_->find(skill_)) {
        stage_wanted_ = false;
        stage_.reset();
        sounds_.reset();
        clock_.at = clock_.total = 0;
        detail_.notes = {"This skill is not in the archive."};
        return emit(Detail | Stage | Clock);
    }
    if (!host_.map_ready()) return emit(Detail | Status);   // the clothes are the content map's: gather() comes back here
    stage_wanted_ = false;
    StageOrder o = order_for(skill_, creature_);
    chain_ = o.fight ? std::vector<uint32_t>{skill_} : o.skills;
    if (!stage_) {
        SkillStage::Env env;
        env.dat_path = host_.dat_path();
        env.hold_map = host_.hold_map;
        env.post = host_.post;
        env.changed = [this] { stage_changed(); };
        env.picture = [this](StagePicture p) {
            drawing_ = false;
            if (on_picture && !p.rgba.empty()) on_picture(std::move(p));
            if (dirty_) emit(Clock);
        };
        stage_ = std::make_unique<SkillStage>(std::move(env));
        stage_->set_look(look_);
    }
    if (!sounds_ && host_.sounds.open) sounds_ = std::make_unique<SkillSounds>(host_.sounds);
    if (sounds_) sounds_->stop();
    clock_.at = clock_.total = 0;
    was_ready_ = drawing_ = false;
    stage_->open(std::move(o));
    show_detail();
    emit(Detail | Stage | Clock | Status);
}

void SkillTool::stage_changed() {
    if (!stage_) return;
    const SkillStageState& s = stage_->state();
    if (s.ready && !was_ready_) {
        was_ready_ = true;
        clock_.total = stage_->show()->total;
        clock_.at = 0;
        clock_.playing = !comparing_;
        wall_ = 0;
        if (sounds_) sounds_->set_show(stage_->show(), 0, effect_body_clips(stage_->effect_clips()));
        show_detail();
        emit(Detail | Clock);
    }
    if (s.content != content_) content_ = s.content, dirty_ = true;
    if (!s.ready) drawing_ = false;
    emit(Stage | Status);
}

// A fight, or how it hides and appears.
void SkillTool::show_own_detail() {
    detail_ = {};
    detail_.any = true;
    detail_.name = skill_name_;
    detail_.who = plays_;
    if (skill_ == kFiveShow) {
        detail_.about = "One after the other. A long one is cut short.";
        const auto five = stage_ ? stage_->show() : nullptr;
        if (!five) return;
        if (!stage_->state().left_out.empty()) detail_.notes.push_back(stage_->state().left_out);
        for (const fx::SkillNote n : five->notes) detail_.notes.push_back(fx::skill_note_text(n));
        for (size_t c = 0; c < five->casts.size(); ++c) {
            Part one;
            one.at = five->casts[c].begin;
            one.time = skill_seconds(one.at);
            const std::string n = host_.name(kSkillType, five->casts[c].line.skill);
            one.what = n.empty() ? "Skill " + std::to_string(five->casts[c].line.skill) : n;
            one.shown = true;
            one.hit = static_cast<int>(c);
            detail_.parts.push_back(std::move(one));
        }
        return;
    }
    if (skill_ == kStandShow) {
        detail_.about = bar_play_.form ? "How the character looks with it on." : "The weapons are back.";
        if (bar_play_.form) detail_.wiki = {WikiKind::Skill, bar_play_.form, host_.name(kSkillType, bar_play_.form)};
        if (const std::string note = hands_note(); !note.empty()) detail_.notes.push_back(note);
        if (stage_ && !stage_->state().left_out.empty()) detail_.notes.push_back(stage_->state().left_out);
        return;
    }
    detail_.wiki = {WikiKind::Creature, creature_, host_.name(kCreatureType, creature_)};
    const bool fight = skill_ == kFightShow;
    detail_.about = fight ? "It fights the training golem." : skill_ == kHideShow ? "How it hides." : "How it appears.";
    if (fight) detail_.notes.push_back("In the game the server picks the skills. This is our best guess from the files.");
    const auto show = stage_ ? stage_->show() : nullptr;
    if (!show) return;
    if (!stage_->state().left_out.empty()) detail_.notes.push_back(stage_->state().left_out);
    if (fight) {
        detail_.notes.push_back("How long it waits between skills and how fast it turns are ours. A long wait is cut short.");
        if (std::ranges::find(show->notes, fx::SkillNote::Distance) != show->notes.end())
            detail_.notes.push_back("Some skills move it. How far is up to the server, so the way here is a guess.");
        for (size_t c = 0; c < show->casts.size(); ++c) {
            Part one;
            one.at = show->casts[c].begin;
            one.time = skill_seconds(one.at);
            const uint32_t id = show->casts[c].line.skill;
            const auto row = std::ranges::find(page_.skills, id, &CreaturePageRow::skill);
            one.what = row != page_.skills.end() ? row->name : "Skill " + std::to_string(id);
            one.shown = true;
            one.hit = static_cast<int>(c);
            detail_.parts.push_back(std::move(one));
        }
        return;
    }
    const fx::CreatureMind* who = minds_ ? minds_->find(creature_) : nullptr;
    const fx::MindShow* own = who ? minds_->show(skill_ == kHideShow ? who->hides : who->appears) : nullptr;
    if (own && own->dissolves) detail_.notes.push_back("In the game its body fades too. That is not shown.");
    if (!show->casts.empty() && show->casts.back().end > show->total + 1e-6) detail_.notes.push_back("In the game it stays like this until something happens. Here it is cut short.");
    for (const fx::SkillNote n : show->notes)
        detail_.notes.push_back(n == fx::SkillNote::NoSequence || n == fx::SkillNote::NothingToSee ? "It has no animation for this in the files. It is just there, or gone." : fx::skill_note_text(n));
}

void SkillTool::show_detail() {
    if (is_own_show(skill_)) return show_own_detail();
    const fx::BookSkill* s = book_ ? book_->find(skill_) : nullptr;
    if (!s) return;
    detail_ = {};
    detail_.any = true;
    detail_.name = skill_name_;
    detail_.wiki = {WikiKind::Skill, skill_, host_.name(kSkillType, skill_)};
    detail_.who = plays_;
    if (picked_row_ >= 0) {
        detail_.about = row(static_cast<size_t>(picked_row_)).about;
    } else if (list_) {
        for (const SkillEntry& e : list_->entries)
            if (e.skill == skill_ && e.creature == creature_) detail_.about = e.about;
    }
    if (const std::string line = numbers_line(*s); !line.empty()) detail_.about += (detail_.about.empty() ? "" : ". ") + line;
    if (chain_.size() > 1)
        for (const uint32_t id : chain_) {
            const std::string n = host_.name(kSkillType, id);
            detail_.chain.push_back(n.empty() ? "Skill " + std::to_string(id) : n);
        }
    const auto show = stage_ ? stage_->show() : nullptr;
    if (!show) return;
    if (from_bar_ && bar_play_.water) detail_.notes.push_back("In the game this is done under water. Here it is done on land.");
    const std::string hands = hands_note();
    if (!hands.empty()) detail_.notes.push_back(hands);
    const bool held = from_bar_ && bar_play_.form;
    for (const fx::BookSlot* slot : book_->slots_of(skill_))
        if (held) break;
        else if (slot->weapon == 17 || slot->weapon == 18) {
            detail_.notes.push_back("This skill needs a kit or a bundle in the hands. It is not shown.");
            break;
        }
    if (!stage_->state().left_out.empty()) detail_.notes.push_back(stage_->state().left_out);
    for (const fx::SkillNote n : show->notes) detail_.notes.push_back(fx::skill_note_text(n));
    for (size_t c = 0; c < show->casts.size(); ++c)
        for (const fx::SkillItem& i : show->casts[c].line.items) {
            if (i.begin < 0) continue;   // of the kit or form that is on
            const fx::SkillPart& p = show->casts[c].line.parts[static_cast<size_t>(i.part)];
            Part one;
            one.at = show->casts[c].begin + i.begin;
            one.time = skill_seconds(one.at);
            one.what = part_line(p, i);
            one.model = p.model;
            one.shown = stage_draws(p) || p.kind == 0 || p.picture || p.shake || fx::glows(p);
            one.hit = static_cast<int>(c);
            detail_.parts.push_back(std::move(one));
        }
    std::ranges::stable_sort(detail_.parts, [](const Part& a, const Part& b) { return a.at < b.at; });
}

void SkillTool::open_part(size_t at) {
    if (at < detail_.parts.size() && detail_.parts[at].model && host_.open_file) host_.open_file(detail_.parts[at].model);
}

void SkillTool::open_skill_object() {
    const fx::BookSkill* s = book_ ? book_->find(skill_) : nullptr;
    if (s && host_.open_object) host_.open_object(s->pack, s->offset);
}

// ------------------------------------------------------------- playing --

void SkillTool::play(bool on) {
    if (on && clock_.at >= clock_.total) clock_.at = 0;
    clock_.playing = on && clock_.total > 0;
    if (!on && sounds_) sounds_->stop();
    emit(Clock);
}

void SkillTool::to_start() { seek(0); }

void SkillTool::seek(double seconds) {
    clock_.at = std::clamp(std::isfinite(seconds) ? seconds : 0.0, 0.0, clock_.total);
    if (sounds_) sounds_->stop();
    dirty_ = true;
    emit(Clock);
}

void SkillTool::set_speed(float speed) {
    clock_.speed = std::clamp(speed, 0.05f, 4.0f);
    emit(Clock);
}

void SkillTool::set_loop(bool on) {
    clock_.loop = on;
    emit(Clock);
}

void SkillTool::set_sound(bool on) {
    sound_on_ = on;
    if (!on && sounds_) sounds_->stop();
    emit(Options);
}

void SkillTool::set_volume(int volume) {
    if (host_.set_volume) host_.set_volume(std::clamp(volume, 0, 100));
    emit(Options);
}

bool SkillTool::tick(double dt) {
    if (!stage_ || !stage_->state().ready) return false;
    // A long stall (a menu, a drag of the window) does not skip a piece.
    dt = std::clamp(dt, 0.0, kLongestStep);
    wall_ += dt;
    if (clock_.playing) {
        const double from = clock_.at;
        const bool again = clock_.step(dt);
        if (sounds_ && sound_on_) {
            sounds_->set_volume(static_cast<float>(volume()) / 100.0f);
            sounds_->passed(again || from <= 0 ? -1.0 : from, clock_.at);   // the first step counts what is at 0 too
        }
        dirty_ = true;
        emit(Clock);
    }
    draw();
    return clock_.playing || (dirty_ && !drawing_ && width_ > 7 && height_ > 7);
}

void SkillTool::resize(int width, int height) {
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    dirty_ = true;
    emit(Clock);
}

void SkillTool::turn(float dyaw, float dpitch) {
    if (view_.away <= 0) extra_yaw_ += dyaw;   // not set up yet
    yaw_ = std::remainder(yaw_ + dyaw, 6.2831853f);
    pitch_ = std::clamp(pitch_ + dpitch, -0.1f, 1.45f);
    dirty_ = true;
    emit(Clock);
}

void SkillTool::zoom(float factor) {
    zoom_ = std::clamp(zoom_ * factor, 0.12f, 6.0f);
    dirty_ = true;
    emit(Clock);
}

void SkillTool::reset_camera() {
    view_ = {.aim = {}, .away = 0};
    extra_yaw_ = 0;
    pitch_ = kPitch;
    zoom_ = 1;
    dirty_ = true;
    emit(Clock);
}

const SkillStageState& SkillTool::stage() const {
    static const SkillStageState none;
    return stage_ ? stage_->state() : none;
}

void SkillTool::set_look(rn::WorldShading look) {
    look_ = look;
    if (stage_) stage_->set_look(look);
    dirty_ = true;
    emit(Stage);
}

void SkillTool::draw() {
    if (!dirty_ || drawing_ || !stage_ || !stage_->state().ready || width_ < 8 || height_ < 8) return;
    const auto show = stage_->show();
    const float tall = stage_->state().height;
    StageShot s;
    s.time = std::min(clock_.at, clock_.total);
    s.clock = wall_;
    s.width = width_;
    s.height = height_;
    const float aspect = static_cast<float>(width_) / static_cast<float>(height_);
    // Set up for this skill and this size of picture; turning goes round it. Who only stands there is seen from the front.
    const float side = skill_ == kStandShow ? -0.95f : stage_first_yaw(show->distance);
    if (view_.away <= 0 || view_distance_ != show->distance || view_tall_ != tall || view_aspect_ != aspect) {
        const bool first = view_.away <= 0 || view_distance_ != show->distance;
        view_distance_ = show->distance, view_tall_ = tall, view_aspect_ = aspect;
        if (first) yaw_ = side + extra_yaw_;
        extra_yaw_ = 0;
        view_ = stage_view(side, kPitch, show->distance, tall, stage_->state().dummy_height, aspect, stage_->state().reach);
    }
    if (!show->steps.empty()) {   // the picture comes nearer as the two do
        const float gone = followed(s.time);
        view_ = stage_view(stage_first_yaw(show->distance), kPitch, show->distance - gone, tall, stage_->state().dummy_height, aspect, stage_->state().reach);
        view_.aim[1] -= gone;
    }
    if (home_rings_ && page_ && page_.creature == creature_) {
        s.sees = page_.sees, s.home = page_.home;
        view_ = stage_view_of_rings(view_, std::max(s.sees, s.home));
    }
    s.rings = rings_;
    s.camera = stage_camera(yaw_, pitch_, view_, zoom_);
    if (shake_) s.shake = std::max(1.f, view_.away * zoom_);
    dirty_ = false;
    drawing_ = true;
    stage_->want(s);
}

std::string SkillTool::status() const {
    if (reading_) return "Reading the skills...";
    if (naming_ && !list_) return "Reading the names...";
    if (stage_wanted_ && !host_.map_ready()) return "Reading what the character wears...";
    if (stage().loading) return stage().phase + "...";
    if (!wait_.gone().empty()) return wait_.gone();
    return error_;
}

std::string SkillTool::empty_text() const {
    if (!rows_.empty()) return {};
    if (scanning_) return "Still reading the skill facts…";
    if (!book_ && !error_.empty()) return error_;
    if (!list_) return "Reading the skills...";
    if (query_.who == SkillQuery::Creatures && query_.typed.empty()) return "No creature with a name has a skill here.";
    return "No skill fits. Try other words, or look in all skills.";
}

} // namespace castlemist::ui::shell
