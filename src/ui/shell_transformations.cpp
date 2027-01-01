/// @file
/// @brief Tools > Transformations behind the shell's window (castlemist/ui/shell_transformations.h).

#include "castlemist/ui/shell_transformations.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>

#include "castlemist/format/content_type_names.h"
#include "castlemist/ui/shell_collectibles.h"

namespace castlemist::ui::shell {

using transform::BarSkill;
using transform::Cause;
using transform::Named;
using transform::Names;
using transform::Transformation;
using Cat = transform::Kind;        // the shell has a Kind and a Name of its own
using OpenName = transform::Name;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kWaiting = 400;   // what scrolled away meanwhile is let go of
constexpr size_t kIconsAtOnce = 24;
constexpr int kModelJob = 1, kPictureJob = 2;   // the pictures have a worker of their own
constexpr size_t kMostCauses = 12, kMostOthers = 40;
constexpr uint32_t kOfModel = 0x80000000u;      // a picture's key: of a model file, else of an icon file
constexpr uint32_t kOfDressed = 0x40000000u;    // or of a character that is put together, by the transformation's number

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string key_text(uint8_t key) { return key == 0 ? "" : key == 10 ? "0" : std::to_string(key); }

/// "Novelty 38", "Skill 10550": the type's own word and the number.
std::string number_text(const Named& n) {
    const char* word = nullptr;
    switch (n.type) {
    case 35: word = "Item"; break;
    case 67: word = "Creature"; break;
    case 298: word = "Mount"; break;
    case 302: word = "Mount skin"; break;
    case 410: word = "Novelty"; break;
    default: break;
    }
    return (word ? std::string(word) : cschema::content_type_label(n.type)) + " " + std::to_string(n.id);
}

std::string cause_text(const Cause& c, const Names& names) {
    if (!c.rule.empty()) return c.rule;
    const OpenName own = names.of(c.what);
    if (own.text.empty() && c.item)
        if (const OpenName item = names.of(c.item); !item.text.empty()) return item.text;
    return !own.text.empty() ? own.text : own.locked ? transform::shown_name(own) : "number " + std::to_string(c.what.id);
}

/// "1.5", "2", "0.25".
std::string size_text(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(v));
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s;
}

/// The icon that stands for one without a model.
uint32_t own_icon(const Transformation& t) {
    for (const Cause& c : t.causes)
        if (c.what.icon) return c.what.icon;
        else if (c.item.icon) return c.item.icon;
    if (!t.buff_common && t.buff.icon) return t.buff.icon;
    for (const transform::WornItem& w : t.worn)
        if (w.item.icon) return w.item.icon;
    for (const transform::Named& h : t.hints)
        if (h.icon) return h.icon;
    for (const BarSkill& s : t.skills)
        if (s.skill.icon) return s.skill.icon;
    for (const transform::Named& w : t.weapons)
        if (w.icon) return w.icon;
    return 0;
}

} // namespace

// ---------------------------------------------------------------- pure --

std::shared_ptr<const NamedTransformations> name_transformations(std::shared_ptr<const transform::Transformations> all, Names names) {
    auto out = std::make_shared<NamedTransformations>();
    out->all = std::move(all);
    out->names = std::move(names);
    const auto& list = out->list();
    out->titles.reserve(list.size());
    out->keys.reserve(list.size());
    for (const Transformation& t : list) {
        out->titles.push_back(out->names.of(t));
        std::string key = out->titles.back().text;
        const auto add = [&](const Named& n) {
            if (const OpenName name = out->names.of(n); !name.text.empty()) key += "\n" + name.text;
        };
        add(t.creature);
        key += "\n" + out->names.of_buff(t);
        for (const BarSkill& s : t.skills) add(s.skill);
        for (const Cause& c : t.causes) add(c.what), add(c.item), key += "\n" + c.rule;
        for (const transform::WornItem& w : t.worn) add(w.item);
        out->keys.push_back(lower_text(key));
    }
    return out;
}

