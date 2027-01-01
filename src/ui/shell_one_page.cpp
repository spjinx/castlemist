/// @file
/// @brief Tools > All about it without its window (castlemist/ui/shell_one_page.h).

#include "castlemist/ui/shell_one_page.h"
#include "castlemist/ui/shell_windows.h"

#include "castlemist/format/content_map.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_content_tree.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <stdexcept>

namespace castlemist::ui::shell {
namespace {

constexpr UINT_PTR kWatchTimer = 1, kSearchTimer = 2;
constexpr UINT kWatchMs = 1000, kSearchMs = 150;
constexpr int kMakeJob = 1, kSearchJob = 2, kViewJob = 3;
constexpr size_t kIconsKept = 3000, kIconsAtOnce = 16, kWayKept = 200;

double now_ms() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// What the maker keeps between two pages. Only its worker touches it.
struct Asked {
    std::shared_ptr<const format::MapNames> maps;
    std::unique_ptr<OneArchive> archive;
};

} // namespace

struct OnePageTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    std::shared_ptr<ContentTreeSource> source;
    std::shared_ptr<Asked> asked;
    ToolWorker packs, lists, maker, pictures, view;
    ~Impl() { *stop = true; }
};

OnePageTool::OnePageTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->maker.on_timer = [this](UINT_PTR id) { timer(id); };
    impl_->maker.on_content_map = [this] {
        remake();
        load_view();
    };
}
OnePageTool::~OnePageTool() = default;

void OnePageTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

const OnePage& OnePageTool::page() const {
    static const OnePage none;
    return page_ ? *page_ : none;
}

void OnePageTool::start() {
    archive_ = host_.archive();
    fresh();
    impl_->maker.set_timer(kWatchTimer, kWatchMs);
}

void OnePageTool::attach(HWND top) {
    if (!surface_) surface_ = ModelSurface::create(top);
    shown_ = {};
    load_view();
}

// Another archive, or the first: nothing of the old one stays.
void OnePageTool::fresh() {
    ++life_;
    *impl_->stop = true;
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    facts_ = {};
    icons_.clear();
    icons_wanted_.clear();
    drawing_ = reading_a_ = reading_b_ = making_ = false;
    impl_->asked = std::make_shared<Asked>();
    impl_->source = host_.source ? std::shared_ptr<ContentTreeSource>(host_.source()) : nullptr;
    if (impl_->source && host_.prepare) host_.prepare(impl_->maker.window());
    epoch_ = host_.names_epoch();
    shown_ = {};
    if (at_ >= 0) show(at_);
    else emit(~0u);
}

void OnePageTool::timer(UINT_PTR id) {
    if (id == kSearchTimer) return run_search();
    if (id != kWatchTimer) return;
    impl_->maker.set_timer(kWatchTimer, kWatchMs);
    if (const uint64_t now = host_.archive(); now != archive_) {
        archive_ = now;
        return fresh();
    }
    if (const uint64_t now = host_.names_epoch(); now != epoch_ || (host_.map_ready() && !had_map_)) {
        epoch_ = now;
        remake();
        if (!typed_.empty() && !searching_) run_search();
    }
}

// --------------------------------------------------------------- the way --

void OnePageTool::go(const PageThing& thing) {
    if (!thing || (at_ >= 0 && way_[static_cast<size_t>(at_)] == thing)) return;
    way_.resize(static_cast<size_t>(at_ + 1));
    titles_.resize(way_.size());
    if (way_.size() >= kWayKept) way_.erase(way_.begin()), titles_.erase(titles_.begin());
    way_.push_back(thing);
    titles_.emplace_back();
    show(static_cast<int>(way_.size()) - 1);
}
void OnePageTool::back() {
    if (can_back()) show(at_ - 1);
}
void OnePageTool::forward() {
    if (can_forward()) show(at_ + 1);
}
std::string OnePageTool::back_name() const { return can_back() ? titles_[static_cast<size_t>(at_ - 1)] : std::string(); }
std::string OnePageTool::forward_name() const { return can_forward() ? titles_[static_cast<size_t>(at_ + 1)] : std::string(); }

