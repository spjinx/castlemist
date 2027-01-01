/// @file
/// @brief Tools > Recipes behind the shell's window (castlemist/ui/shell_recipes.h).

#include "castlemist/ui/shell_recipes.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include "castlemist/ui/shell_collectibles.h"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <chrono>
#include <exception>
#include <set>

namespace castlemist::ui::shell {

using recipes::Amount;
using recipes::Key;
using recipes::Recipe;
using recipes::Thing;
using What = recipes::Kind;   // the shell has a Kind of its own: a file's

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kPicturesWaiting = 200;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 8;
constexpr size_t kStepsBack = 100;
constexpr int kPictureJob = 1, kTextJob = 2;
constexpr const char* kDot = " \xC2\xB7 ";

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void add(std::string& to, const std::string& what) {
    if (!what.empty()) to += (to.empty() ? "" : kDot) + what;
}

std::string number_text(uint64_t n) { return format_count(static_cast<size_t>(n)); }

} // namespace

// ---------------------------------------------------------------- pure --

const collect::Name* NamedRecipes::name(Key key) const {
    const Thing* t = all->thing(key);
    return t ? &names[static_cast<size_t>(t - all->things().data())] : nullptr;
}

std::shared_ptr<const NamedRecipes> name_recipes(std::shared_ptr<const recipes::Recipes> all, std::vector<collect::Name> names) {
    auto out = std::make_shared<NamedRecipes>();
    out->all = std::move(all);
    out->names = std::move(names);
    const std::vector<Thing>& things = out->all->things();
    out->names.resize(things.size());
    std::vector<std::string> low(things.size());
    for (size_t i = 0; i < things.size(); ++i) low[i] = lower_text(out->names[i].text);
    for (const Recipe& r : out->all->list()) {
        const Thing* t = out->all->thing(r.makes.what);
        out->made.push_back(t ? static_cast<uint32_t>(t - things.data()) : NamedRecipes::kNone);
        out->keys.push_back((t ? low[out->made.back()] : std::string()) + "\n" + lower_text(recipes::sort_name(r.sort)));
    }
    // By name; the ones without an open name come after them, by their numbers.
    const auto sort = [&](std::vector<uint32_t>& rows, const auto& thing) {
        const auto open = [&](uint32_t t) { return t != NamedRecipes::kNone && !low[t].empty(); };
        std::ranges::stable_sort(rows, [&](uint32_t a, uint32_t b) {
            const uint32_t x = thing(a), y = thing(b);
            if (open(x) != open(y)) return open(x);
            return open(x) && low[x] < low[y];
        });
    };
    out->by_name.resize(out->made.size());
    for (uint32_t i = 0; i < out->by_name.size(); ++i) out->by_name[i] = i;
    sort(out->by_name, [&](uint32_t recipe) { return out->made[recipe]; });
    for (uint32_t i = 0; i < things.size(); ++i)
        if (recipes::recipe_for(*out->all, things[i].key, {}) < 0 && !out->all->using_it(things[i].key).empty()) out->raw.push_back(i);
    sort(out->raw, [](uint32_t thing) { return thing; });
    return out;
}