uint8_t listed_kinds(const Transformation& t) {
    const uint8_t kinds = t.kinds | t.folder_kinds;
    return kinds ? kinds : static_cast<uint8_t>(1u << static_cast<int>(Cat::Unknown));
}

std::string cause_line(const Transformation& t, const Names& names) {
    if (!t.causes.empty()) {
        // One that has an open name says more than a number.
        const auto best = std::ranges::find_if(t.causes, [&](const Cause& c) {
            return !c.rule.empty() || !names.of(c.what).text.empty() || !names.of(c.item).text.empty();
        });
        const Cause& c = best == t.causes.end() ? t.causes.front() : *best;
        std::string out = std::string(transform::kind_name(c.kind)) + ": " + cause_text(c, names);
        if (t.causes.size() > 1) out += " and " + std::to_string(t.causes.size() - 1) + " more";
        return out;
    }
    for (const Cat kind : {Cat::Item, Cat::Story})
        if (t.has(kind)) return std::string(transform::kind_name(kind)) + ", by its folder";
    return "Not known what starts it";
}

std::vector<TransformationLine> transformation_lines(const Transformation& t, const Names& names) {
    using Look = TransformationLine::Look;
    std::vector<TransformationLine> out;
    const auto head = [&](const char* text) { out.push_back({Look::Head, {}, 0, text, {}, false}); };
    const auto text = [&](std::string s) { out.push_back({Look::Text, {}, 0, std::move(s), {}, false}); };
    const auto thing = [&](const Named& n, std::string note, std::string key = {}) {
        const OpenName name = names.of(n);
        out.push_back({Look::Thing, std::move(key), n.icon, transform::shown_name(name), std::move(note), name.text.empty()});
    };

    if (t.creature) {
        head("Turns into");
        std::string note = number_text(t.creature);
        if (t.body) note += " \xC2\xB7 model file " + std::to_string(t.body);
        if (t.size != 1) note += " \xC2\xB7 " + size_text(t.size) + " times the model's size";
        thing(t.creature, note);
    }
    if (!t.worn.empty()) {
        head("Wears instead of your armor");
        for (const transform::WornItem& w : t.worn) thing(w.item, number_text(w.item));
    }

    head("Skills on its bar");
    if (t.skills.empty()) text("The files name no skills for it.");
    // A music instrument: what lies in the hand gives those keys, and the game's servers put it there.
    const auto on_keys = [&](int from, int to) {
        return std::ranges::any_of(t.skills, [&](const BarSkill& s) { return s.key >= from && s.key <= to; });
    };
    if (on_keys(6, 10) && !on_keys(1, 5)) text("The files do not say what is on keys 1 to 5.");
    size_t others = 0;
    for (const BarSkill& s : t.skills) {
        if ((s.other || !s.key) && ++others > kMostOthers) continue;
        thing(s.skill, number_text(s.skill) + (s.other ? " \xC2\xB7 at times on this key" : s.key ? "" : " \xC2\xB7 on no key of its own"), key_text(s.key));
    }
    if (others > kMostOthers) text("And " + std::to_string(others - kMostOthers) + " more.");

    head("What starts it");
    for (size_t i = 0; i < t.causes.size() && i < kMostCauses; ++i) {
        const Cause& c = t.causes[i];
        std::string note = c.rule.empty() ? number_text(c.what) : "The game's own settings";
        if (c.item) note += " \xC2\xB7 from item " + std::to_string(c.item.id);
        if (c.skill) note += " \xC2\xB7 through skill " + std::to_string(c.skill);
        const bool faint = c.rule.empty() && names.of(c.what).text.empty() && names.of(c.item).text.empty();
        out.push_back({Look::Thing, {}, c.what.icon ? c.what.icon : c.item.icon, cause_text(c, names), std::move(note), faint});
    }
    if (t.causes.size() > kMostCauses) text("And " + std::to_string(t.causes.size() - kMostCauses) + " more.");
    if (t.causes.empty()) {
        if (t.has(Cat::Item)) text("The files do not say. Its folder is one for items.");
        else if (t.has(Cat::Story)) text("The files do not say. Its folder is one for maps, events or the story.");
        else text("The files do not say. The game's servers start it.");
    }
    if (!t.hints.empty()) {
        head("Also name its effect");
        for (const Named& h : t.hints) thing(h, number_text(h));
        text("They may start it, or only check for it.");
    }

    head("More");
    if (const std::string buff = names.of_buff(t); !buff.empty()) text("Effect: " + buff + " (skill " + std::to_string(t.buff.id) + ")");
    std::string held;
    for (const Named& w : t.weapons)
        if (const OpenName n = names.of(w); !n.text.empty() && held.find(n.text) == std::string::npos) held += (held.empty() ? "Holds: " : ", ") + n.text;
    if (!held.empty()) text(held);
    if (t.stats) text("It changes your main stats.");
    if (t.camera) text("It moves the camera.");
    text("Folder: " + (t.folder.empty() ? std::string("none") : t.folder));
    return out;
}

