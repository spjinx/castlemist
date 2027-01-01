/// @file
/// @brief The model of World > Find a prop (castlemist/ui/shell_prop_finder.h).

#include "castlemist/ui/shell_prop_finder.h"

#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <exception>
#include <mutex>
#include <thread>
#include <utility>

#include "castlemist/core/write_atomic.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_manifests.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui::shell {
namespace {

using std::chrono::milliseconds;

constexpr int kPlacesJob = 1, kMapsJob = 1;
constexpr UINT_PTR kStepTimer = 1, kNameTimer = 2, kWatchTimer = 3, kPictureTimer = 4, kUsesTimer = 5;
constexpr UINT kNameMs = 350, kWatchMs = 500, kPictureMs = 60, kUsesMs = 600;
constexpr int kNameTries = 40;          // a name that never comes is not asked for ever
constexpr int kUsesTries = 20;
constexpr size_t kPicturesKept = 1000;
constexpr size_t kPicturesWanted = 40;  // no window shows more rows
constexpr unsigned kSaveThreads = 6;

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

std::string whole(float v) {
    if (!std::isfinite(v)) return "?";
    const long long n = std::llround(v);
    return (n < 0 ? "-" : "") + format_count(static_cast<size_t>(n < 0 ? -n : n));
}

} // namespace

// -------------------------------------------------------------------- pure --

PropMapTitle prop_map_title(const format::MapNames& names, uint32_t file) {
    PropMapTitle t;
    t.name = names.file_label(file);
    if (t.name.empty()) {
        t.name = names.file_codename(file);
        t.codename = !t.name.empty();
    }
    if (t.name.empty()) t.name = "Map file " + std::to_string(file);
    std::vector<std::string> others;
    for (const format::MapName* m : names.by_file(file)) {
        t.ids += (t.ids.empty() ? "" : ", ") + std::to_string(m->map_id);
        const std::string& n = m->name;
        // The label can say more than the name: "Fractals of the Mists · map 1177".
        if (n.empty() || n == names.file_name(file) || n == t.name || std::ranges::find(others, n) != others.end()) continue;
        others.push_back(n);
    }
    constexpr size_t kNamed = 3;
    const size_t shown = others.size() > kNamed ? kNamed - 1 : others.size();   // "and 1 more" could be its name
    for (size_t i = 0; i < shown; ++i) t.also += (i == 0 ? "Also " : i + 1 == others.size() ? " and " : ", ") + others[i];
    if (shown < others.size()) t.also += " and " + format_count(others.size() - shown) + " more";
    return t;
}

uint32_t named_map_file(const format::MapNames& names, const std::vector<uint32_t>& ids) {
    const auto named = std::ranges::find_if(ids, [&](uint32_t f) { return !names.by_file(f).empty(); });
    return named != ids.end() ? *named : ids.empty() ? 0 : ids.front();
}

std::string prop_count_text(size_t places, size_t maps) { return counted(places, "place", "places") + " on " + counted(maps, "map", "maps"); }

std::string prop_place_text(const world::PropPlace& p) {
    std::string s = world::turn_text(p.turn);
    const auto add = [&s](const std::string& more) { s += (s.empty() ? "" : ", ") + more; };
    if (std::isfinite(p.size)) {
        const long long n = std::llround(p.size * 100);
        std::string size = std::to_string(n / 100);
        if (n % 100) {
            size += "." + std::to_string(100 + n % 100).substr(1);
            if (size.back() == '0') size.pop_back();
        }
        add("size " + size);
    }
    if (!p.state.empty()) add(p.state);
    if (!p.clip.empty()) add("plays \"" + p.clip + "\"");
    return s;
}

std::string prop_position_text(const std::array<float, 3>& pos) { return whole(pos[0]) + ",  " + whole(pos[1]) + ",  " + whole(pos[2]); }

std::string prop_table_name(uint32_t file) { return "castlemist-places-of-" + std::to_string(file) + ".csv"; }