RecipeView view_recipes(const NamedRecipes& all, const RecipeQuery& q) {
    using By = LinkSearch::By;
    using Is = RecipeHit::Is;
    RecipeView out;
    const LinkSearch& s = q.search;
    if (s.by == By::OtherLink) return out;
    if (s.by == By::Link) {   // whatever is picked at the left
        if (s.kind == chat::kRecipeLinks) {
            if (const int at = all.all->find(s.id); at >= 0) out.rows.push_back({static_cast<uint32_t>(at), Is::Recipe});
        } else if (s.kind == chat::kItemLinks) {
            for (const uint32_t r : all.all->making({What::Item, s.id})) out.rows.push_back({r, Is::Makes});
            const std::vector<uint32_t> uses = all.all->using_it({What::Item, s.id});
            for (const uint32_t r : all.by_name)
                if (std::ranges::binary_search(uses, r)) out.rows.push_back({r, Is::Uses});
            for (const uint32_t r : all.by_name)
                if (std::ranges::count(all.all->list()[r].sheets, s.id)) out.rows.push_back({r, Is::Learned});
        }
        out.all = out.rows.size();
        return out;
    }
    const auto words = [&](const std::string& key) {
        return std::ranges::all_of(s.words, [&](const std::string& w) { return key.find(w) != std::string::npos; });
    };
    std::vector<RecipeHit> exact;
    for (const uint32_t i : all.by_name) {
        const Recipe& r = all.all->list()[i];
        if (r.rating < q.from || r.rating > q.to) continue;
        const bool number = s.by == By::Id && (r.id == s.id || r.makes.what.id == s.id);
        if (!number && !words(all.keys[i])) continue;
        ++out.all;
        for (size_t c = 0; c < recipes::kCrafts; ++c) out.groups[c] += r.crafts >> c & 1;
        out.groups[RecipeQuery::kNoCraft] += r.crafts == 0;
        const bool here = q.group == RecipeQuery::kEvery || (q.group == RecipeQuery::kNoCraft && !r.crafts) ||
                          (q.group >= 0 && q.group < RecipeQuery::kNoCraft && (r.crafts >> q.group & 1));
        if (here) (number ? exact : out.rows).push_back({i, Is::Recipe});
    }
    for (const uint32_t t : all.raw) {
        const bool number = s.by == By::Id && all.all->things()[t].key.id == s.id;
        if (!number && !s.words.empty() && !words(lower_text(all.names[t].text))) continue;
        ++out.groups[RecipeQuery::kRaw];
        if (q.group == RecipeQuery::kRaw) (number ? exact : out.rows).push_back({t, Is::Raw});
    }
    out.rows.insert(out.rows.begin(), exact.begin(), exact.end());   // the number itself before the names that have it
    return out;
}

std::string thing_facts(const Thing& thing) {
    if (thing.key.kind != What::Item) return recipes::kind_word(thing.key.kind);
    chat::LinkRow row;
    row.kind = chat::kItemLinks;
    row.what = thing.type, row.rarity = thing.rarity, row.level = thing.level;
    return item_facts(row);
}

std::string making_time(uint64_t ms) {
    const auto count = [](uint64_t n, const char* word) { return number_text(n) + " " + word + (n == 1 ? "" : "s"); };
    if (ms < 60000) {
        char number[32];
        const auto end = std::to_chars(number, number + sizeof number, static_cast<double>(ms) / 1000.0).ptr;
        return std::string(number, end) + (ms == 1000 ? " second" : " seconds");
    }
    const uint64_t minutes = ms / 60000, seconds = ms / 1000 % 60;
    if (minutes < 60) return count(minutes, "minute") + (seconds ? " " + count(seconds, "second") : "");
    return count(minutes / 60, "hour") + (minutes % 60 ? " " + count(minutes % 60, "minute") : "");
}

// ----------------------------------------------------------------- app --

RecipeTool::Host RecipeTool::app_host() {
    const CollectibleTool::Host all = CollectibleTool::app_host();
    const ChatLinkTool::Host links = ChatLinkTool::app_host();
    Host h;
    h.dat_path = all.dat_path;
    h.archive = all.archive;
    h.source = all.source;
    h.prepare = all.prepare;
    h.map_ready = all.map_ready;
    h.names_epoch = all.names_epoch;
    h.known_name = all.known_name;
    h.picture = all.picture;
    h.text = all.text;
    h.open_file = all.open_file;
    h.files = links.files;
    h.given_files = links.given_files;
    h.public_recipes = app_public_recipes;
    return h;
}

// ---------------------------------------------------------------- tool --

struct RecipeTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;
    ~Impl() { *stop = true; }
};

RecipeTool::RecipeTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

RecipeTool::~RecipeTool() = default;

void RecipeTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void RecipeTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void RecipeTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_, ++text_gen_;
    archive_ = host_.archive();
    tree_ = {};   // it points into the list
    list_.reset();
    all_.reset();
    view_ = {};
    pictures_ = char_editor::RecentCache<Picture, uint64_t>{kPicturesKept};
    wanted_.clear();
    before_.clear();
    choices_.clear();
    uses_.clear();
    raw_list_.clear();
    error_.clear();
    picked_ = {};
    picked_row_ = -1;
    model_ = 0;
    reading_ = naming_ = false;
    constexpr unsigned kAll = Rows | Side | Status | Detail | Lines;
    source_ = host_.source();
    if (!source_) {
        error_ = "Open Gw2.dat first (File menu). The recipes are read from it.";
        return emit(kAll);
    }
    host_.prepare(impl_->worker.window());
    reading_ = true;
    packs_total_ = source_->packs();
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    emit(kAll);
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop, packs = impl_->packs]() -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<recipes::Recipes>();
        std::shared_ptr<const NamedRecipes> bare;
        try {
            *got = recipes::load_recipes([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
                                         [&] { return stop->load(); });
            bare = name_recipes(got, {});
        } catch (const std::exception& e) {
            *got = {};
            got->error = std::string("The content database did not read: ") + e.what();
        }
        return [this, got, bare, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = false;
            times_.list = ms;
            error_ = got->error;
            if (got->list().empty()) return emit(Rows | Side | Status);
            list_ = got;
            all_ = bare;
            list();   // with its numbers, until the names are read
            name();
            if (!typed_.empty()) search(std::exchange(typed_, {}));   // typed while it was read: a link shows its thing
        };
    });
}