TransformationView view_transformations(const NamedTransformations& all, const TransformationQuery& q) {
    using By = LinkSearch::By;
    TransformationView out;
    if (q.search.by == By::OtherLink) return out;
    const auto linked = [&](const Transformation& t) {
        const uint32_t type = q.search.kind == chat::kItemLinks ? 35u : q.search.kind == chat::kSkillLinks ? 64u : 0u;
        const auto is = [&](const Named& n) { return type && n.type == type && n.id == q.search.id; };
        return std::ranges::any_of(t.causes, [&](const Cause& c) { return is(c.what) || is(c.item); }) ||
               std::ranges::any_of(t.skills, [&](const BarSkill& s) { return is(s.skill); }) || std::ranges::any_of(t.hints, is) ||
               std::ranges::any_of(t.worn, [&](const transform::WornItem& w) { return is(w.item); });
    };
    const auto exact = [&](const Transformation& t) { return t.number == q.search.id; };
    const auto found = [&](size_t i) {
        const Transformation& t = all.list()[i];
        if (q.with_model && !t.has_model()) return false;
        if (q.search.by == By::Link) return linked(t);
        if (q.search.by == By::Id && exact(t)) return true;
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return all.keys[i].find(w) != std::string::npos; });
    };
    for (size_t i = 0; i < all.list().size(); ++i) {
        if (!found(i)) continue;
        const Transformation& t = all.list()[i];
        // Its own number shows it, empty or not.
        if (!q.empty_ones && t.empty() && !(q.search.by == By::Id && exact(t))) {
            ++out.hidden;
            continue;
        }
        const uint8_t kinds = listed_kinds(t);
        ++out.all;
        for (size_t k = 0; k < transform::kKinds; ++k) out.kinds[k] += kinds >> k & 1;
        // A pasted link shows what it is of, whatever is picked at the left.
        if (q.kind < 0 || (kinds >> q.kind & 1) || q.search.by == By::Link) out.rows.push_back(static_cast<uint32_t>(i));
    }
    // Open names first, then the rest by number; the number itself before names with it in them.
    std::ranges::stable_partition(out.rows, [&](uint32_t i) { return !all.titles[i].text.empty(); });
    if (q.search.by == By::Id) std::ranges::stable_partition(out.rows, [&](uint32_t i) { return exact(all.list()[i]); });
    return out;
}

// ---------------------------------------------------------------- tool --

struct TransformationTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the model picked, and the timers
    ToolWorker pictures;   ///< the list's pictures, so a model never waits for them
    ~Impl() { *stop = true; }
};

const std::vector<std::string>& TransformationTool::bodies() { return CollectibleTool::bodies(); }

TransformationTool::TransformationTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

TransformationTool::~TransformationTool() = default;

void TransformationTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void TransformationTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void TransformationTool::attach(HWND top) {
    if (!surface_) surface_ = ModelSurface::create(top);
    if (surface_ && model_) play();
    emit(View);
}

void TransformationTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_;
    archive_ = host_.archive();
    all_.reset();
    view_ = {};
    pictures_ = char_editor::RecentCache<Picture, uint64_t>{kPicturesKept};
    icons_ = char_editor::RecentCache<Picture, uint64_t>{kIconsKept};
    wanted_.clear();
    error_.clear();
    reading_ = naming_ = false;
    open_row(-1);
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The list is read from it.";
        return emit(Rows | Side | Status);
    }
    host_.prepare(impl_->worker.window());
    reading_ = true;
    packs_total_ = source_->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(Rows | Side | Status);
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<transform::Transformations>();
        std::shared_ptr<const NamedTransformations> bare;
        try {
            *got = transform::load_transformations([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
                                                   [&] { return stop->load(); });
            bare = name_transformations(got, {});
        } catch (const std::exception& e) {
            got->list.clear();
            got->error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, bare, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.list = ms;
            error_ = got->error;
            if (got->list.empty()) return emit(Rows | Side | Status);
            all_ = bare;
            name();   // before the list: it shows no "No name" until the names are read
            list();
        };
    });
}

void TransformationTool::name() {
    if (!all_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, list = all_->all, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedTransformations> named;
        try {
            named = name_transformations(list, transform::read_names(list->list, source->texts, known, [&] { return stop->load(); }));
        } catch (const std::exception&) {   // the numbers stay
        }
        return [this, named, generation, ms = now_ms() - t] {
            if (generation != name_gen_) return;
            naming_ = false;
            times_.names = ms;
            if (named) all_ = named;
            this->list();
        };
    });
}

void TransformationTool::list() {
    if (!all_) return emit(Rows | Side | Status);
    if (show_waiting()) return;
    view_ = view_transformations(*all_, query_);
    const auto at = picked_at_ < 0 ? view_.rows.end() : std::ranges::find(view_.rows, static_cast<uint32_t>(picked_at_));
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status);
    if (query_.search.by == LinkSearch::By::Link && !view_.rows.empty() && picked_row_ < 0) return open_row(0);
    show_picked();
}

std::vector<TransformationTool::SideRow> TransformationTool::side() const {
    std::vector<SideRow> out;
    out.push_back({-1, "Everything", view_.all, query_.kind < 0});
    for (size_t k = 0; k < transform::kKinds; ++k)
        out.push_back({static_cast<int>(k), transform::kind_name(static_cast<Cat>(k)), view_.kinds[k], query_.kind == static_cast<int>(k)});
    return out;
}

void TransformationTool::pick_side(int kind) {
    if (kind == query_.kind) return;
    query_.kind = kind;
    list();
}

void TransformationTool::search(const std::string& typed) {
    wait_.clear();
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list();
}

void TransformationTool::only_with_model(bool on) {
    if (on == query_.with_model) return;
    query_.with_model = on;
    list();
}

void TransformationTool::show_empty_ones(bool on) {
    if (on == query_.empty_ones) return;
    query_.empty_ones = on;
    list();
}

TransformationTool::Row TransformationTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const Transformation& t = all_->list()[view_.rows[i]];
    const OpenName& n = all_->titles[view_.rows[i]];
    out.number = std::to_string(t.number);
    out.locked = n.text.empty();
    if (!(out.locked && naming_)) out.name = transform::shown_name(n);
    out.cause = naming_ ? std::string() : cause_line(t, all_->names);
    for (const BarSkill& s : t.skills)
        if (s.key && !s.other) out.skills.push_back({key_text(s.key), transform::shown_name(all_->names.of(s.skill)), s.skill.icon});
    return out;
}

const Transformation* TransformationTool::at(size_t row) const { return row < view_.rows.size() ? &all_->list()[view_.rows[row]] : nullptr; }