void OnePageTool::show(int at) {
    at_ = at;
    asked_at_ = now_ms();
    times_.clear();
    open_.clear();
    want_picture_ = false;
    page_.reset();
    lines_.clear();
    load_view();
    remake();
    read_more();
    emit(Page | Status);
}

// ------------------------------------------------------------- the parts --

// The packs and what is made of them on one worker, the lists one after the other on the second.
void OnePageTool::read_more() {
    if (at_ < 0 || !impl_->source) return;
    const auto next = [&](bool packs) {
        for (const OnePart p : part_order(way_[static_cast<size_t>(at_)]))
            if ((p == OnePart::Packs || p == OnePart::Web) == packs && !facts_.has(p)) return read(packs, p);
    };
    if (!reading_a_) next(true);
    if (!reading_b_) next(false);
}

void OnePageTool::read(bool packs, OnePart part) {
    (packs ? reading_a_ : reading_b_) = true;
    (packs ? part_a_ : part_b_) = part;
    (packs ? impl_->packs : impl_->lists)
        .post(0, part == OnePart::Markers ? host_.dat_path() : std::string(),
              [this, packs, part, life = life_, stop = impl_->stop, source = impl_->source, markers = host_.markers, have = facts_](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<OneFacts>(have);
        got->errors.clear();
        OneSource from;
        from.read_pack = [source](uint32_t file) { return source->read_pack(file); };
        from.texts = source->texts;
        if (dat && markers) from.markers = [dat, markers](const std::function<bool()>& s) { return markers(*dat, s); };
        const bool done = read_one_part(part, from, *got, [stop] { return stop->load(); });
        return [this, got, packs, part, life, done] {
            if (life != life_) return;
            (packs ? reading_a_ : reading_b_) = false;
            if (!done) return emit(Status);
            take(*got, part);
            remake();
            read_more();
            emit(Status);
        };
    });
}

void OnePageTool::take(const OneFacts& from, OnePart part) {
    switch (part) {
    case OnePart::Links: facts_.links = from.links; break;
    case OnePart::Packs: facts_.packs = from.packs, facts_.skills = from.skills, facts_.creatures = from.creatures, facts_.tips = from.tips; break;
    case OnePart::Recipes: facts_.recipes = from.recipes; break;
    case OnePart::Achievements: facts_.achievements = from.achievements; break;
    case OnePart::GemStore: facts_.gems = from.gems; break;
    case OnePart::Collectibles: facts_.collectibles = from.collectibles; break;
    case OnePart::MoreSkins: facts_.more = from.more; break;
    case OnePart::Stories: facts_.stories = from.stories; break;
    case OnePart::Forms: facts_.forms = from.forms; break;
    case OnePart::Markers: facts_.markers = from.markers; break;
    case OnePart::Web: facts_.web = from.web; break;
    }
    facts_.read |= 1u << static_cast<int>(part);
    facts_.errors.insert(facts_.errors.end(), from.errors.begin(), from.errors.end());
    times_.emplace_back(part_word(part), now_ms() - asked_at_);
}

// -------------------------------------------------------------- the page --

void OnePageTool::remake() {
    if (at_ < 0 || !impl_->source) return;
    const PageThing& thing = way_[static_cast<size_t>(at_)];
    if (making_ && making_for_ == thing) {   // one at a time: it is made again when this one is there
        again_ = true;
        return;
    }
    making_ = true;
    again_ = false;
    making_for_ = thing;
    had_map_ = host_.map_ready();
    std::shared_ptr<void> hold = had_map_ && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->maker.post(kMakeJob, host_.dat_path(),
                      [this, generation = ++make_gen_, life = life_, thing, facts = facts_, map = had_map_, hold = std::move(hold), source = impl_->source, asked = impl_->asked,
                       known = host_.known_name, maps = host_.maps(), make = host_.make](Gw2Dat* dat) mutable -> ToolWorker::Done {
        auto page = std::make_shared<OnePage>();
        try {
            if (make) {
                *page = make(thing, facts);
            } else {
                if (!dat) throw std::runtime_error("The archive could not be opened.");
                if (!asked->archive || asked->maps != maps) {
                    asked->maps = maps;
                    asked->archive = std::make_unique<OneArchive>(source->texts, known, maps);
                }
                *page = make_one_page(thing, facts, asked->archive->ask(*dat, map));
            }
        } catch (const std::exception& e) {
            page->thing = thing;
            page->title = "This page did not open";
            page->line = e.what();
        }
        hold.reset();
        return [this, generation, life, page] {
            if (life != life_ || generation != make_gen_) return;
            making_ = false;
            if (!page_) times_.emplace_back("page", now_ms() - asked_at_);
            set_page(std::move(*page));
            if (again_) remake();
        };
    });
}