std::string on_no_map_text() { return "It stands on no map. Plants strewn over the ground are not counted."; }

// ---------------------------------------------------------------- the tool --

struct PropFinderTool::Impl {
    using Stop = std::shared_ptr<std::atomic<bool>>;
    Stop places = std::make_shared<std::atomic<bool>>(false);
    Stop save = std::make_shared<std::atomic<bool>>(false);
    std::unique_ptr<MapPropPictures> maker;
    MapPropCache<MapPropPicture> pictures{kPicturesKept};
    bool picture_timer = false;
    ToolWorker maps, files;   ///< the index, and the map files: one does not wait for the other
    static void fresh(Stop& stop) {
        *stop = true;
        stop = std::make_shared<std::atomic<bool>>(false);
    }
    ~Impl() { *places = *save = true; }
};

PropFinderTool::PropFinderTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->maps.on_timer = [this](UINT_PTR id) { timer(id); };
}
PropFinderTool::~PropFinderTool() = default;

void PropFinderTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

bool PropFinderTool::same_source() const { return host_.archive() == archive_ && host_.index() == index_; }

void PropFinderTool::clear() {
    ++generation_;
    stop_saving();
    impl_->maker.reset();
    impl_->pictures.clear();
    placed_.clear();
    at_.clear();
    list_.clear();
    work_ = {};
    searching_ = false;
    name_tries_.clear();
    name_rows_.clear();
    missed_.clear();
    note_.clear();
    shown_ = Shown::Nowhere;
    set_model(0, 0);
}

void PropFinderTool::start() {
    clear();
    archive_ = host_.archive();
    index_ = host_.index();
    host_.want_map_names();
    map_serial_ = host_.map_names_serial();
    impl_->maps.set_timer(kWatchTimer, kWatchMs);
    state_ = host_.dat_path().empty() ? State::NoArchive : !index_ ? State::NoIndex : State::Reading;
    emit(Models | Status);
    if (state_ != State::Reading) return;
    impl_->maps.run([this, generation = generation_, placed = host_.placed]() -> ToolWorker::Done {
        auto got = std::make_shared<std::optional<std::vector<db::PlacedModel>>>(placed());
        return [this, generation, got] {
            if (generation != generation_) return;
            state_ = *got ? State::Ready : State::OldIndex;
            if (*got) {
                placed_ = std::move(**got);
                at_.reserve(placed_.size());
                for (size_t i = 0; i < placed_.size(); ++i) at_.emplace(placed_[i].base_id, static_cast<uint32_t>(i));
                list();
            }
            emit(Models | Status);
            if (const uint32_t base = std::exchange(want_base_, 0); base && *got) show(base, std::exchange(want_map_, 0));
        };
    });
}

void PropFinderTool::show(uint32_t base, uint32_t map_file) {
    want_base_ = base;
    want_map_ = map_file;
    if (state_ != State::Ready || !same_source()) return;   // start() comes back to it
    want_base_ = want_map_ = 0;
    if (!filter_.empty()) {
        filter_.clear();
        list();
    }
    set_model(base, map_file);
    emit(Models | Status);
}

std::string PropFinderTool::status() const {
    if (save_left()) return "Reading the maps for the table: " + format_count(save_done_) + " of " + format_count(save_total_);
    if (state_ == State::Reading) return "Reading the list of props...";
    if (searching_) return "Searching...";
    if (reading_places_) return "Reading the map...";
    if (!note_.empty()) return note_;
    return state_ == State::Ready && host_.map_names().empty() ? "Reading the map names..." : std::string();
}

std::string PropFinderTool::message() const {
    switch (state_) {
    case State::NoArchive: return needs_dat();
    case State::NoIndex: return needs_index();
    case State::OldIndex: return "The index does not know what stands on the maps. " + menu_place("file.update-index") + " brings it up to date.";
    case State::Reading: return "Reading the list of props...";
    case State::Ready: break;
    }
    if (!list_.empty() || searching_) return {};
    if (filter_.empty()) return "No map has a prop.";
    return parse_manifest_search(filter_).by == ManifestSearch::By::Text ? "No prop has that in its name." : "No prop has that number.";
}