// ------------------------------------------------------------- pictures --

const TransformationTool::Picture* TransformationTool::wanted(char_editor::RecentCache<Picture, uint64_t>& cache, const Want& want) {
    if (const Picture* there = cache.find(want.key)) return there;
    std::erase_if(wanted_, [&](const Want& w) { return w.key == want.key && w.small == want.small; });
    wanted_.push_back(want);
    if (wanted_.size() > kWaiting) wanted_.erase(wanted_.begin());
    if (!drawing_ && !picture_timer_) {
        picture_timer_ = true;
        impl_->worker.set_timer(kPictureTimer, kPictureMs);
    }
    return nullptr;
}

const TransformationTool::Picture* TransformationTool::picture(size_t row, int side) {
    static const Picture none;
    const Transformation* t = at(row);
    if (!t) return nullptr;
    const uint32_t icon = own_icon(*t);
    if (t->body) return wanted(pictures_, {sized_key(kOfModel | t->body, side), icon, t->body, false});
    if (icon) return wanted(pictures_, {sized_key(icon, side), icon, 0, false});
    return t->has_model() ? wanted(pictures_, {sized_key(kOfDressed | t->number, side), 0, 0, false, view_.rows[row]}) : &none;
}

const TransformationTool::Picture* TransformationTool::icon(uint32_t file, int side) {
    static const Picture none;
    return file ? wanted(icons_, {sized_key(file, side), file, 0, true}) : &none;
}

void TransformationTool::next_pictures() {
    picture_timer_ = false;
    if (drawing_ || wanted_.empty()) return;
    // The newest first: they are what is on show. Icons before models, which take far longer, and those
    // before characters that are put together, which take longest and wait for the content map.
    std::vector<Want> now;
    const auto take = [&](int kind, size_t most) {
        for (size_t k = wanted_.size(); k-- > 0 && now.size() < most;) {
            if ((wanted_[k].dressed >= 0 ? 2 : wanted_[k].body ? 1 : 0) != kind) continue;
            now.push_back(wanted_[k]);
            wanted_.erase(wanted_.begin() + static_cast<std::ptrdiff_t>(k));
        }
    };
    take(0, kIconsAtOnce);
    if (now.empty()) take(1, 1);
    Ask ask;
    std::shared_ptr<void> hold;
    if (now.empty() && host_.map_ready()) {
        take(2, 1);
        if (!now.empty()) {
            ask = {all_->list()[static_cast<size_t>(now.front().dressed)], 0, true};
            if (host_.hold_map) hold = host_.hold_map();
        }
    }
    if (now.empty()) return;   // the timer asks again once the map is there
    drawing_ = true;
    impl_->pictures.post(kPictureJob, host_.dat_path(), [this, now = std::move(now), icon = host_.picture, drawn = host_.drawn, dressed = host_.dressed,
                                                         ask = std::move(ask), hold = std::move(hold), generation = read_gen_](Gw2Dat* dat) mutable -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<Want, Picture>>>();
        for (const Want& w : now) {
            Picture p;
            try {
                const int side = side_of_key(w.key);
                if (w.body) p = drawn(dat, w.body, side);
                if (w.dressed >= 0) p = dressed(dat, ask, side);
                if (p.px.empty() && w.icon) p = icon(dat, w.icon, side);
            } catch (const std::exception&) {   // it stays without a picture
            }
            out->emplace_back(w, std::move(p));
        }
        hold.reset();
        return [this, out, generation] {
            drawing_ = false;
            if (generation == read_gen_) {
                for (auto& [w, p] : *out) (w.small ? icons_ : pictures_).put(w.key, std::move(p));
                emit(Pictures);
            }
            if (!drawing_) next_pictures();
        };
    });
}

// ------------------------------------------------------------- the picked --

void TransformationTool::pick(int row) {
    wait_.clear();
    open_row(row);
}