void OnePageTool::set_page(OnePage page) {
    page_ = std::move(page);
    titles_[static_cast<size_t>(at_)] = page_->title;
    lay_out();
    load_view();
    emit(Page | Status);
}

void OnePageTool::lay_out() {
    lines_.clear();
    if (!page_) return;
    for (size_t s = 0; s < page_->sections.size(); ++s) {
        const OneSection& x = page_->sections[s];
        lines_.push_back({Line::Kind::Title, s, 0, x.title, x.waits});
        const bool all = open_.contains(x.kind) || x.rows.size() <= kFolded + 1;
        const size_t n = all ? x.rows.size() : kFolded;
        for (size_t r = 0; r < n; ++r) lines_.push_back({Line::Kind::Row, s, r, {}, false});
        if (!all) lines_.push_back({Line::Kind::More, s, 0, "Show all " + std::to_string(x.rows.size()), false});
        else if (x.more) lines_.push_back({Line::Kind::More, s, 0, "and " + std::to_string(x.more) + " more", false});
    }
}

const OneRow* OnePageTool::row(size_t line) const {
    if (!page_ || line >= lines_.size() || lines_[line].kind != Line::Kind::Row) return nullptr;
    return &page_->sections[lines_[line].section].rows[lines_[line].row];
}

void OnePageTool::unfold(size_t line) {
    if (!page_ || line >= lines_.size() || lines_[line].kind != Line::Kind::More) return;
    if (!open_.insert(page_->sections[lines_[line].section].kind).second) return;
    lay_out();
    emit(Page);
}

void OnePageTool::click(size_t line) {
    const OneRow* r = row(line);
    if (!r) return;
    if (r->page) return go(PageThing(r->page));   // a copy: the row goes with its page
    open_row(line);
}

void OnePageTool::open_row(size_t line) {
    const OneRow* r = row(line);
    if (!r) return;
    const OneRow what = *r;
    switch (what.opens) {
    case OneRow::Opens::Nothing: break;
    case OneRow::Opens::Window:
        if (host_.open_window) host_.open_window(what.window);
        break;
    case OneRow::Opens::File: host_.open_file(what.file); break;
    case OneRow::Opens::Map: host_.open_map(what.file, what.at); break;
    case OneRow::Opens::Object:
        if (host_.open_object) host_.open_object(what.object);
        break;
    }
}

void OnePageTool::open_home() {
    if (!page_) return;
    const PageThing thing = page_->thing;
    if (thing.kind == character::kFileKind) host_.open_file(static_cast<uint32_t>(thing.id));
    else if (thing.kind == page::kMap && page_->map) host_.open_map(page_->map, std::nullopt);
    else if (!page_->home.empty() && host_.open_window) host_.open_window(thing);
}

void OnePageTool::open_view() {
    if (!page_) return;
    if (const uint32_t file = has_view() ? page_->model : page_->picture) host_.open_file(file);
    else if (page_->map) host_.open_map(page_->map, std::nullopt);
}

// ------------------------------------------------------------- the search --

void OnePageTool::search(const std::string& typed) {
    if (typed == typed_) return;
    typed_ = typed;
    ++search_gen_;
    enter_waits_ = false;
    searching_ = !typed_.empty();
    if (searching_) impl_->maker.set_timer(kSearchTimer, kSearchMs);
    else impl_->maker.kill_timer(kSearchTimer), found_.clear();
    emit(Found);
}