void RecipeTool::name() {
    if (!list_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, list = list_, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedRecipes> named;
        try {
            named = name_recipes(list, recipes::name_things(list->things(), source->texts, known, [&] { return stop->load(); }));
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

std::string RecipeTool::name_of(Key key, bool* locked) const {
    const collect::Name* n = all_ ? all_->name(key) : nullptr;
    const bool open = n && !n->text.empty();
    if (locked) *locked = !open;
    if (!open && naming_) return std::string(recipes::kind_word(key.kind)) + " " + std::to_string(key.id);
    return n ? collect::shown_name(*n) : "No name";
}

bool RecipeTool::is_shown(const RecipeHit& hit) const {
    if (!picked_.any) return false;
    if (hit.is == RecipeHit::Is::Raw) return list_->things()[hit.at].key == shown_.what;
    return static_cast<int>(hit.at) == shown_.recipe;
}

void RecipeTool::list() {
    if (!all_) return emit(Rows | Side | Status);
    if (show_waiting()) return;
    view_ = view_recipes(*all_, query_);
    const auto at = std::ranges::find_if(view_.rows, [this](const RecipeHit& h) { return is_shown(h); });
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status);
    if (!picked_.any) return;
    show_picked();   // the names may have come
    make_lines();
}

std::vector<RecipeTool::SideRow> RecipeTool::side() const {
    std::vector<SideRow> out;
    const auto put = [&](int group, std::string label, size_t count) { out.push_back({group, std::move(label), count, query_.group == group}); };
    put(RecipeQuery::kEvery, "All recipes", view_.all);
    for (size_t c = 0; c < recipes::kCrafts; ++c) put(static_cast<int>(c), recipes::craft_name(c), view_.groups[c]);
    put(RecipeQuery::kNoCraft, "No craft named", view_.groups[RecipeQuery::kNoCraft]);
    put(RecipeQuery::kRaw, "Raw materials", view_.groups[RecipeQuery::kRaw]);
    return out;
}

void RecipeTool::pick_side(int group) {
    if (group == query_.group || group < RecipeQuery::kEvery || group >= RecipeQuery::kGroups) return;
    query_.group = group;
    list();
}

void RecipeTool::search(const std::string& typed) {
    wait_.clear();
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list();
    // A link shows its thing at once, also one that no recipe makes.
    if (query_.search.by != LinkSearch::By::Link || !all_) return;
    if (view_.rows.empty()) return;
    if (view_.rows.front().is == RecipeHit::Is::Uses) show({What::Item, query_.search.id});
    else pick(0);
}

void RecipeTool::set_ratings(const std::string& from, const std::string& to) {
    const auto number = [](const std::string& s, uint32_t none) {
        uint32_t v = 0;
        const auto got = std::from_chars(s.data(), s.data() + s.size(), v);
        return got.ec == std::errc() && got.ptr == s.data() + s.size() ? v : none;
    };
    const uint32_t a = number(from, 0), b = number(to, 0xFFFFFFFF);
    if (a == query_.from && b == query_.to) return;
    query_.from = a, query_.to = b;
    list();
}

RecipeTool::Row RecipeTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const RecipeHit& h = view_.rows[i];
    if (h.is == RecipeHit::Is::Raw) {
        const Thing& t = list_->things()[h.at];
        out.name = name_of(t.key, &out.locked);
        out.line = thing_facts(t);
        out.icon = t.icon;
        return out;
    }
    const Recipe& r = list_->list()[h.at];
    out.name = name_of(r.makes.what, &out.locked);
    if (r.makes.count > 1) out.name += " x " + number_text(r.makes.count);
    out.line = recipes::crafts_text(r);
    if (const Thing* t = list_->thing(r.makes.what)) {
        add(out.line, thing_facts(*t));
        out.icon = t->icon;
    }
    out.rating = std::to_string(r.rating);
    if (h.is == RecipeHit::Is::Makes) out.tag = "Makes it";
    if (h.is == RecipeHit::Is::Uses) out.tag = "Uses it";
    if (h.is == RecipeHit::Is::Learned) out.tag = "It teaches";
    if (out.tag.empty() && is_extra(h.at)) out.tag = "Extra";
    return out;
}

// ------------------------------------------------------------- pictures --

const RecipeTool::Picture* RecipeTool::picture(uint32_t file, int side) {
    static const Picture none;
    if (!file) return &none;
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

void RecipeTool::next_pictures() {
    picture_timer_ = false;
    if (drawing_ || wanted_.empty()) return;
    // The newest first: they are what is on show.
    const size_t n = std::min(kPicturesAtOnce, wanted_.size());
    std::vector<uint64_t> now(wanted_.end() - static_cast<std::ptrdiff_t>(n), wanted_.end());
    wanted_.resize(wanted_.size() - n);
    drawing_ = true;
    impl_->worker.post(kPictureJob, host_.dat_path(),
                       [this, now = std::move(now), read = host_.picture, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<uint64_t, Picture>>>();
        for (const uint64_t key : now) {
            Picture p;
            try {
                p = read(dat, file_of_key(key), side_of_key(key));
            } catch (const std::exception&) {   // it stays without a picture
            }
            out->emplace_back(key, std::move(p));
        }
        return [this, out, generation] {
            drawing_ = false;
            if (generation == read_gen_) {
                for (auto& [key, p] : *out) pictures_.put(key, std::move(p));
                if (on_pictures) on_pictures();
            }
            next_pictures();
        };
    });
}

// ----------------------------------------------------------- the picked --

namespace {
constexpr std::pair<const char*, What> kFavoriteThings[] = {
    {favorite::kMaterial, What::Item}, {favorite::kCurrency, What::Currency}, {favorite::kGuildUpgrade, What::GuildUpgrade}, {favorite::kDecoration, What::Decoration}};
} // namespace

std::optional<character::FavoriteThing> RecipeTool::picked_thing() const {
    if (!list_ || !picked_.any) return std::nullopt;
    if (shown_.recipe >= 0) {
        return favorite_thing(favorite::kRecipe, favorite_id(list_->list()[static_cast<size_t>(shown_.recipe)].id), picked_.title, picked_.icon);
    }
    for (const auto& [kind, what] : kFavoriteThings)
        if (what == shown_.what.kind) return favorite_thing(kind, favorite_id(shown_.what.id), picked_.title, picked_.icon);
    return std::nullopt;
}

void RecipeTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (all_) list();
}

bool RecipeTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const uint32_t id = favorite_number(want->second);
    Key what;
    int recipe = -1;
    if (want->first == favorite::kRecipe) {
        recipe = list_->find(id);
        if (recipe >= 0) what = list_->list()[static_cast<size_t>(recipe)].makes.what;
    } else {
        for (const auto& [kind, thing] : kFavoriteThings)
            if (want->first == kind) what = {thing, id};
    }
    if ((want->first == favorite::kRecipe && recipe < 0) || !list_->thing(what)) return wait_.missing(*want), false;
    typed_.clear();
    query_ = {};
    // The materials have a list of their own.
    const bool raw = std::ranges::any_of(all_->raw, [&](uint32_t t) { return list_->things()[t].key == what; });
    query_.group = recipe < 0 && raw ? RecipeQuery::kRaw : RecipeQuery::kEvery;
    view_ = view_recipes(*all_, query_);
    show(what, recipe);
    const auto at = std::ranges::find_if(view_.rows, [this](const RecipeHit& h) { return is_shown(h); });
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status | Top);
    return true;
}

