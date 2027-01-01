/// @file
/// @brief Tools > Gem Store behind the shell's window (castlemist/ui/shell_gem_store.h).

#include "castlemist/ui/shell_gem_store.h"

#include "detail/app_state.h"
#include "castlemist/ui/shell_collectibles.h"
#include "detail/tool_worker.h"

#include "castlemist/format/collectibles.h"
#include "castlemist/format/content_schema.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <numeric>
#include <utility>

namespace castlemist::ui::shell {

using gems::GemStore;
using gems::kNone;
using gems::Offer;
using gems::Thing;
using Tool = GemStoreTool;
using Block = GemStoreTool::Block;

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kPicturesWaiting = 700;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 8;
constexpr int kTextJob = 1, kPictureJob = 1, kDrawnJob = 2;   // the last two on a worker of their own
constexpr uint32_t kStoryType = 68;   // a content type
constexpr char kDot[] = " \xC2\xB7 ", kTimes[] = " \xC3\x97 ";

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

uint64_t key_of(uint32_t type, uint32_t id) { return uint64_t{type} << 32 | id; }

size_t count_of(const std::vector<gems::Many>& list) {
    size_t n = 0;
    for (const gems::Many& m : list) n += m.count;
    return n;
}
/// How many things come out of a box, or how many there are to choose from.
size_t things_in(const Thing& t) {
    size_t n = 0;
    for (const gems::Section& s : t.inside) n += t.some ? s.things.size() : count_of(s.things);
    return n;
}

/// "Glider", "Armor skin".
std::string kind_words(const Thing& t) {
    if (t.kind == Thing::Kind::Skin) switch (static_cast<cschema::ItemType>(t.skin_type)) {
        case cschema::ItemType::Armor: return "Armor skin";
        case cschema::ItemType::Back: return "Back skin";
        case cschema::ItemType::Gathering: return "Tool skin";
        case cschema::ItemType::Weapon: return "Weapon skin";
        default: break;
        }
    return gems::thing_word(t.kind);
}

/// Whether an item or skin of a link is what an offer sells, or lies in it.
bool has_thing(const GemStore& a, const Offer& o, Thing::Kind kind, uint32_t id) {
    const auto is = [&](uint32_t at) {
        if (at == kNone) return false;
        const Thing& t = a.things[at];
        return (t.kind == kind && t.id == id) || (t.opens != kNone && a.things[t.opens].kind == kind && a.things[t.opens].id == id);
    };
    const auto in_box = [&](uint32_t at) {
        return at != kNone && std::ranges::any_of(a.things[at].inside, [&](const gems::Section& s) {
                   return std::ranges::any_of(s.things, [&](const gems::Many& m) { return is(m.at); });
               });
    };
    return is(o.thing) || in_box(o.thing) || std::ranges::any_of(o.parts, [&](const gems::Many& m) { return is(a.offers[m.at].thing); });
}

std::optional<Thing::Kind> kind_of_link(int kind) {
    switch (kind) {
    case chat::kItemLinks: return Thing::Kind::Item;
    case chat::kSkinLinks: return Thing::Kind::Skin;
    case chat::kOutfitLinks: return Thing::Kind::Outfit;
    default: return std::nullopt;
    }
}

/// The game's line breaks, without the spaces Markdown wants before them.
std::string plain_lines(std::string text) {
    for (size_t at = 0; (at = text.find(" \n", at)) != std::string::npos;) {
        text.erase(at, 1);
        if (at) --at;
    }
    while (!text.empty() && (text.back() == ' ' || text.back() == '\n')) text.pop_back();
    return text;
}

} // namespace

// ---------------------------------------------------------------- pure --

std::shared_ptr<const NamedGemStore> name_list(std::shared_ptr<const GemStore> all, gems::Names names) {
    auto out = std::make_shared<NamedGemStore>();
    names.offers.resize(all->offers.size()), names.things.resize(all->things.size());
    for (const gems::Name& n : names.offers) out->keys.push_back(lower_text(n.text));
    out->order.resize(all->offers.size());
    std::iota(out->order.begin(), out->order.end(), 0u);
    std::ranges::stable_sort(out->order, {}, [&](uint32_t i) { return std::pair{out->keys[i].empty(), std::string_view(out->keys[i])}; });
    out->all = std::move(all);
    out->names = std::move(names);
    return out;
}