void OnePageTool::run_search() {
    if (typed_.empty()) return;
    const bool map = host_.map_ready();
    std::shared_ptr<void> hold = map && host_.hold_map ? host_.hold_map() : nullptr;
    impl_->maker.post(kSearchJob, host_.dat_path(),
                      [this, generation = search_gen_, typed = typed_, map, hold = std::move(hold), known = host_.known_name, maps = host_.maps()](Gw2Dat* dat) mutable -> ToolWorker::Done {
        const auto names = map ? cmap::text_names() : std::make_shared<const cmap::ContentTextNames>();
        auto got = std::make_shared<std::vector<OneFound>>(
            find_one_page(typed, *names, maps.get(), [dat](uint32_t file) { return dat && OneArchive::has_file(*dat, file); }, known));
        hold.reset();
        return [this, got, generation] {
            if (generation != search_gen_) return;
            searching_ = false;
            found_ = std::move(*got);
            emit(Found);
            if (enter_waits_) enter();
        };
    });
}

void OnePageTool::pick_found(size_t at) {
    if (at >= found_.size()) return;
    const PageThing thing = found_[at].thing;
    search("");
    go(thing);
}

void OnePageTool::enter() {
    enter_waits_ = searching_;
    if (!searching_) pick_found(0);
}

// -------------------------------------------------------------- pictures --

const OnePageTool::Picture* OnePageTool::icon(uint32_t file, int side) {
    if (!file) return nullptr;
    if (std::exchange(icon_side_, side) != side) {
        icons_.clear();
        icons_wanted_.clear();
    }
    if (const auto it = icons_.find(file); it != icons_.end()) return it->second.px.empty() ? nullptr : &it->second;
    if (std::ranges::find(icons_wanted_, file) == icons_wanted_.end()) icons_wanted_.push_back(file);
    next_icon();
    return nullptr;
}

void OnePageTool::next_icon() {
    if (drawing_ || icons_wanted_.empty() || !impl_->source) return;
    drawing_ = true;
    const std::vector<uint32_t> files(icons_wanted_.begin(), icons_wanted_.begin() + static_cast<std::ptrdiff_t>(std::min(kIconsAtOnce, icons_wanted_.size())));
    impl_->pictures.post(0, host_.dat_path(), [this, files, draw = host_.picture, side = icon_side_, life = life_](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<std::vector<Picture>>(files.size());
        for (size_t i = 0; i < files.size(); ++i) {
            try {
                (*got)[i] = draw(dat, files[i], side);
            } catch (const std::exception&) {   // the row stays without one
            }
        }
        return [this, files, got, side, life] {
            if (life != life_) return;
            drawing_ = false;
            if (side != icon_side_) return next_icon();
            if (icons_.size() > kIconsKept) icons_.clear();
            for (size_t i = 0; i < files.size(); ++i) icons_[files[i]] = std::move((*got)[i]);
            std::erase_if(icons_wanted_, [&](uint32_t f) { return std::ranges::find(files, f) != files.end(); });
            if (on_icon)
                for (const uint32_t file : files) on_icon(file);
            next_icon();
        };
    });
}

// ------------------------------------------------------------ at the left --

bool OnePageTool::has_view() const { return surface_ && surface_->has_model(); }
bool OnePageTool::can_switch() const { return page_ && page_->picture && (page_->model || page_->made); }

void OnePageTool::switch_view() {
    if (!can_switch()) return;
    want_picture_ = !want_picture_;
    load_view();
}

