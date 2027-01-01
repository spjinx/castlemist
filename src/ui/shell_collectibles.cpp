/// @file
/// @brief Tools > Collectibles behind the shell's window (castlemist/ui/shell_collectibles.h).

#include "castlemist/ui/shell_collectibles.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>

#include <nlohmann/json.hpp>

#include "castlemist/extract/carried_item.h"
#include "castlemist/ui/preview_controls.h"

namespace castlemist::ui::shell {

using collect::Collectible;
using Which = collect::Kind;   // the shell has a Kind of its own: a file's

namespace {

constexpr UINT_PTR kWatchTimer = 1, kPictureTimer = 2, kProgressTimer = 3;
constexpr UINT kWatchMs = 1000, kPictureMs = 30, kProgressMs = 100;
constexpr size_t kPicturesWaiting = 160;   // what scrolled away meanwhile is let go of
constexpr size_t kPicturesAtOnce = 6;
constexpr int kModelJob = 1, kTextJob = 1, kPictureJob = 2;   // the text and the pictures have a worker of their own

double now_ms() {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

uint32_t picture_key(const Collectible& c) { return static_cast<uint32_t>(c.kind) << 28 | c.id; }

std::string day_text(int64_t time) {
    std::time_t t = static_cast<std::time_t>(time);
    std::tm day{};
    if (localtime_s(&day, &t) != 0) return {};
    char out[32];
    return std::string(out, std::strftime(out, sizeof out, "%Y-%m-%d", &day));
}

} // namespace

// ---------------------------------------------------------------- pure --

bool PublicLists::has(Which kind, uint32_t id) const { return std::ranges::binary_search(ids[static_cast<size_t>(kind)], id); }

std::optional<std::vector<uint32_t>> read_id_list(const std::string& json) {
    const auto j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_array() || j.empty()) return std::nullopt;
    std::vector<uint32_t> out;
    for (const auto& id : j) {
        if (!id.is_number_unsigned() || id.get<uint64_t>() > UINT32_MAX) return std::nullopt;
        out.push_back(id.get<uint32_t>());
    }
    std::ranges::sort(out);
    return out;
}

std::string write_public_lists(const PublicLists& lists) {
    nlohmann::json j;
    j["version"] = 1;
    j["time"] = lists.time;
    for (size_t k = 0; k < collect::kKinds; ++k) j["ids"][collect::public_lists(static_cast<Which>(k)).front()] = lists.ids[k];
    return j.dump();
}

std::optional<PublicLists> read_public_lists(const std::string& json) {
    const auto j = nlohmann::json::parse(json, nullptr, false);
    if (!j.is_object() || j.value("version", nlohmann::json()) != 1 || !j.contains("time") || !j["time"].is_number_integer() || !j.contains("ids") ||
        !j["ids"].is_object())
        return std::nullopt;
    PublicLists out;
    out.time = j["time"].get<int64_t>();
    for (size_t k = 0; k < collect::kKinds; ++k) {
        const char* name = collect::public_lists(static_cast<Which>(k)).front();
        auto ids = j["ids"].contains(name) ? read_id_list(j["ids"][name].dump()) : std::nullopt;
        if (!ids) return std::nullopt;
        out.ids[k] = std::move(*ids);
    }
    return out;
}

size_t group_count(Which kind) { return kind == Which::Mount ? collect::kMounts : kind == Which::Novelty ? collect::kSlots : 0; }

const char* group_name(Which kind, size_t group) {
    if (group >= group_count(kind)) return "";
    return kind == Which::Mount ? collect::mount_name(static_cast<collect::Mount>(group)) : collect::slot_name(static_cast<collect::Slot>(group));
}

std::shared_ptr<const NamedCollectibles> name_list(std::shared_ptr<const collect::Collectibles> list, std::vector<collect::Name> names) {
    auto out = std::make_shared<NamedCollectibles>();
    out->list = list->list;
    names.resize(out->list.size());
    out->keys.reserve(out->list.size());
    for (size_t i = 0; i < out->list.size(); ++i) {
        const Collectible& c = out->list[i];
        out->keys.push_back(lower_text(names[i].text + "\n" + collect::kind_word(c.kind) + "\n" + group_name(c.kind, c.group)));
    }
    out->names = std::move(names);
    return out;
}

CollectibleView view_collectibles(const NamedCollectibles& all, const CollectibleQuery& q, const PublicLists* lists) {
    using By = LinkSearch::By;
    CollectibleView out;
    if (q.search.by == By::OtherLink) return out;
    const auto found = [&](size_t i) {
        const Collectible& c = all.list[i];
        if (q.not_public && lists && lists->has(c.kind, c.id)) return false;
        switch (q.search.by) {
        case By::Link:
            if (q.search.kind == chat::kItemLinks) return c.item == q.search.id && c.kind != Which::Outfit;
            return q.search.kind == chat::kOutfitLinks && c.kind == Which::Outfit && c.id == q.search.id;
        case By::Id:
            if (c.id == q.search.id) return true;
            break;
        default: break;
        }
        return std::ranges::all_of(q.search.words, [&](const std::string& w) { return all.keys[i].find(w) != std::string::npos; });
    };
    if (q.not_public && !lists) return out;
    for (size_t i = 0; i < all.list.size(); ++i) {
        if (!found(i)) continue;
        const Collectible& c = all.list[i];
        const int kind = static_cast<int>(c.kind);
        ++out.all, ++out.kinds[static_cast<size_t>(kind)], ++out.groups[{kind, c.group}];
        // A pasted link shows what it is of, whatever is picked at the left.
        const bool here = (q.kind < 0 || q.kind == kind) && (q.group < 0 || q.group == c.group);
        if (here || q.search.by == By::Link) out.rows.push_back(static_cast<uint32_t>(i));
    }
    if (q.search.by == By::Id)   // the number itself before the names with that number in them
        std::ranges::stable_partition(out.rows, [&](uint32_t i) { return all.list[i].id == q.search.id; });
    return out;
}

// ---------------------------------------------------------------- tool --

struct CollectibleTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<std::atomic<size_t>> packs = std::make_shared<std::atomic<size_t>>(0);
    ToolWorker worker;     ///< the model picked, and the timers
    ToolWorker pictures;   ///< the grid's pictures, so a model never waits for them
    ~Impl() { *stop = true; }
};