GemView view_gem_store(const NamedGemStore& named, const GemQuery& q) {
    using By = LinkSearch::By;
    const GemStore& a = *named.all;
    GemView out;
    if (q.search.by == By::OtherLink) return out;
    const bool link = q.search.by == By::Link;
    const auto kind = link ? kind_of_link(q.search.kind) : std::nullopt;
    if (link && !kind) return out;
    const auto found = [&](uint32_t i) {
        if (link) return has_thing(a, a.offers[i], *kind, q.search.id);
        if (q.search.by == By::Id && a.offers[i].id == q.search.id) return true;
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return named.keys[i].find(w) != std::string::npos; });
    };
    for (const uint32_t i : named.order) {
        if (!found(i)) continue;
        ++out.all;
        ++out.groups[static_cast<size_t>(a.offers[i].group)];
        if (link || q.group < 0 || q.group == static_cast<int>(a.offers[i].group)) out.rows.push_back(i);
    }
    if (!link && q.group == static_cast<int>(gems::Group::Stories))   // as they came out
        std::ranges::stable_sort(out.rows, {}, [&](uint32_t i) { return a.offers[i].id; });
    // The thing itself before what has it in it, and its number before the names with that number.
    if (link || q.search.by == By::Id)
        std::ranges::stable_partition(out.rows, [&](uint32_t i) {
            const Offer& o = a.offers[i];
            if (!link) return o.id == q.search.id;
            if (o.thing == kNone) return false;
            const Thing& t = a.things[o.thing];
            return (t.kind == *kind && t.id == q.search.id) || (t.opens != kNone && a.things[t.opens].kind == *kind && a.things[t.opens].id == q.search.id);
        });
    return out;
}

std::optional<chat::LookLink> look_of(const GemStore& all, const Offer& offer) {
    // The places of a wardrobe link; armor by the game's own slot numbers.
    constexpr size_t kBack = 1, kOutfit = 8;
    constexpr std::array<size_t, 7> kArmor = {2, 6, 4, 5, 0, 3, 7};   // coat, leggings, gloves, helm, breather, boots, shoulders
    chat::LookLink look;
    look.slots.resize(chat::look_slots(look.header).size());
    look.shown = static_cast<uint16_t>((1u << look.slots.size()) - 1);
    bool any = false;
    const auto put = [&](size_t at, uint32_t id) {
        if (at >= look.slots.size() || !id || id > UINT16_MAX) return;
        look.slots[at].skin = static_cast<uint16_t>(id);
        any = true;
    };
    if (const uint32_t outfit = all.outfit(offer); outfit != kNone) {
        put(kOutfit, all.things[outfit].id);
    } else {
        for (const uint32_t at : all.worn_skins(offer)) {
            const Thing& skin = all.things[at];
            if (skin.skin_type == static_cast<uint32_t>(cschema::ItemType::Back)) put(kBack, skin.id);
            else if (skin.armor_slot < kArmor.size()) put(kArmor[skin.armor_slot], skin.id);
        }
    }
    if (!any) return std::nullopt;
    return look;
}

// ---------------------------------------------------------------- tool --

struct GemStoreTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the texts, and the timers
    ToolWorker pictures;
    ~Impl() { *stop = true; }
};

GemStoreTool::GemStoreTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

GemStoreTool::~GemStoreTool() = default;

void GemStoreTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void GemStoreTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void GemStoreTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_, ++text_gen_;
    archive_ = host_.archive();
    all_.reset();
    models_.reset();
    view_ = {};
    spot_ = {};
    picked_ = {};
    picked_row_ = -1;
    texts_.clear();
    pictures_ = char_editor::RecentCache<Picture, uint64_t>{kPicturesKept};
    drawn_ = char_editor::RecentCache<Picture, uint64_t>{kDrawnKept};
    wanted_.clear();
    wanted_model_ = 0;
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
        auto got = std::make_shared<GemStore>();
        std::shared_ptr<const NamedGemStore> bare;
        try {
            *got = gems::load_gem_store([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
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
            if (got->offers.empty()) return emit(Rows | Side | Status);
            all_ = bare;   // with its numbers, until the names are read
            list(Top);
            name();
        };
    });
}

void GemStoreTool::name() {
    if (!all_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, all = all_->all, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedGemStore> named;
        try {
            named = shell::name_list(all, gems::name_gem_store(*all, source->texts, known, [&] { return stop->load(); }));
        } catch (const std::exception&) {   // the numbers stay
        }
        return [this, named, generation, ms = now_ms() - t] {
            if (generation != name_gen_) return;
            naming_ = false;
            times_.names = ms;
            if (named) all_ = named;
            list();
            if (!models_) read_models();
        };
    });
}

/// The models of mounts, minis, gliders and toys hang on other objects: Collectibles knows how.
void GemStoreTool::read_models() {
    impl_->worker.run([this, source = source_, generation = read_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        auto models = std::make_shared<Models>();
        try {
            const auto got = collect::load_collectibles([&](uint32_t file) { return source->read_pack(file); }, {}, [&] { return stop->load(); });
            for (const collect::Collectible& c : got.list) models->emplace(key_of(collect::content_type(c.kind), c.id), Seen{c.model(), c.link()});
        } catch (const std::exception&) {   // they stay without
        }
        return [this, models, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            models_ = models;
            times_.models = ms;
            show_picked();
        };
    });
}

void GemStoreTool::list(unsigned also) {
    if (!all_) return emit(Rows | Side | Status | also);
    if (show_waiting()) return;
    view_ = view_gem_store(*all_, query_);
    const auto at = !spot_.any() || spot_.thing ? view_.rows.end() : std::ranges::find(view_.rows, spot_.at);
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status | also);
    if (query_.search.by == LinkSearch::By::Link && !view_.rows.empty() && picked_row_ < 0) return pick(0);
    show_picked();
}

// ------------------------------------------------------------- the left --

std::vector<Tool::SideRow> GemStoreTool::side() const {
    std::vector<SideRow> out;
    out.push_back({GemQuery::kAny, "Everything", view_.all, query_.group < 0});
    if (!all_) return out;
    std::array<bool, gems::kGroups> any{};   // a group this archive has nothing for is left out
    for (const Offer& o : all_->all->offers) any[static_cast<size_t>(o.group)] = true;
    for (size_t g = 0; g < gems::kGroups; ++g)
        if (any[g]) out.push_back({static_cast<int>(g), gems::group_name(static_cast<gems::Group>(g)), view_.groups[g], query_.group == static_cast<int>(g)});
    return out;
}

void GemStoreTool::pick_side(int group) {
    if (group < GemQuery::kAny || group >= static_cast<int>(gems::kGroups)) return;
    query_.group = group;
    list(Top);
}

void GemStoreTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list(Top);
}

// ------------------------------------------------------------- the list --

std::string GemStoreTool::shown(const gems::Name& name) const {
    return name.text.empty() && naming_ ? std::string() : gems::shown_name(name);
}

namespace {
/// "Glider", "Box with 6 things", "Package of 5 things".
std::string what_words(const GemStore& a, const Offer& o) {
    switch (o.kind) {
    case Offer::Kind::Package: return "Package of " + counted(count_of(o.parts), "thing", "things");
    case Offer::Kind::Story: return "Story episode";
    case Offer::Kind::Upgrade: return "Account upgrade";
    case Offer::Kind::Item: break;
    }
    const Thing& t = a.things[o.thing];
    if (t.opens != kNone) return kind_words(a.things[t.opens]);
    if (const size_t n = things_in(t)) return t.some ? "Choice of " + counted(n, "thing", "things") : "Box with " + counted(n, "thing", "things");
    return "Item";
}
} // namespace