// -------------------------------------------------- the marks for extra ones --

bool RecipeTool::is_extra(size_t recipe) const {
    return mark_extra_ && !public_.empty() && !std::ranges::binary_search(public_, list_->list()[recipe].id);
}

void RecipeTool::mark_extra(bool on) {
    if (on == mark_extra_) return;
    mark_extra_ = on;
    if (on && public_.empty()) ask_public();
    if (picked_.any) show_picked();
    emit(Rows | Status);
}

void RecipeTool::ask_public() {
    if (asking_public_ || !host_.public_recipes) return;
    asking_public_ = true;
    public_error_.clear();
    impl_->worker.run([this, ask = host_.public_recipes]() -> ToolWorker::Done {
        std::string why;
        std::vector<uint32_t> ids;
        try {
            ids = ask(why);
        } catch (const std::exception& e) {
            why = e.what();
        }
        std::ranges::sort(ids);
        return [this, ids = std::move(ids), why]() mutable {
            asking_public_ = false;
            public_ = std::move(ids);
            if (public_.empty()) public_error_ = "The public list could not be read. " + why;
            if (picked_.any) show_picked();
            emit(Rows | Status);
        };
    });
}

void RecipeTool::pick(int row) {
    wait_.clear();
    if (row < 0 || static_cast<size_t>(row) >= view_.rows.size()) return;
    const RecipeHit h = view_.rows[static_cast<size_t>(row)];
    picked_row_ = row;
    if (h.is == RecipeHit::Is::Raw) show(list_->things()[h.at].key);
    else show(list_->list()[h.at].makes.what, static_cast<int>(h.at));
}

void RecipeTool::show(Key what, int recipe) {
    if (!list_ || !list_->thing(what)) return;
    if (recipe < 0 || static_cast<size_t>(recipe) >= list_->list().size()) {
        recipe = recipes::recipe_for(*list_, what, choices_);
        // One that names nothing that goes in still says who can make it.
        if (const std::vector<uint32_t> all = list_->making(what); recipe < 0 && !all.empty()) recipe = static_cast<int>(all.front());
    }
    const Shown to{what, recipe};
    if (picked_.any && to == shown_) return emit(Detail | Lines);
    if (picked_.any) {
        before_.push_back(shown_);
        if (before_.size() > kStepsBack) before_.erase(before_.begin());
    }
    go(to);
}

void RecipeTool::back() {
    if (before_.empty()) return;
    const Shown to = before_.back();
    before_.pop_back();
    go(to);
}

void RecipeTool::go(const Shown& to) {
    shown_ = to;
    picked_ = {};
    picked_.any = true;
    // The row clicked, or the one that shows it now.
    if (picked_row_ < 0 || static_cast<size_t>(picked_row_) >= view_.rows.size() || !is_shown(view_.rows[static_cast<size_t>(picked_row_)])) {
        const auto at = std::ranges::find_if(view_.rows, [this](const RecipeHit& h) { return is_shown(h); });
        picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    }
    find_model();
    show_picked();
    make_tree();
    const uint32_t text = list_->thing(to.what)->about;
    ++text_gen_;
    if (!text || !host_.text) return;
    impl_->worker.post(kTextJob, host_.dat_path(), [this, text, read = host_.text, generation = text_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        std::string about;
        try {
            about = read(dat, text);
        } catch (const std::exception&) {   // it is only a description
        }
        return [this, about = std::move(about), generation] {
            if (generation != text_gen_ || about.empty()) return;
            picked_.about = about;
            emit(Detail);
        };
    });
}