const std::vector<std::string>& CollectibleTool::bodies() {
    static const std::vector<std::string> v = {"Human female", "Human male",     "Norn female",  "Norn male",  "Sylvari female",
                                               "Sylvari male", "Asura female", "Asura male", "Charr female", "Charr male"};
    return v;
}

CollectibleTool::CollectibleTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

CollectibleTool::~CollectibleTool() = default;

void CollectibleTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void CollectibleTool::start() {
    read();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void CollectibleTool::attach(HWND top) {
    if (!surface_) surface_ = ModelSurface::create(top);
    if (surface_ && model_) play();
    emit(View);
}

void CollectibleTool::read() {
    *impl_->stop = true;   // one of an archive that was closed
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    impl_->packs = std::make_shared<std::atomic<size_t>>(0);
    ++read_gen_, ++name_gen_;
    archive_ = host_.archive();
    list_.reset();
    all_.reset();
    view_ = {};
    pictures_ = char_editor::RecentCache<Picture>{kPicturesKept};
    wanted_.clear();
    shown_at_.clear();
    error_.clear();
    reading_ = naming_ = false;
    pick(-1);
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
        auto got = std::make_shared<collect::Collectibles>();
        std::shared_ptr<const NamedCollectibles> bare;
        try {
            *got = collect::load_collectibles([&](uint32_t file) { return source->read_pack(file); }, [&](size_t done) { *packs = done; },
                                              [&] { return stop->load(); });
            bare = name_list(got, {});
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
            list_ = got;
            all_ = bare;
            list();   // with its numbers, until the names are read
            name();
        };
    });
}