void TransformationTool::open_row(int row) {
    const int64_t at = row >= 0 && static_cast<size_t>(row) < view_.rows.size() ? int64_t{view_.rows[static_cast<size_t>(row)]} : -1;
    picked_row_ = at < 0 ? -1 : row;
    if (at == picked_at_ && at >= 0) return emit(Detail);
    picked_at_ = at;
    show_picked();
    load_model();
}

std::optional<character::FavoriteThing> TransformationTool::picked_thing() const {
    if (picked_at_ < 0 || !all_) return std::nullopt;
    const Transformation& t = all_->list()[static_cast<size_t>(picked_at_)];
    const uint32_t icon = own_icon(t);
    return favorite_thing(favorite::kTransformation, favorite_id(t.number), all_->titles[static_cast<size_t>(picked_at_)].text, icon ? icon : t.body);
}

void TransformationTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (all_) list();
}

bool TransformationTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const auto it = std::ranges::find(all_->list(), favorite_number(want->second), &Transformation::number);
    if (it == all_->list().end()) return wait_.missing(*want), false;
    const auto at = static_cast<uint32_t>(it - all_->list().begin());
    const auto view = [&] { view_ = view_transformations(*all_, query_); };
    view();
    if (!std::ranges::count(view_.rows, at)) {
        typed_.clear();
        query_ = {};
        view();
    }
    if (!std::ranges::count(view_.rows, at)) {   // one of those without anything in them
        query_.empty_ones = true;
        view();
    }
    open_row(static_cast<int>(std::ranges::find(view_.rows, at) - view_.rows.begin()));
    emit(Rows | Side | Status | Top);
    return true;
}

/// The item that starts it, else the skill, else the effect it stands for.
static WikiThing starts_it(const Transformation& t) {
    WikiThing skill;
    for (const transform::Cause& c : t.causes) {
        for (const transform::Named& n : {c.item, c.what})
            if (const WikiKind k = wiki_kind_of(n.type); k == WikiKind::Item) return {k, n.id, {}};
        if (skill.kind != WikiKind::None) continue;
        if (wiki_kind_of(c.what.type) == WikiKind::Skill) skill = {WikiKind::Skill, c.what.id, {}};
        else if (c.skill) skill = {WikiKind::Skill, c.skill, {}};
    }
    if (skill.kind == WikiKind::None && t.buff && !t.buff_common) skill = {wiki_kind_of(t.buff.type), t.buff.id, {}};
    return skill;
}

void TransformationTool::show_picked() {
    picked_ = {};
    if (picked_at_ < 0 || !all_) return emit(Detail);
    const Transformation& t = all_->list()[static_cast<size_t>(picked_at_)];
    const OpenName& n = all_->titles[static_cast<size_t>(picked_at_)];
    Picked& p = picked_;
    p.any = true;
    p.title = n.text.empty() && naming_ ? std::string() : transform::shown_name(n);
    p.line = "Transformation " + std::to_string(t.number);
    if (!naming_) p.lines = transformation_lines(t, all_->names);
    p.worn = !t.body && t.look.empty() && !t.worn.empty();
    p.can_open = t.body || model_;
    p.wiki = starts_it(t);
    emit(Detail);
}

void TransformationTool::set_body(int body) {
    if (body == body_ || body < 0 || static_cast<size_t>(body) >= bodies().size()) return;
    body_ = body;
    emit(Detail);
    if (picked_.worn) load_model();
}