// --------------------------------------------------------------- the models --

/// "12345" is a file id or else a base id; "file:12345" and "base:12345" say which.
std::vector<uint32_t> PropFinderTool::number_hits(const ManifestSearch& s) const {
    using By = ManifestSearch::By;
    std::vector<uint32_t> out;
    for (const uint32_t base : {s.by == By::Any || s.by == By::File ? host_.base_of_file(s.id) : 0, s.by == By::Any || s.by == By::Base ? s.id : 0})
        if (base && host_.is_model(base) && std::ranges::find(out, base) == out.end()) out.push_back(base);
    return out;
}

void PropFinderTool::set_filter(const std::string& typed) {
    if (typed == filter_) return;
    filter_ = typed;
    list();
}

void PropFinderTool::list() {
    work_ = {};
    searching_ = false;
    if (state_ != State::Ready) return;
    const ManifestSearch s = parse_manifest_search(filter_);
    if (s.by == ManifestSearch::By::Nothing) return show_list({}, true);
    if (s.by != ManifestSearch::By::Text) {
        const std::vector<uint32_t> hits = number_hits(s);
        show_list(hits, false);
        // One that stands nowhere is still an answer.
        if (!hits.empty() && model_ != hits.front()) set_model(hits.front(), 0);
        return;
    }
    names_.clear();
    guesses_.clear();
    names_epoch_ = host_.names_epoch();
    work_ = host_.search(s.text, names_, guesses_);
    searching_ = true;
    impl_->maps.set_timer(kStepTimer, 1);
    emit(Status);
}

void PropFinderTool::show_list(std::vector<uint32_t> bases, bool all) {
    searching_ = false;
    list_.clear();
    if (all) {
        list_.resize(placed_.size());
        for (size_t i = 0; i < list_.size(); ++i) list_[i] = static_cast<uint32_t>(i);
    } else {
        for (const uint32_t base : bases)
            if (const auto it = at_.find(base); it != at_.end()) list_.push_back(it->second);
        std::ranges::sort(list_);   // most places first, as placed_ is
        list_.erase(std::ranges::unique(list_).begin(), list_.end());
    }
    name_rows_.clear();
    missed_.clear();
    emit(Models | Status);
}

std::string PropFinderTool::models_line() const {
    if (state_ != State::Ready) return {};
    return counted(list_.size(), "model", "models") + (list_.size() == placed_.size() ? " on the maps" : " found");
}

PropFinderTool::ModelRow PropFinderTool::model_row(size_t at) {
    ModelRow r;
    if (at >= list_.size()) return r;
    const db::PlacedModel& m = placed_[list_[at]];
    r.base = m.base_id;
    r.line = prop_count_text(m.placements, m.maps);
    const RowName n = host_.name(m.base_id, true);
    if (n.pending) {
        if (int& tries = name_tries_[m.base_id]; tries < kNameTries) {
            ++tries;
            if (name_rows_.empty()) impl_->maps.set_timer(kNameTimer, kNameMs);
            name_rows_.push_back(at);
        }
    } else {
        name_tries_.erase(m.base_id);
        r.name = n.text;
        r.guess = n.guess || n.folder;
    }
    if (r.name.empty()) r.name = "File " + std::to_string(m.file_id);
    r.picture = impl_->pictures.find(m.base_id);
    if (!r.picture) {
        missed_.push_back(at);
        if (!std::exchange(impl_->picture_timer, true)) impl_->maps.set_timer(kPictureTimer, kPictureMs);
    }
    return r;
}