Tool::Row GemStoreTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const Offer& o = all_->all->offers[view_.rows[i]];
    const gems::Name& name = all_->names.offers[view_.rows[i]];
    out.name = shown(name), out.faint = name.text.empty();
    out.about = what_words(*all_->all, o);
    if (o.id) out.about += kDot + std::to_string(o.id);
    if (o.shops == gems::kOtherShop) out.about += std::string(kDot) + "other shop";
    out.file = o.icon;
    return out;
}

// ------------------------------------------------------------- pictures --

const Tool::Picture* GemStoreTool::picture(uint32_t file, int side) {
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

void GemStoreTool::next_pictures() {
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

const Tool::Picture* GemStoreTool::drawn(int side) {
    if (!picked_.draws) return nullptr;
    const uint64_t key = sized_key(picked_.model, side);
    if (const Picture* there = drawn_.find(key)) return there;
    wanted_model_ = key;   // only the last one picked is waited for
    next_drawn();
    return nullptr;
}

void GemStoreTool::next_drawn() {
    if (drawing_model_ || !wanted_model_) return;
    const uint64_t key = std::exchange(wanted_model_, 0);
    drawing_model_ = true;
    impl_->pictures.post(kDrawnJob, host_.dat_path(), [this, key, draw = host_.drawn, generation = read_gen_](Gw2Dat* dat) -> ToolWorker::Done {
        auto p = std::make_shared<Picture>();
        try {
            *p = draw(dat, file_of_key(key), side_of_key(key));
        } catch (const std::exception&) {   // it stays without a picture
        }
        return [this, key, p, generation] {
            drawing_model_ = false;
            if (generation == read_gen_) {
                drawn_.put(key, std::move(*p));
                if (picked_.model == file_of_key(key)) emit(Detail);
            }
            next_drawn();
        };
    });
}

// ------------------------------------------------------------- the picked --

void GemStoreTool::pick(int row) {
    const bool there = row >= 0 && static_cast<size_t>(row) < view_.rows.size();
    picked_row_ = there ? row : -1;
    pick_spot(there ? Spot{false, view_.rows[static_cast<size_t>(row)]} : Spot{});
}

void GemStoreTool::pick_spot(Spot spot) {
    wait_.clear();
    if (spot == spot_) return emit(Detail);
    spot_ = spot;
    texts_.clear();
    ask_texts();
    show_picked();
    emit(Status);
}

void GemStoreTool::show(Spot spot) {
    if (!all_ || spot.at >= (spot.thing ? all_->all->things.size() : all_->all->offers.size())) return;
    if (spot.thing) {
        if (const uint32_t offer = all_->all->things[spot.at].offer; offer != kNone) return show({false, offer});
        picked_row_ = -1;
        return pick_spot(spot);
    }
    const auto row_of = [&]() -> int {
        const auto it = std::ranges::find(view_.rows, spot.at);
        return it == view_.rows.end() ? -1 : static_cast<int>(it - view_.rows.begin());
    };
    if (row_of() < 0) {
        typed_.clear();
        query_ = {};
        query_.group = static_cast<int>(all_->all->offers[spot.at].group);
        list();
    }
    pick(row_of());
    emit(Top);
}

std::optional<character::FavoriteThing> GemStoreTool::picked_thing() const {
    if (!all_ || !spot_.any()) return std::nullopt;
    if (!spot_.thing) {
        const Offer& o = all_->all->offers[spot_.at];
        static constexpr const char* kWords[] = {favorite::kGemItem, favorite::kGemPackage, favorite::kGemStory, favorite::kGemUpgrade};
        // A package and an upgrade have no number: the one of their name stands for them.
        const uint32_t id = o.id ? o.id : o.name_text;
        if (!id) return std::nullopt;
        return favorite_thing(kWords[static_cast<size_t>(o.kind)], id, all_->names.offers[spot_.at].text, o.icon);
    }
    // Something that is only inside a box is starred as what it is.
    const Thing& t = all_->all->things[spot_.at];
    const char* kind = nullptr;
    switch (t.kind) {
    case Thing::Kind::Item: kind = favorite::kItem; break;
    case Thing::Kind::Skin: kind = favorite::kSkin; break;
    case Thing::Kind::MountSkin: kind = collectible_favorite_kind(collect::Kind::Mount); break;
    case Thing::Kind::Glider: kind = collectible_favorite_kind(collect::Kind::Glider); break;
    case Thing::Kind::Outfit: kind = collectible_favorite_kind(collect::Kind::Outfit); break;
    case Thing::Kind::Mini: kind = collectible_favorite_kind(collect::Kind::Mini); break;
    case Thing::Kind::Novelty: kind = collectible_favorite_kind(collect::Kind::Novelty); break;
    default: break;
    }
    if (!kind || !t.id) return std::nullopt;
    return favorite_thing(kind, t.id, all_->names.things[spot_.at].text, t.icon);
}

void GemStoreTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (all_) list();
}

bool GemStoreTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return false;
    const std::vector<Offer>& offers = all_->all->offers;
    const auto is = [&](const Offer& o) {
        const std::string& kind = want->first;
        if (kind == favorite::kGemItem) return o.kind == Offer::Kind::Item && o.id == want->second;
        if (kind == favorite::kGemStory) return o.kind == Offer::Kind::Story && o.id == want->second;
        return o.kind == (kind == favorite::kGemPackage ? Offer::Kind::Package : Offer::Kind::Upgrade) && o.name_text == want->second;
    };
    const auto it = std::ranges::find_if(offers, is);
    if (it == offers.end()) return wait_.missing(*want), false;
    show({false, static_cast<uint32_t>(it - offers.begin())});
    return true;
}