void RecipeTool::find_model() {
    model_ = 0;
    if (!picked_.any || !host_.map_ready() || !host_.is_model) return;
    const auto first = [&](const std::vector<uint32_t>& files) {
        for (const uint32_t f : files)
            if (!model_ && host_.is_model(f)) model_ = f;
    };
    first(host_.files(recipes::content_type(shown_.what.kind), shown_.what.id));
    if (!model_ && shown_.what.kind == What::Item) first(host_.given_files(shown_.what.id));
}

void RecipeTool::show_picked() {
    const Thing& t = *list_->thing(shown_.what);
    Picked& p = picked_;
    p.title = name_of(t.key);
    p.facts = thing_facts(t);
    p.icon = t.icon;
    // A guild upgrade and a decoration have numbers of their own: these go by name.
    const collect::Name* open = all_ ? all_->name(t.key) : nullptr;
    p.wiki = {t.key.kind == What::Item ? WikiKind::Item : WikiKind::Recipe, t.key.id, open ? open->text : std::string()};
    p.can_model = model_ != 0;
    p.extra.clear();
    const std::vector<uint32_t> all = list_->making(t.key);
    p.recipes = all.size();
    p.recipe_at = 0;
    p.uses = list_->using_it(t.key).size();
    p.made = shown_.recipe >= 0;
    if (!p.made) {
        p.line = std::string(recipes::kind_word(t.key.kind)) + " " + std::to_string(t.key.id);
        p.learned = "No recipe makes it.";
        p.link = t.key.kind == What::Item ? chat::encode_id(chat::link_kinds()[chat::kItemLinks].header, t.key.id) : std::string();
        return emit(Detail);
    }
    const Recipe& r = list_->list()[static_cast<size_t>(shown_.recipe)];
    if (const auto it = std::ranges::find(all, static_cast<uint32_t>(shown_.recipe)); it != all.end()) p.recipe_at = static_cast<size_t>(it - all.begin());
    if (p.wiki.kind == WikiKind::Recipe) p.wiki.other = r.item;
    p.line = "Recipe " + std::to_string(r.id);
    add(p.line, recipes::crafts_text(r));
    add(p.line, "rating " + std::to_string(r.rating));
    if (r.makes.count > 1) add(p.line, "makes " + number_text(r.makes.count));
    add(p.line, "takes " + making_time(r.ms));
    if (is_extra(static_cast<size_t>(shown_.recipe))) p.extra = "Extra: this recipe is not in the game's public list.";
    p.learned = recipes::learned_text(r, [this](Key k) { return name_of(k); }) + ".";
    p.needs = recipes::needs_text(r);
    if (!p.needs.empty()) p.needs += ".";
    if (r.upgrade && t.key.kind != What::GuildUpgrade) p.also = "Also gives the guild upgrade " + name_of({What::GuildUpgrade, r.upgrade}) + ".";
    p.link = r.link();
    emit(Detail);
}

void RecipeTool::step_recipe(int by) {
    if (!picked_.any || picked_.recipes < 2) return;
    const auto n = static_cast<int>(picked_.recipes);
    const auto next = static_cast<size_t>(((static_cast<int>(picked_.recipe_at) + by) % n + n) % n);
    go({shown_.what, static_cast<int>(list_->making(shown_.what)[next])});
}

// ------------------------------------------------------- the right side --

/// The tab picked, or the other one when that has nothing for this thing.
RecipeTool::Tab RecipeTool::tab() const {
    if (!picked_.any) return tab_;
    if (tab_ == Tab::Tree) return !picked_.made && picked_.uses ? Tab::Uses : Tab::Tree;
    return !picked_.uses && picked_.made ? Tab::Tree : Tab::Uses;
}