/// What came, and what the rows on show still lack: the last ones asked for, from the top down.
void PropFinderTool::take_pictures() {
    impl_->picture_timer = false;
    if (state_ != State::Ready) return;
    if (!impl_->maker && host_.pictures) impl_->maker = host_.pictures(kPicture);
    if (!impl_->maker) return missed_.clear();
    std::vector<uint32_t> come;
    for (MapPropPicture& p : impl_->maker->take()) {
        const uint32_t base = p.model;
        come.push_back(base);
        impl_->pictures.put(base, std::move(p));
    }
    std::vector<size_t> rows;
    for (auto it = missed_.rbegin(); it != missed_.rend() && rows.size() < kPicturesWanted; ++it)
        if (*it < list_.size() && std::ranges::find(rows, *it) == rows.end()) rows.push_back(*it);
    std::ranges::sort(rows);
    std::vector<MapPropWant> wanted;
    std::vector<size_t> still;
    for (const size_t row : rows) {
        const db::PlacedModel& m = placed_[list_[row]];
        if (std::ranges::find(come, m.base_id) != come.end()) continue;
        if (impl_->pictures.has(m.base_id)) continue;
        MapPropWant w;
        w.model = m.base_id;
        w.file_id = m.file_id;
        wanted.push_back(std::move(w));
        still.push_back(row);
    }
    missed_ = still;
    impl_->maker->want(wanted);
    if (!wanted.empty()) {
        impl_->picture_timer = true;
        impl_->maps.set_timer(kPictureTimer, kPictureMs);
    }
    if (on_model_row)
        for (const size_t row : rows)
            if (row < list_.size() && std::ranges::find(come, placed_[list_[row]].base_id) != come.end()) on_model_row(row);
}

int PropFinderTool::picked_model_row() const {
    const auto it = at_.find(model_);
    if (!model_ || it == at_.end()) return -1;
    const auto row = std::ranges::lower_bound(list_, it->second);
    return row != list_.end() && *row == it->second ? static_cast<int>(row - list_.begin()) : -1;
}

void PropFinderTool::pick_model(int row) {
    if (row < 0 || static_cast<size_t>(row) >= list_.size()) return;
    const uint32_t base = placed_[list_[static_cast<size_t>(row)]].base_id;
    if (base != model_) set_model(base, 0);
}

std::string PropFinderTool::picked_name() const {
    if (!model_) return {};
    const RowName n = host_.name(model_, true);
    if (!n.text.empty() && !n.pending) return (n.guess || n.folder ? "~ " : "") + n.text;
    return "File " + std::to_string(model_files_.empty() ? 0 : model_files_.front());
}

std::string PropFinderTool::picked_line() const {
    if (!model_ || model_files_.empty()) return {};
    std::string s = "file " + std::to_string(model_files_.front());
    if (const auto it = at_.find(model_); it != at_.end()) s += ", " + prop_count_text(placed_[it->second].placements, placed_[it->second].maps);
    return s;
}

void PropFinderTool::open_picked() {
    if (model_ && same_source()) host_.open(model_);
}

// ----------------------------------------------------------------- its maps --

void PropFinderTool::set_model(uint32_t base, uint32_t map_file) {
    ++model_generation_;
    model_ = base;
    model_files_ = base ? host_.file_ids(base) : std::vector<uint32_t>();
    std::ranges::sort(model_files_);
    maps_.clear();
    map_files_.clear();
    uses_.clear();
    uses_tries_ = 0;
    reading_maps_ = false;
    note_.clear();
    map_ = -1;
    read_places();   // drops the last model's
    if (base && at_.contains(base)) read_maps(map_file);
    else if (base) read_uses();
    emit(Models | Maps | Places | Status);
}