void CollectibleTool::name() {
    if (!list_) return;
    naming_ = true;
    epoch_ = host_.names_epoch();
    emit(Status);
    impl_->worker.run([this, list = list_, source = source_, known = host_.known_name, generation = ++name_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        std::shared_ptr<const NamedCollectibles> named;
        try {
            named = name_list(list, collect::name_collectibles(list->list, source->texts, known, [&] { return stop->load(); }));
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

void CollectibleTool::list() {
    if (!all_) return emit(Rows | Side | Status);
    if (const auto want = std::exchange(show_, std::nullopt)) {
        const auto it = std::ranges::find_if(all_->list, [&](const Collectible& c) { return c.kind == want->first && c.id == want->second; });
        if (it == all_->list.end()) {
            not_there_ = std::string(collect::kind_word(want->first)) + " " + std::to_string(want->second) + " is not in your game files any more.";
        } else {
            query_ = {};
            query_.kind = static_cast<int>(want->first);
            typed_.clear();
            view_ = view_collectibles(*all_, query_, lists_.get());
            const int row = static_cast<int>(std::ranges::find(view_.rows, static_cast<uint32_t>(it - all_->list.begin())) - view_.rows.begin());
            shown_at_.clear();
            emit(Rows | Side | Status);
            pick(row);
            if (on_shown) on_shown(row);
            return;
        }
    }
    view_ = view_collectibles(*all_, query_, lists_.get());
    shown_at_.clear();
    const auto at = picked_at_ < 0 ? view_.rows.end() : std::ranges::find(view_.rows, static_cast<uint32_t>(picked_at_));
    picked_row_ = at == view_.rows.end() ? -1 : static_cast<int>(at - view_.rows.begin());
    emit(Rows | Side | Status);
    if (query_.search.by == LinkSearch::By::Link && !view_.rows.empty() && picked_row_ < 0) return pick(0);
    show_picked();
}

std::vector<CollectibleTool::SideRow> CollectibleTool::side() const {
    std::vector<SideRow> out;
    out.push_back({-1, -1, "Everything", view_.all, query_.kind < 0});
    for (size_t k = 0; k < collect::kKinds; ++k) {
        const auto kind = static_cast<Which>(k);
        const int n = static_cast<int>(k);
        out.push_back({n, -1, collect::kind_name(kind), view_.kinds[k], query_.kind == n && query_.group < 0});
        for (size_t g = 0; g < group_count(kind); ++g) {
            const auto it = view_.groups.find({n, static_cast<int>(g)});
            out.push_back({n, static_cast<int>(g), group_name(kind, g), it == view_.groups.end() ? 0 : it->second,
                           query_.kind == n && query_.group == static_cast<int>(g)});
        }
    }
    return out;
}

void CollectibleTool::pick_side(int kind, int group) {
    if (kind == query_.kind && group == query_.group) return;
    query_.kind = kind, query_.group = group;
    list();
}

void CollectibleTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    query_.search = parse_link_search(typed);
    for (std::string& w : query_.search.words) w = lower_text(w);
    list();
}

void CollectibleTool::only_not_public(bool on) {
    if (on == query_.not_public) return;
    query_.not_public = on;
    if (on && !lists_) ask_public();
    list();
}

void CollectibleTool::ask_public() {
    if (asking_ || !host_.public_lists) return;
    asking_ = true;
    lists_note_.clear();
    impl_->worker.run([this, ask = host_.public_lists]() -> ToolWorker::Done {
        auto got = std::make_shared<Lists>();
        try {
            *got = ask();
        } catch (const std::exception&) {
        }
        return [this, got] {
            asking_ = false;
            if (got->lists) lists_ = got->lists;
            lists_note_ = got->note;
            if (!lists_ && lists_note_.empty()) lists_note_ = "The game's public list could not be read.";
            list();
        };
    });
}

CollectibleTool::Row CollectibleTool::row(size_t i) const {
    Row out;
    if (i >= view_.rows.size()) return out;
    const Collectible& c = all_->list[view_.rows[i]];
    const collect::Name& n = all_->names[view_.rows[i]];
    out.kind = static_cast<int>(c.kind);
    out.number = std::to_string(c.id);
    out.key = picture_key(c);
    out.locked = n.text.empty();
    if (!(out.locked && naming_)) out.name = collect::shown_name(n);
    return out;
}

const Collectible* CollectibleTool::at(size_t row) const { return row < view_.rows.size() ? &all_->list[view_.rows[row]] : nullptr; }

// ------------------------------------------------------------- pictures --

const CollectibleTool::Picture* CollectibleTool::picture(size_t row, int side) {
    if (row >= view_.rows.size()) return nullptr;
    if (std::exchange(side_, side) != side) {
        pictures_ = char_editor::RecentCache<Picture>{kPicturesKept};
        wanted_.clear();
    }
    const uint32_t i = view_.rows[row];
    shown_at_[i] = row;
    if (const Picture* there = pictures_.find(picture_key(all_->list[i]))) return there;
    std::erase(wanted_, i);
    wanted_.push_back(i);
    if (wanted_.size() > kPicturesWaiting) wanted_.erase(wanted_.begin());
    if (!drawing_ && !picture_timer_) {
        picture_timer_ = true;
        impl_->worker.set_timer(kPictureTimer, kPictureMs);
    }
    return nullptr;
}

void CollectibleTool::next_pictures() {
    picture_timer_ = false;
    if (drawing_ || !all_) return;
    // The newest first: they are what is on show. Icons before models, which take far longer.
    const bool map = host_.map_ready();
    std::vector<std::pair<uint32_t, Ask>> now;
    const auto take = [&](bool icon, size_t most) {
        for (size_t k = wanted_.size(); k-- > 0 && now.size() < most;) {
            const Collectible& c = all_->list[wanted_[k]];
            if ((c.icon != 0) != icon) continue;
            now.push_back({wanted_[k], {c, c.model(), 0, map}});
            wanted_.erase(wanted_.begin() + static_cast<std::ptrdiff_t>(k));
        }
    };
    take(true, kPicturesAtOnce);
    if (now.empty()) take(false, 1);
    if (now.empty()) return;
    drawing_ = true;
    std::shared_ptr<void> hold = map && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->pictures.post(kPictureJob, host_.dat_path(),
                         [this, now = std::move(now), icon = host_.picture, drawn = host_.drawn, side = side_, generation = read_gen_,
                          hold = std::move(hold)](Gw2Dat* dat) mutable -> ToolWorker::Done {
        auto out = std::make_shared<std::vector<std::pair<uint32_t, Picture>>>();
        for (const auto& [i, ask] : now) {
            Picture p;
            try {
                if (ask.what.icon) p = icon(dat, ask.what.icon, side);
                if (p.px.empty()) p = drawn(dat, ask, side);
            } catch (const std::exception&) {   // it stays without a picture
            }
            out->emplace_back(i, std::move(p));
        }
        hold.reset();
        return [this, out, side, generation] {
            drawing_ = false;
            if (generation == read_gen_ && side == side_ && all_)
                for (auto& [i, p] : *out) {
                    pictures_.put(picture_key(all_->list[i]), std::move(p));
                    if (const auto at = shown_at_.find(i); at != shown_at_.end() && on_row) on_row(at->second);
                }
            next_pictures();
        };
    });
}

// ------------------------------------------------------------- the picked --

bool CollectibleTool::picked_not_public() const {
    if (picked_at_ < 0 || !lists_) return false;
    const Collectible& c = all_->list[static_cast<size_t>(picked_at_)];
    return !lists_->has(c.kind, c.id);
}

std::optional<character::FavoriteThing> CollectibleTool::picked_thing() const {
    if (picked_at_ < 0 || !all_) return std::nullopt;
    const Collectible& c = all_->list[static_cast<size_t>(picked_at_)];
    const std::string& name = all_->names[static_cast<size_t>(picked_at_)].text;
    character::FavoriteThing t;
    t.kind = collectible_favorite_kind(c.kind);
    t.id = c.id;
    t.picture = c.icon;
    t.name = name;
    return t;
}

void CollectibleTool::show(collect::Kind kind, uint32_t id) {
    show_ = {kind, id};
    not_there_.clear();
    if (all_ && !reading_) list();
}

void CollectibleTool::pick(int row) {
    not_there_.clear();
    const int64_t at = row >= 0 && static_cast<size_t>(row) < view_.rows.size() ? int64_t{view_.rows[static_cast<size_t>(row)]} : -1;
    picked_row_ = at < 0 ? -1 : row;
    if (at == picked_at_ && at >= 0) return emit(Detail);
    picked_at_ = at;
    picked_ = {};
    ++text_gen_;
    show_picked();
    if (at >= 0)
        if (const uint32_t text = all_->list[static_cast<size_t>(at)].about_text; text && host_.text)
            impl_->pictures.post(kTextJob, host_.dat_path(), [this, text, read = host_.text, generation = text_gen_](Gw2Dat* dat) -> ToolWorker::Done {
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
    load_model();
}

static WikiKind wiki_kind(Which kind) {
    switch (kind) {
    case Which::Mount: return WikiKind::MountSkin;
    case Which::Mini: return WikiKind::Mini;
    case Which::Novelty: return WikiKind::Novelty;
    case Which::Glider: return WikiKind::Glider;
    case Which::Outfit: return WikiKind::Outfit;
    }
    return WikiKind::None;
}

void CollectibleTool::show_picked() {
    if (picked_at_ < 0 || !all_) {
        picked_ = {};
        return emit(Detail);
    }
    const Collectible& c = all_->list[static_cast<size_t>(picked_at_)];
    const collect::Name& n = all_->names[static_cast<size_t>(picked_at_)];
    Picked& p = picked_;
    p.any = true;
    p.title = n.text.empty() && naming_ ? std::string() : collect::shown_name(n);
    p.line = std::string(collect::kind_word(c.kind)) + " " + std::to_string(c.id);
    if (const std::string group = group_name(c.kind, c.group); !group.empty()) p.line += " \xC2\xB7 " + group;
    p.not_public = picked_not_public() ? "The game's public list does not have it." : "";
    p.link = c.link();
    p.link_note = p.link.empty() ? "The game's data names no item that gives it, so there is no chat link."
                  : c.kind == Which::Outfit ? "" : "The link is of the item that gives it.";
    p.models = c.models.size();
    p.model_at = std::min(p.model_at, p.models ? p.models - 1 : 0);
    p.worn = c.no_model == collect::NoModel::Worn;
    p.can_open = p.models > 0 || model_ != nullptr;
    p.files = p.models ? "Model file " + std::to_string(c.models[p.model_at]) : "";
    if (c.icon) p.files += (p.files.empty() ? "" : " \xC2\xB7 ") + std::string("Icon file ") + std::to_string(c.icon);
    p.key = picture_key(c);
    p.wiki = {wiki_kind(c.kind), c.id, n.text, c.item};
    emit(Detail);
}

void CollectibleTool::step_model(int by) {
    if (picked_.models < 2) return;
    const auto n = static_cast<int>(picked_.models);
    picked_.model_at = static_cast<size_t>(((static_cast<int>(picked_.model_at) + by) % n + n) % n);
    show_picked();
    load_model();
}

void CollectibleTool::set_body(int body) {
    if (body == body_ || body < 0 || static_cast<size_t>(body) >= bodies().size()) return;
    body_ = body;
    emit(Detail);
    if (picked_.worn) load_model();
}

void CollectibleTool::load_model() {
    const unsigned generation = ++model_gen_;
    loading_model_ = false;
    without_dyes_ = false;
    model_.reset();
    idle_ = -1;
    view_note_.clear();
    if (surface_) surface_->set_model(nullptr);
    if (picked_at_ < 0) return emit(View | Status);
    const Collectible& c = all_->list[static_cast<size_t>(picked_at_)];
    if (!c.has_model()) {
        view_note_ = collect::no_model_text(c.no_model);
        return emit(View | Status);
    }
    const bool map = host_.map_ready();
    const bool dressed = c.models.empty();
    const bool dyed = std::ranges::any_of(c.dyes, [](const collect::Dye& d) { return d.color != 0; });
    if (!map && (dressed || dyed)) without_dyes_ = true;
    if (!map && dressed) {
        view_note_ = "This one is put together with the content map, which is still being read.";
        return emit(View | Status);
    }
    Ask ask{c, dressed ? 0 : c.models[picked_.model_at], body_, map};
    loading_model_ = true;
    emit(View | Status);
    std::shared_ptr<void> hold = map && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->worker.post(kModelJob, host_.dat_path(),
                       [this, ask = std::move(ask), load = host_.model, generation, hold = std::move(hold)](Gw2Dat* dat) mutable -> ToolWorker::Done {
        const double t = now_ms();
        auto got = std::make_shared<Answer>();
        try {
            *got = load(dat, ask);
        } catch (const std::exception& e) {
            got->model.reset();
            got->note = std::string("The model did not load: ") + e.what();
        }
        hold.reset();
        return [this, got, generation, ms = now_ms() - t] {
            if (generation != model_gen_) return;
            loading_model_ = false;
            times_.model = ms;
            model_ = got->model;
            view_note_ = got->note;
            idle_ = got->clip;
            lo_ = got->lo;
            hi_ = got->hi;
            if (!model_ && view_note_.empty()) view_note_ = "The model did not load.";
            if (model_ && without_dyes_) view_note_ = "Its own colors come when the content map is read.";
            play();
            show_picked();
            emit(View | Status);
        };
    });
}

int CollectibleTool::standing_clip(const std::vector<std::pair<std::string, float>>& clips, const std::vector<extract::ClipShows>& shows,
                                   std::vector<extract::ClipVisTracks> vis, const std::vector<uint64_t>& bones) {
    std::vector<std::string> names;
    for (const auto& [name, seconds] : clips) {
        std::string n = name;
        while (!n.empty() && n.back() == ' ') n.pop_back();
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        names.push_back(std::move(n));
    }
    // On the ground first: a race, a mount, a creature with its weapon out.
    for (const char* want : {"ugmidle", "ummidle", "wgmidle"})
        for (size_t i = 0; i < names.size(); ++i)
            if (names[i] == want) return static_cast<int>(i);
    if (const int idle = preview::idle_clip(names); idle >= 0) return idle;
    using extract::ClipShows;
    const auto at_least = [&](size_t i, ClipShows least) { return i >= shows.size() || shows[i] >= least; };
    // A glider and many held things have a start (04), a loop (08) and an end (12).
    vis.resize(names.size());
    const int held = carried_clip(vis, [&](size_t i) { return std::string_view(names[i]); }, Carry::InHand, bones);
    if (held >= 0 && !names[static_cast<size_t>(held)].ends_with("04") && !names[static_cast<size_t>(held)].ends_with("12") &&
        at_least(static_cast<size_t>(held), ClipShows::Some))
        return held;
    int best = -1, best_rank = 0;
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == "zeropose") continue;
        const bool glides = names[i].starts_with("glider") && !names[i].starts_with("gliderback");   // that one is folded away
        if (!at_least(i, glides ? ClipShows::Some : ClipShows::Whole)) continue;
        const int rank = 1 + 2 * glides + names[i].ends_with("08");
        const auto longer = [&] { return clips[i].second > clips[static_cast<size_t>(best)].second; };
        if (best < 0 || rank > best_rank || (rank == best_rank && longer())) {
            best = static_cast<int>(i);
            best_rank = rank;
        }
    }
    return best;
}

/// Puts the model on show in the game's look, with its idle clip.
void CollectibleTool::play() {
    if (!surface_) return;
    surface_->set_model(model_);
    if (!model_) return;
    surface_->set_mode(surface_->shader_available() ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
    if (lo_ != hi_) surface_->frame_box(lo_.data(), hi_.data());
    if (idle_ >= surface_->clip_count()) idle_ = -1;
    if (idle_ >= 0) surface_->play_clip(idle_);
    if (idle_ >= 0 && !moving_) surface_->set_playing(false);
}

void CollectibleTool::set_moving(bool on) {
    if (on == moving_) return;
    moving_ = on;
    if (surface_ && idle_ >= 0) surface_->set_playing(on);
    emit(View);
}

std::string CollectibleTool::view_text() const {
    if (has_view()) return {};
    if (picked_at_ < 0) return row_count() ? "Click one to see it in 3D." : "";
    if (loading_model_) return "Loading the model...";
    if (model_ && !surface_) return "The 3D view could not be opened on this computer.";
    return view_note_;
}

void CollectibleTool::open_model() {
    if (picked_at_ < 0) return;
    const Collectible& c = all_->list[static_cast<size_t>(picked_at_)];
    if (!c.models.empty()) return host_.open_file(c.models[picked_.model_at]);
    if (model_) host_.open_made(std::make_shared<ModelPreview>(*model_), picked_.title, picked_.line);   // the viewer's own copy
}

void CollectibleTool::open_object() {
    if (picked_at_ >= 0) host_.open_object(all_->list[static_cast<size_t>(picked_at_)].place);
}

// --------------------------------------------------------------- the rest --

void CollectibleTool::timer(UINT_PTR id) {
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
        if (ready && without_dyes_) load_model();
    }
    if (list_ && !naming_ && host_.names_epoch() != epoch_) name();   // names were downloaded meanwhile
}

float CollectibleTool::progress() const {
    return reading_ && packs_total_ ? std::min(1.0f, static_cast<float>(*impl_->packs) / static_cast<float>(packs_total_)) : -1.0f;
}

std::string CollectibleTool::status() const {
    if (!not_there_.empty()) return not_there_;
    if (reading_) return "Reading the game's content...";
    if (!error_.empty()) return error_;
    if (!all_) return {};
    if (query_.not_public && asking_) return "Asking the game's web API for its public list...";
    std::string out = format_count(view_.rows.size()) + (view_.rows.size() == 1 ? " entry" : " entries");
    if (view_.rows.size() != all_->list.size()) out += " of " + format_count(all_->list.size());
    if (naming_) return out + " \xC2\xB7 reading the names...";
    if (query_.not_public && lists_) out += " \xC2\xB7 public list of " + day_text(lists_->time);
    if (query_.not_public && !lists_note_.empty()) out += " \xC2\xB7 " + lists_note_;
    return out;
}

std::string CollectibleTool::empty_text() const {
    if (reading_) return "Reading the list...";
    if (!error_.empty()) return error_;
    if (query_.not_public && !lists_) return asking_ ? "Asking the game's web API for its public list..." : lists_note_;
    using By = LinkSearch::By;
    if (query_.search.by == By::OtherLink) return query_.search.link.ok ? "This link is not of a collectible." : "This is not a chat link that can be read.";
    if (query_.search.by == By::Link) return "No collectible has this link.";
    return "Nothing matches.";
}

} // namespace castlemist::ui::shell