void RecipeTool::set_tab(Tab tab) {
    tab_ = tab;
    emit(Lines);
}

void RecipeTool::set_raw(bool on) {
    raw_ = on;
    emit(Lines);
}

void RecipeTool::make_tree() {
    tree_ = {};
    whole_ = true;
    if (shown_.recipe >= 0) tree_ = recipes::Tree(*list_, static_cast<uint32_t>(shown_.recipe), choices_);
    make_lines();
}

/// The raw materials and the uses, by name.
void RecipeTool::make_lines() {
    raw_list_.clear();
    raw_note_.clear();
    uses_.clear();
    if (picked_.any && shown_.recipe >= 0) {
        const recipes::RawMaterials raw = recipes::raw_materials(*list_, static_cast<uint32_t>(shown_.recipe), choices_);
        raw_list_ = raw.list;
        std::ranges::stable_sort(raw_list_, {}, [this](const Amount& a) {
            bool locked = false;
            std::string name = lower_text(name_of(a.what, &locked));
            return std::pair{locked, std::move(name)};
        });
        raw_note_ = "All it takes, down to what no recipe makes: " + number_text(raw.steps) +
                    (raw.steps == 1 ? " crafting step, " : " crafting steps, ") + making_time(raw.ms) + ".";
        if (raw.circle) raw_note_ += " Something in it needs itself. That part is not opened again.";
    }
    if (picked_.any) {
        const std::vector<uint32_t> uses = list_->using_it(shown_.what);
        for (const uint32_t r : all_->by_name)
            if (std::ranges::binary_search(uses, r)) uses_.push_back(r);
    }
    emit(Lines);
}

size_t RecipeTool::line_count() const {
    if (!picked_.any) return 0;
    if (tab() == Tab::Uses) return uses_.size();
    return raw_ ? raw_list_.size() : tree_.rows().size();
}

RecipeTool::Line RecipeTool::line(size_t at) const {
    Line out;
    if (at >= line_count()) return out;
    const auto thing = [&](Key key) {
        out.name = name_of(key, &out.locked);
        if (const Thing* t = list_->thing(key)) out.icon = t->icon;
    };
    if (tab() == Tab::Uses) {
        const Recipe& r = list_->list()[uses_[at]];
        thing(r.makes.what);
        uint64_t count = 0;
        for (const Amount& p : r.parts)
            if (p.what == shown_.what) count += p.count;
        out.count = "takes " + number_text(count);
        out.note = recipes::crafts_text(r) + ", rating " + std::to_string(r.rating);
        return out;
    }
    if (raw_) {
        thing(raw_list_[at].what);
        out.count = number_text(raw_list_[at].count);
        return out;
    }
    const recipes::Tree::Row& r = tree_.rows()[at];
    thing(r.what.what);
    out.count = number_text(r.what.count);
    out.depth = r.depth;
    out.can_open = r.can_open();
    out.open = r.open;
    if (r.circle) out.note = "needs itself";
    if (r.can_open() && r.choices > 1) out.choices = r.choices, out.choice = r.choice;
    return out;
}

std::string RecipeTool::lines_note() const {
    if (!picked_.any) return {};
    if (tab() == Tab::Uses) return uses_.empty() ? "No recipe uses it." : "";
    if (!picked_.made) return "No recipe makes it.";
    if (tree_.rows().size() < 2) return "The game's data does not say what goes into it.";
    if (raw_) return raw_note_;
    return whole_ ? "" : "This tree is very big. Only a part of it is open.";
}

void RecipeTool::toggle(size_t at) {
    if (raw_ || tab() != Tab::Tree) return;
    tree_.toggle(at);
    emit(Lines);
}

void RecipeTool::open_all() {
    whole_ = tree_.open_all();
    emit(Lines);
}

void RecipeTool::close_all() {
    tree_.close_all();
    whole_ = true;
    emit(Lines);
}