void PropFinderTool::read_maps(uint32_t map_file) {
    reading_maps_ = true;
    impl_->maps.post(kMapsJob, "", [this, generation = model_generation_, base = model_, map_file, maps_of = host_.maps_of](Gw2Dat*) -> ToolWorker::Done {
        auto got = std::make_shared<std::vector<db::MapPlacement>>(maps_of(base));
        return [this, generation, got, map_file] {
            if (generation != model_generation_) return;
            reading_maps_ = false;
            maps_ = std::move(*got);
            name_map_files();
            // The map asked for, else the one the Map Window shows, else the one with the most.
            int row = maps_.empty() ? -1 : 0;
            for (const uint32_t want : {host_.open_map ? host_.open_map() : 0u, map_file})
                if (const uint32_t map = want ? host_.base_of_file(want) : 0)
                    if (const auto it = std::ranges::find(maps_, map, &db::MapPlacement::map_base_id); it != maps_.end()) row = static_cast<int>(it - maps_.begin());
            pick_map(row);
            emit(Maps | Places | Status);
        };
    });
}

void PropFinderTool::name_map_files() {
    map_files_.clear();
    for (const db::MapPlacement& m : maps_) map_files_.push_back(named_map_file(host_.map_names(), host_.file_ids(m.map_base_id)));
}

bool PropFinderTool::on_open_map(size_t row) const {
    const uint32_t open = host_.open_map ? host_.open_map() : 0;
    return open && row < maps_.size() && host_.base_of_file(open) == maps_[row].map_base_id;
}

void PropFinderTool::read_uses() {
    if (!model_ || at_.contains(model_)) return;
    bool waiting = false;
    std::vector<std::string> now = host_.uses(model_, waiting);
    if (waiting && ++uses_tries_ < kUsesTries) impl_->maps.set_timer(kUsesTimer, kUsesMs);
    if (now == uses_) return;
    uses_ = std::move(now);
    emit(Maps);
}

PropFinderTool::MapRow PropFinderTool::map_row(size_t at) const {
    MapRow r;
    if (at >= maps_.size()) return r;
    r.file = map_files_[at];
    r.title = prop_map_title(host_.map_names(), r.file);
    r.count = format_count(maps_[at].placements);
    r.open = on_open_map(at);
    return r;
}

std::string PropFinderTool::maps_text() const {
    if (!model_ || !maps_.empty()) return {};
    if (reading_maps_) return "Reading...";
    if (at_.contains(model_)) return "The index could not be read.";
    std::string s = on_no_map_text();
    if (!uses_.empty()) s += "\n\nIt is used by:";
    for (const std::string& u : uses_) s += "\n" + u;
    return s;
}

WikiThing PropFinderTool::picked_map_page() const {
    if (map_ < 0) return {};
    const std::string& name = host_.map_names().file_name(map_files_[static_cast<size_t>(map_)]);
    if (name.empty()) return {};
    return {WikiKind::Map, 0, name};
}

void PropFinderTool::pick_map(int row) {
    if (row < 0 || static_cast<size_t>(row) >= maps_.size() || (row == map_ && (places_ || reading_places_))) return;
    map_ = row;
    note_.clear();
    read_places();
    emit(Maps | Places | Status);
}

// --------------------------------------------------------------- its places --

void PropFinderTool::read_places() {
    ++place_generation_;
    Impl::fresh(impl_->places);
    places_.reset();
    places_error_.clear();
    place_ = -1;
    shown_ = Shown::Nowhere;
    fly_when_read_ = false;
    reading_places_ = map_ >= 0;
    if (!reading_places_) return;
    impl_->files.post(kPlacesJob, host_.dat_path(),
                      [this, generation = place_generation_, map = map_files_[static_cast<size_t>(map_)], files = model_files_, read = host_.places,
                       stop = impl_->places](Gw2Dat* dat) -> ToolWorker::Done {
        auto got = std::make_shared<std::optional<world::PropPlaces>>();
        std::string error;
        try {
            *got = read(dat, map, files, stop.get());
        } catch (const std::exception& e) {
            error = e.what();
        }
        return [this, generation, got, error] {
            if (generation != place_generation_) return;
            reading_places_ = false;
            places_error_ = error;
            if (*got) places_ = std::make_unique<world::PropPlaces>(std::move(**got));
            place_ = place_count() ? 0 : -1;
            const bool go = std::exchange(fly_when_read_, false);
            emit(Places | Status);
            if (go) fly();
        };
    });
}