void TransformationTool::load_model() {
    const unsigned generation = ++model_gen_;
    loading_model_ = false;
    waits_for_map_ = false;
    model_.reset();
    idle_ = -1;
    view_note_.clear();
    if (surface_) surface_->set_model(nullptr);
    if (picked_at_ < 0) return emit(View | Status);
    const Transformation& t = all_->list()[static_cast<size_t>(picked_at_)];
    if (!t.has_model()) {
        view_note_ = "The files name no creature and no armor for it, so there is nothing to show in 3D.";
        return emit(View | Status);
    }
    const bool map = host_.map_ready();
    if (!map && !t.body) {
        waits_for_map_ = true;
        view_note_ = "This one is put together with the content map, which is still being read.";
        return emit(View | Status);
    }
    Ask ask{t, body_, map};
    loading_model_ = true;
    emit(View | Status);
    std::shared_ptr<void> hold = map && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->worker.post(kModelJob, host_.dat_path(),
                       [this, ask = std::move(ask), load = host_.model, generation, hold = std::move(hold)](Gw2Dat* dat) mutable -> ToolWorker::Done {
        const double t0 = now_ms();
        auto got = std::make_shared<Answer>();
        try {
            *got = load(dat, ask);
        } catch (const std::exception& e) {
            got->model.reset();
            got->note = std::string("The model did not load: ") + e.what();
        }
        hold.reset();
        return [this, got, generation, ms = now_ms() - t0] {
            if (generation != model_gen_) return;
            loading_model_ = false;
            times_.model = ms;
            model_ = got->model;
            view_note_ = got->note;
            idle_ = got->clip;
            lo_ = got->lo;
            hi_ = got->hi;
            if (!model_ && view_note_.empty()) view_note_ = "The model did not load.";
            play();
            show_picked();
            emit(View | Status);
        };
    });
}

/// Puts the model on show in the game's look, with its idle clip.
void TransformationTool::play() {
    if (!surface_) return;
    surface_->set_model(model_);
    if (!model_) return;
    surface_->set_mode(surface_->shader_available() ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
    if (lo_ != hi_) surface_->frame_box(lo_.data(), hi_.data());
    if (idle_ >= surface_->clip_count()) idle_ = -1;
    if (idle_ >= 0) surface_->play_clip(idle_);
    if (idle_ >= 0 && !moving_) surface_->set_playing(false);
}

void TransformationTool::set_moving(bool on) {
    if (on == moving_) return;
    moving_ = on;
    if (surface_ && idle_ >= 0) surface_->set_playing(on);
    emit(View);
}

std::string TransformationTool::view_text() const {
    if (has_view()) return {};
    if (picked_at_ < 0) return row_count() ? "Click one to see it in 3D." : "";
    if (loading_model_) return "Loading the model...";
    if (model_ && !surface_) return "The 3D view could not be opened on this computer.";
    return view_note_;
}

void TransformationTool::open_model() {
    if (picked_at_ < 0) return;
    const Transformation& t = all_->list()[static_cast<size_t>(picked_at_)];
    if (t.body) return host_.open_file(t.body);
    if (model_) host_.open_made(std::make_shared<ModelPreview>(*model_), picked_.title, picked_.line);   // the viewer's own copy
}

void TransformationTool::open_object() {
    if (picked_at_ >= 0) host_.open_object(all_->list()[static_cast<size_t>(picked_at_)].place);
}

// --------------------------------------------------------------- the rest --

void TransformationTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (const bool ready = host_.map_ready(); ready != map_was_ready_) {
        map_was_ready_ = ready;
        if (ready && waits_for_map_) load_model();
        if (ready) next_pictures();   // some waited for it
    }
    if (all_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float TransformationTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string TransformationTool::status() const {
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    std::string out = format_count(view_.rows.size()) + (view_.rows.size() == 1 ? " transformation" : " transformations");
    if (naming_) return out + " \xC2\xB7 reading the names...";
    if (view_.hidden) out += " \xC2\xB7 " + format_count(view_.hidden) + (view_.hidden == 1 ? " empty one is hidden" : " empty ones are hidden");
    return out;
}

std::string TransformationTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink) return query_.search.link.ok ? "This link is not of an item or a skill." : "This is not a chat link that can be read.";
    if (query_.search.by == By::Link) return "No transformation has to do with this link.";
    if (view_.hidden) return "Only empty ones match. \"Show empty ones\" lists them.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