void RecipeTool::step_choice(size_t at, int by) {
    if (raw_ || tab() != Tab::Tree || at >= tree_.rows().size()) return;
    const recipes::Tree::Row row = tree_.rows()[at];
    if (!row.can_open() || row.choices < 2) return;
    const auto n = static_cast<int>(row.choices);
    choices_[row.what.what] = static_cast<uint32_t>(((static_cast<int>(row.choice) + by) % n + n) % n);
    // The new tree opens where the old one was open.
    using TreeRows = std::vector<recipes::Tree::Row>;
    const auto path = [](const TreeRows& rows, size_t i) {
        std::vector<Key> out{rows[i].what.what};
        for (int depth = rows[i].depth; depth > 0;)
            if (rows[--i].depth < depth) out.push_back(rows[i].what.what), depth = rows[i].depth;
        return out;
    };
    std::set<std::vector<Key>> open;
    for (size_t i = 1; i < tree_.rows().size(); ++i)
        if (tree_.rows()[i].open) open.insert(path(tree_.rows(), i));
    tree_ = recipes::Tree(*list_, static_cast<uint32_t>(shown_.recipe), choices_);
    for (size_t i = 1; i < tree_.rows().size(); ++i)
        if (tree_.rows()[i].can_open() && open.contains(path(tree_.rows(), i))) tree_.toggle(i);
    make_lines();
}

void RecipeTool::pick_line(size_t at) {
    if (at >= line_count()) return;
    if (tab() == Tab::Uses) {
        const uint32_t r = uses_[at];
        tab_ = Tab::Tree;
        return show(list_->list()[r].makes.what, static_cast<int>(r));
    }
    if (!raw_ && at == 0) return;
    show(raw_ ? raw_list_[at].what : tree_.rows()[at].what.what);
}

void RecipeTool::open_model() {
    if (model_ && host_.archive() == archive_) host_.open_file(model_);
}

void RecipeTool::open_object() {
    if (!picked_.any || !host_.open_object || host_.archive() != archive_) return;
    host_.open_object(shown_.recipe >= 0 ? list_->list()[static_cast<size_t>(shown_.recipe)].place : list_->thing(shown_.what)->place);
}

// ------------------------------------------------------------- the rest --

void RecipeTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (const bool ready = host_.map_ready(); ready != map_was_ready_) {   // the model of the one picked
        map_was_ready_ = ready;
        if (ready && picked_.any) {
            find_model();
            show_picked();
        }
    }
    if (list_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float RecipeTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string RecipeTool::status() const {
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    const bool raw = query_.group == RecipeQuery::kRaw && query_.search.by != LinkSearch::By::Link;
    const size_t n = view_.rows.size(), of = raw ? all_->raw.size() : list_->list().size();
    std::string out = format_count(n) + (raw ? n == 1 ? " raw material" : " raw materials" : n == 1 ? " recipe" : " recipes");
    if (n != of) out += " of " + format_count(of);
    size_t extra = 0;   // of all, not only of those on show
    for (size_t i = 0; mark_extra_ && i < list_->list().size(); ++i) extra += is_extra(i);
    if (naming_) add(out, "reading the names...");
    if (!mark_extra_) return out;
    if (asking_public_) add(out, "asking for the public list...");
    else if (!public_.empty()) add(out, format_count(extra) + " extra");
    else if (!public_error_.empty()) add(out, public_error_);
    return out;
}

std::string RecipeTool::empty_text() const {
    if (reading_) return "Reading the recipes...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    const LinkSearch& s = query_.search;
    if (s.by == By::Link && s.kind == chat::kItemLinks) return "No recipe has anything to do with this item.";
    if (s.by == By::Link && s.kind == chat::kRecipeLinks) return "The game's data has no such recipe.";
    if (s.by == By::OtherLink && !s.link.ok) return "This is not a chat link that can be read.";
    if (s.by == By::Link || s.by == By::OtherLink) return "This link is not of a recipe or an item.";
    if (view_.all || view_.groups[RecipeQuery::kRaw]) return "Nothing here. The numbers on the left show where there is something.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