PropFinderTool::PlaceRow PropFinderTool::place_row(size_t at) const {
    if (at >= place_count()) return {};
    const world::PropPlace& p = places_->places[at];
    return {format_count(at + 1), prop_position_text(p.pos), prop_place_text(p)};
}

std::string PropFinderTool::places_text() const {
    if (map_ < 0 || place_count()) return {};
    if (reading_places_) return "Reading the map...";
    if (!places_error_.empty()) return "The map could not be read: " + places_error_;
    return "This map file has none.";   // the index is of an older archive
}

void PropFinderTool::pick_place(int row) {
    if (row < 0 || static_cast<size_t>(row) >= place_count() || row == place_) return;
    place_ = row;
    emit(Places);
}

void PropFinderTool::fly() {
    fly_when_read_ = reading_places_;
    if (place_ < 0 || !same_source()) return;
    const size_t row = static_cast<size_t>(map_);
    shown_ = Shown::Flown;
    flown_map_ = maps_[row].map_base_id;
    host_.fly(map_files_[row], places_->places[static_cast<size_t>(place_)]);
    note_ = "Place " + format_count(static_cast<size_t>(place_) + 1) + " of " + format_count(place_count()) + " in the Map Window. N and P there go to the next and the previous one.";
    emit(Maps | Status);
}

void PropFinderTool::show_on_world_map() {
    if (place_ < 0 || !host_.world_map) return;
    shown_ = Shown::World;
    const uint32_t file = map_files_[static_cast<size_t>(map_)];
    WorldMapTool::Spots s;
    s.name = picked_name();
    s.map = prop_map_title(host_.map_names(), file).name;
    s.map_file = file;
    for (const world::PropPlace& p : places_->places) s.at.push_back(p.pos);
    s.current = place_;
    // The World map may outlive this window: it has its own copy of what it shows.
    s.open = [fly = host_.fly, file, all = std::make_shared<const std::vector<world::PropPlace>>(places_->places)](size_t i) {
        if (i < all->size()) fly(file, (*all)[i]);
    };
    host_.world_map(std::move(s));
}

void PropFinderTool::step(int by) {
    if (place_ < 0) return;
    pick_place(static_cast<int>(map_prop_step(static_cast<size_t>(place_), place_count(), by)));
    if (shown_ == Shown::Flown) return fly();
    if (shown_ == Shown::World && host_.world_spot && !host_.world_spot(map_files_[static_cast<size_t>(map_)], static_cast<size_t>(place_))) shown_ = Shown::Nowhere;
}

bool PropFinderTool::step_flown(int by) {
    if (place_ < 0 || flown_map_ != maps_[static_cast<size_t>(map_)].map_base_id || !on_open_map(static_cast<size_t>(map_))) return false;
    shown_ = Shown::Flown;
    step(by);
    return true;
}

// ---------------------------------------------------------------- the table --

void PropFinderTool::stop_saving() {
    Impl::fresh(impl_->save);
    if (!save_left()) return;
    save_total_ = save_done_ = 0;
    note_ = "The table was not saved.";
    emit(Status);
}