void OnePageTool::load_view() {
    Shown now;
    if (page_ && !(want_picture_ && page_->picture)) {
        now.model = page_->model;
        if (!now.model && page_->made && host_.map_ready()) now.made = page_->made->id, now.made_kind = static_cast<int>(page_->made->kind);
    }
    if (page_ && !now.model && now.made_kind < 0) now.picture = page_->picture, now.map = page_->picture ? 0 : page_->map;
    if (now == shown_) return emit(View);
    shown_ = now;
    const unsigned generation = ++view_gen_;
    loading_ = now != Shown{};
    model_.reset();
    large_.reset();
    view_note_.clear();
    if (surface_) surface_->set_model(nullptr);
    if (now.model || now.made_kind >= 0) {
        CollectibleTool::Ask ask;
        ask.file = now.model;
        if (page_->made) ask.what = *page_->made;
        ask.map = host_.map_ready();
        std::shared_ptr<void> hold = ask.map && host_.hold_map ? host_.hold_map() : nullptr;
        impl_->view.post(kViewJob, host_.dat_path(), [this, ask = std::move(ask), load = host_.model, generation, hold = std::move(hold)](Gw2Dat* dat) mutable -> ToolWorker::Done {
            auto got = std::make_shared<Answer>();
            try {
                *got = load(dat, ask);
            } catch (const std::exception& e) {
                got->model.reset();
                got->note = std::string("The model did not open: ") + e.what();
            }
            hold.reset();
            return [this, got, generation] {
                if (generation != view_gen_) return;
                loading_ = false;
                model_ = got->model;
                view_note_ = model_ ? "" : got->note.empty() ? "The model did not open." : got->note;
                if (!model_ && page_ && page_->picture) {   // a picture says more than that sentence
                    want_picture_ = true;
                    return load_view();
                }
                if (surface_ && model_) {
                    surface_->set_model(model_);
                    surface_->set_mode(surface_->shader_available() ? ModelSurface::Mode::Shader : ModelSurface::Mode::Full);
                    if (got->lo != got->hi) surface_->frame_box(got->lo.data(), got->hi.data());
                    if (got->clip >= 0 && got->clip < surface_->clip_count()) surface_->play_clip(got->clip);
                }
                emit(View | Status);
            };
        });
    } else if (now.picture || now.map) {
        impl_->view.post(kViewJob, host_.dat_path(), [this, now, draw = host_.picture, draw_map = host_.map_picture, generation](Gw2Dat* dat) -> ToolWorker::Done {
            auto got = std::make_shared<Picture>();
            try {
                *got = now.picture ? draw(dat, now.picture, kLargeSide) : draw_map ? draw_map(dat, now.map, kLargeSide) : Picture{};
            } catch (const std::exception&) {   // said below
            }
            return [this, got, generation, map = now.map] {
                if (generation != view_gen_) return;
                loading_ = false;
                if (!got->px.empty()) large_ = got;
                else view_note_ = map ? "The map could not be drawn." : "The picture did not open.";
                emit(View | Status);
            };
        });
    }
    emit(View | Status);
}

std::string OnePageTool::view_text() const {
    if (has_view() || large_) return {};
    if (loading_) return shown_.map ? "Drawing the map..." : "Loading...";
    if (!view_note_.empty()) return view_note_;
    if (model_ && !surface_) return "The 3D view could not be opened on this computer.";
    if (!page_ || page_->waits()) return {};
    return page_->made ? "Its model needs the content map, which is still being read." : "No picture or model.";
}

std::string OnePageTool::status() const {
    if (!impl_->source) return needs_dat();
    if (at_ < 0) return {};
    if (page_ && page_->sure && !page_->there) return "Your game files do not have this.";
    if (reading_a_ || reading_b_) {
        std::string out = "Reading ";
        if (reading_b_) out += part_word(part_b_);
        if (reading_a_) out += std::string(reading_b_ ? " and " : "") + part_word(part_a_);
        return out + "... The page fills as they come.";
    }
    if (!host_.map_ready()) return "The content map is still being read. The page fills when it is there.";
    if (!facts_.errors.empty()) return facts_.errors.front();
    return "This is all that the game files say. \"~\" marks what is likely, not proven.";
}

std::string OnePageTool::times() const {
    std::string out;
    for (const auto& [what, ms] : times_) out += (out.empty() ? "" : "; ") + what + " " + std::to_string(std::lround(ms)) + " ms";
    return out;
}

} // namespace castlemist::ui::shell