const Thing* GemStoreTool::thing_of(const Spot& spot) const {
    if (!all_ || !spot.any()) return nullptr;
    const uint32_t at = spot.thing ? spot.at : all_->all->offers[spot.at].thing;
    return at == kNone ? nullptr : &all_->all->things[at];
}

uint32_t GemStoreTool::model_of(const Thing& t) const {
    const Thing& of = t.opens == kNone ? t : all_->all->things[t.opens];
    if (of.model || !models_) return of.model;
    const auto it = models_->find(key_of(gems::content_type(of.kind), of.id));
    return it == models_->end() ? 0 : it->second.model;
}

std::vector<uint32_t> GemStoreTool::texts_of(const Spot& spot) const {
    std::vector<uint32_t> out;
    if (!spot.thing) {
        const Offer& o = all_->all->offers[spot.at];
        out = {o.headline_text, o.about_text, o.needs_text};
    }
    if (const Thing* t = thing_of(spot)) {
        out.push_back(t->about_text);
        for (const gems::Section& s : t->inside) out.push_back(s.title_text);
    }
    std::ranges::sort(out);
    out.erase(std::unique(out.begin(), out.end()), out.end());
    std::erase(out, 0u);
    return out;
}

void GemStoreTool::ask_texts() {
    ++text_gen_;
    asking_texts_ = false;
    if (!spot_.any() || !all_) return;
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

std::string GemStoreTool::text(uint32_t number) const {
    const auto it = number ? texts_.find(number) : texts_.end();
    if (it == texts_.end() || it->second.locked || gems::is_placeholder(it->second.text)) return {};
    return plain_lines(it->second.text);
}

void GemStoreTool::add_text(uint32_t number, Block::Kind kind) {
    std::string t = text(number);
    if (t.empty() || t == picked_.title) return;
    for (const Block& b : picked_.blocks)   // the item often has the shop's words, and more
        if (!b.text.empty() && t.starts_with(b.text)) t.erase(0, std::min(t.find_first_not_of(" \n", b.text.size()), t.size()));
    if (t.empty()) return;
    picked_.blocks.push_back({kind, std::move(t), {}});
}

Tool::Tile GemStoreTool::offer_tile(uint32_t at, uint32_t count) const {
    const Offer& o = all_->all->offers[at];
    const gems::Name& name = all_->names.offers[at];
    Tile t;
    t.name = shown(name);
    if (count > 1 && !t.name.empty()) t.name = format_count(count) + kTimes + t.name;
    t.faint = name.text.empty();
    t.sub = what_words(*all_->all, o);
    t.file = o.icon;
    t.go = {false, at};
    return t;
}

Tool::Tile GemStoreTool::thing_tile(uint32_t at, uint32_t count) const {
    const Thing& x = all_->all->things[at];
    const gems::Name& name = all_->names.things[at];
    Tile t;
    t.name = shown(name);
    if (count > 1 && !t.name.empty()) t.name = format_count(count) + kTimes + t.name;
    t.faint = name.text.empty();
    t.sub = kind_words(x.opens == kNone ? x : all_->all->things[x.opens]) + " " + std::to_string(x.id);
    t.file = x.icon;
    t.go = x.offer == kNone ? Spot{true, at} : Spot{false, x.offer};
    return t;
}

void GemStoreTool::show_offer(const Offer& o, const gems::Name& name) {
    const GemStore& a = *all_->all;
    Picked& p = picked_;
    p.title = shown(name);
    p.file = o.icon;
    if (o.thing == kNone) {
        p.line = what_words(a, o);
        if (o.kind == Offer::Kind::Story) p.type = kStoryType, p.id = o.id, p.line += " " + std::to_string(o.id), p.wiki = {WikiKind::Story, o.id, name.text};
    }
    add_text(o.headline_text, Block::Kind::Text);
    add_text(o.about_text, Block::Kind::Text);
    add_text(o.needs_text, Block::Kind::Faint);
    if (o.shops == gems::kOtherShop)
        p.blocks.push_back({Block::Kind::Faint, "From the game's other shop, most likely the one in China.", {}});
    if (!o.parts.empty()) {
        p.blocks.push_back({Block::Kind::Head, "What you get" + (kDot + format_count(count_of(o.parts))), {}});
        Block b{Block::Kind::Tiles, {}, {}};
        for (const gems::Many& m : o.parts) b.tiles.push_back(offer_tile(m.at, m.count));
        p.blocks.push_back(std::move(b));
    }
}

static WikiKind wiki_kind(Thing::Kind kind) {
    switch (kind) {
    case Thing::Kind::Item: return WikiKind::Item;
    case Thing::Kind::Skin: return WikiKind::Skin;
    case Thing::Kind::MountSkin: return WikiKind::MountSkin;
    case Thing::Kind::Glider: return WikiKind::Glider;
    case Thing::Kind::Outfit: return WikiKind::Outfit;
    case Thing::Kind::Mini: return WikiKind::Mini;
    case Thing::Kind::Novelty: return WikiKind::Novelty;
    default: return WikiKind::None;   // not looked for on the wiki
    }
}

/// What an item is and what is in it.
void GemStoreTool::show_item(const Thing& t) {
    const GemStore& a = *all_->all;
    Picked& p = picked_;
    const Thing* opens = t.opens == kNone ? nullptr : &a.things[t.opens];
    p.line = std::string(gems::thing_word(t.kind)) + " " + std::to_string(t.id);
    if (const char* rarity = t.kind == Thing::Kind::Item ? cschema::to_string(static_cast<cschema::ItemRarity>(t.rarity)) : nullptr) p.line += std::string(kDot) + rarity;
    if (opens) {
        std::string word = kind_words(*opens);
        word[0] = static_cast<char>(word[0] - 'A' + 'a');
        p.line += kDot + word + " " + std::to_string(opens->id);
    }
    p.type = gems::content_type(t.kind), p.id = t.id;
    p.wiki = {wiki_kind(t.kind), t.id, all_->names.things[static_cast<size_t>(&t - a.things.data())].text};
    p.link = t.link();
    p.model = model_of(t);
    const Thing& looks = opens ? *opens : t;   // armor has its colors only on a body
    p.draws = p.model && !(looks.kind == Thing::Kind::Skin && looks.skin_type == static_cast<uint32_t>(cschema::ItemType::Armor));
    if (models_) {
        const Thing& of = opens ? *opens : t;
        const auto it = models_->find(key_of(gems::content_type(of.kind), of.id));
        if (it != models_->end()) p.collectible = it->second.link;
    }
    add_text(t.about_text, Block::Kind::Faint);
    if (t.inside.empty()) return;
    const size_t n = things_in(t);
    const std::string head = (t.some ? "You get some of these" : "What is in it") + (kDot + format_count(n));
    p.blocks.push_back({Block::Kind::Head, head, {}});
    for (const gems::Section& s : t.inside) {
        if (std::string title = text(s.title_text); !title.empty()) p.blocks.push_back({Block::Kind::Faint, title + kDot + format_count(s.things.size()), {}});
        Block b{Block::Kind::Tiles, {}, {}};
        for (const gems::Many& m : s.things) b.tiles.push_back(thing_tile(m.at, m.count));
        p.blocks.push_back(std::move(b));
    }
}

void GemStoreTool::show_picked() {
    picked_ = {};
    if (all_ && spot_.any()) {
        picked_.any = true;
        const Thing* t = thing_of(spot_);
        const Offer* o = spot_.thing ? nullptr : &all_->all->offers[spot_.at];
        if (o) show_offer(*o, all_->names.offers[spot_.at]);
        else picked_.title = shown(all_->names.things[spot_.at]), picked_.file = t->icon;
        if (t) show_item(*t);
        if (o && !o->packages.empty()) {
            picked_.blocks.push_back({Block::Kind::Head, "In these packages" + (kDot + format_count(o->packages.size())), {}});
            Block b{Block::Kind::Tiles, {}, {}};
            for (const uint32_t at : o->packages) b.tiles.push_back(offer_tile(at, 1));
            picked_.blocks.push_back(std::move(b));
        }
        picked_.can_wear = look_of(*all_->all, o ? *o : Offer{.thing = spot_.at}).has_value();
    }
    emit(Detail);
}

void GemStoreTool::go(size_t block, size_t tile) {
    if (block >= picked_.blocks.size() || tile >= picked_.blocks[block].tiles.size()) return;
    show(Spot(picked_.blocks[block].tiles[tile].go));   // a copy: what it shows takes the place of the blocks
}

void GemStoreTool::open_model() {
    if (picked_.model) host_.open_file(picked_.model);
}

void GemStoreTool::open_collectible() {
    if (!picked_.collectible.empty()) host_.open_collectible(std::string(picked_.collectible));
}

void GemStoreTool::wear() {
    if (!picked_.can_wear) return;
    if (const auto look = look_of(*all_->all, spot_.thing ? Offer{.thing = spot_.at} : all_->all->offers[spot_.at])) host_.open_look(*look);
}

void GemStoreTool::open_object() {
    if (const Thing* t = thing_of(spot_)) host_.open_object(t->place);
    else if (all_ && spot_.any()) host_.open_object(all_->all->offers[spot_.at].place);
}

// --------------------------------------------------------------- the rest --

void GemStoreTool::timer(UINT_PTR id) {
    if (id == kPictureTimer) return next_pictures();
    if (id == kProgressTimer) {
        if (!reading_) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.archive() != archive_) return read();
    if (all_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float GemStoreTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string GemStoreTool::status() const {
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (!wait_.gone().empty()) return wait_.gone();
    std::string out = counted(view_.rows.size(), "thing", "things");
    if (view_.rows.size() != all_->all->offers.size()) out += " of " + format_count(all_->all->offers.size());
    if (naming_) out += std::string(kDot) + "reading the names...";
    return out;
}

std::string GemStoreTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink && !query_.search.link.ok) return "This is not a chat link that can be read.";
    if (query_.search.by == By::OtherLink || (query_.search.by == By::Link && !kind_of_link(query_.search.kind)))
        return "This link is not of an item, a skin or an outfit.";
    if (query_.search.by == By::Link) return "The shop does not have this one.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