void PropFinderTool::save_table(const std::filesystem::path& file) {
    if (save_left() || maps_.empty() || !same_source()) return;
    struct Work {
        std::string dat_path;
        std::vector<uint32_t> files;   ///< the model's
        struct Map {
            uint32_t file = 0;
            std::string ids, name;
            std::vector<world::PropPlace> places;
        };
        std::vector<Map> maps;
        std::filesystem::path to;
    };
    auto work = std::make_shared<Work>();
    work->dat_path = host_.dat_path();
    work->files = model_files_;
    work->to = file;
    for (const uint32_t f : map_files_) {
        const PropMapTitle t = prop_map_title(host_.map_names(), f);
        work->maps.push_back({f, t.ids, t.name, {}});
    }
    Impl::fresh(impl_->save);
    save_total_ = work->maps.size();
    save_done_ = 0;
    note_.clear();
    emit(Status);
    impl_->files.run([this, work, stop = impl_->save, read = host_.places, post = impl_->files.poster()]() -> ToolWorker::Done {
        std::string error;
        std::mutex mutex;
        try {
            Gw2Dat dat;
            bool open = true;
            try {
                load_dat_file(dat, work->dat_path);
            } catch (const std::exception&) {
                open = false;
            }
            std::atomic<size_t> next{0};
            std::vector<std::jthread> threads;
            for (size_t t = 0; t < std::min<size_t>(kSaveThreads, work->maps.size()); ++t)
                threads.emplace_back([&] {
                    for (size_t i; !*stop && (i = next++) < work->maps.size();) {
                        try {
                            auto got = read(open ? &dat : nullptr, work->maps[i].file, work->files, stop.get());
                            if (got) work->maps[i].places = std::move(got->places);
                        } catch (const std::exception& e) {
                            const std::lock_guard<std::mutex> lock(mutex);
                            if (error.empty()) error = e.what();
                            *stop = true;
                        }
                        post([this, stop] {
                            if (*stop || stop != impl_->save || !save_left()) return;
                            if (save_done_ + 1 < save_total_) ++save_done_, emit(Status);   // the last one is the file itself
                        });
                    }
                });
            threads.clear();   // joins
            if (error.empty() && *stop) return nullptr;
        } catch (const std::exception& e) {
            error = e.what();
        }
        size_t places = 0;
        if (error.empty()) {
            std::vector<world::PropPlaceRow> rows;
            for (const Work::Map& m : work->maps)
                for (const world::PropPlace& p : m.places) rows.push_back({m.file, m.ids, m.name, p});
            places = rows.size();
            core::write_atomic(work->to, world::prop_places_csv(rows), error);
        }
        return [this, stop, places, maps = work->maps.size(), error] {
            if (stop != impl_->save) return;
            save_total_ = save_done_ = 0;
            note_ = error.empty() ? "The table is saved: " + prop_count_text(places, maps) + "." : "The table was not saved: " + error;
            emit(Status);
        };
    });
}

// ------------------------------------------------------------------- timers --

void PropFinderTool::timer(uintptr_t id) {
    if (id == kStepTimer) {
        if (!searching_) return;
        if (host_.names_epoch() != names_epoch_) return list();   // what it reads was replaced
        try {
            if (work_.run_for(milliseconds(10))) return impl_->maps.set_timer(kStepTimer, 1);
        } catch (const std::exception&) {   // out of memory: what was found is listed
        }
        work_ = {};
        names_.insert(names_.end(), guesses_.begin(), guesses_.end());
        return show_list(std::exchange(names_, {}), false);
    }
    if (id == kNameTimer) {
        std::vector<size_t> rows = std::exchange(name_rows_, {});
        std::ranges::sort(rows);
        rows.erase(std::ranges::unique(rows).begin(), rows.end());
        for (const size_t row : rows)
            if (row < list_.size() && on_model_row) on_model_row(row);
        return;
    }
    if (id == kPictureTimer) return take_pictures();
    if (id == kUsesTimer) return read_uses();
    if (id != kWatchTimer) return;
    // Another archive or index came while the window is open: what is picked stays when it is the same archive.
    if (!same_source()) {
        want_base_ = host_.archive() == archive_ ? model_ : 0;
        return start();
    }
    if (const uint64_t now = host_.map_names_serial(); now != map_serial_) {
        map_serial_ = now;
        name_map_files();
        emit(Maps | Status);
    }
    impl_->maps.set_timer(kWatchTimer, kWatchMs);
}

} // namespace castlemist::ui::shell
