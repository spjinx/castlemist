/// @file
/// @brief Tools > Files nothing uses (castlemist/ui/shell_unused.h): the window's model.

#include "castlemist/ui/shell_unused.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <exception>
#include <functional>

#include <nlohmann/json.hpp>

#include "castlemist/core/write_atomic.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_catalog.h"

namespace castlemist::ui::shell {
namespace {

using extract::LinkGraph;
using extract::UnusedReport;
using std::chrono::milliseconds;

constexpr int kPickJob = 1;
constexpr UINT_PTR kStepTimer = 1, kNameTimer = 2, kWatchTimer = 3, kSmallTimer = 4, kProgressTimer = 5;
constexpr UINT kNameMs = 350, kWatchMs = 500, kSmallMs = 40, kProgressMs = 200;
constexpr int kNameTries = 40;               // a name that never comes is not asked for ever
constexpr size_t kSmallBatch = 6;            // small pictures between two looks at what is on show
constexpr size_t kSmallKept = 1000;
constexpr size_t kRowsOnShow = 60;           // no window shows more
constexpr int kPictureLane = 0, kModelLane = 1;
constexpr uint32_t kPreviewBytes = 48u << 20;

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

bool draws(Kind k) { return is_mesh_kind(k) || kind_def(k).tone == kTextures; }

} // namespace

// -------------------------------------------------------------------- pure --

UnusedList list_unused(const UnusedReport& r, const UnusedQuery& q) {
    using By = ManifestSearch::By;
    UnusedList out;
    std::vector<uint8_t> label_hit, group_hit;
    if (q.search.by == By::Text) {
        for (const std::string& l : r.labels) label_hit.push_back(lower(l).find(q.search.text) != std::string::npos);
        for (size_t g = 0; g < extract::kUnusedGroups; ++g)
            group_hit.push_back(lower(extract::unused_group_name(static_cast<extract::UnusedGroup>(g))).find(q.search.text) != std::string::npos);
    }
    const auto hit = [&](const UnusedReport::Item& i) {
        switch (q.search.by) {
        case By::Nothing: return true;
        case By::Invalid: return false;
        case By::Text:
            return label_hit[i.label] || group_hit[static_cast<size_t>(i.group)] || lower(i.lists).find(q.search.text) != std::string::npos ||
                   std::ranges::binary_search(q.name_hits, i.base);
        default: return manifest_id_matches(q.search, 0, i.file_id, i.base);
        }
    };
    for (uint32_t t = 0; t < r.tops.size(); ++t) {
        const UnusedReport::Top& top = r.tops[t];
        const auto items = std::span(r.items).subspan(top.first, top.count);
        const bool itself = hit(items[0]);
        if (!itself && std::ranges::none_of(items.subspan(1), hit)) continue;
        ++out.all;
        ++out.counts[static_cast<size_t>(items[0].group)];
        if (q.group != kAllGroups && q.group != static_cast<int>(items[0].group)) continue;
        out.tops.push_back(t);
        if (!itself) out.inside.push_back(t);
        out.files += top.count;
        out.bytes += top.bytes;
    }
    // Equal ones stay by file id, as the tops are.
    const auto order = [&](auto&& less) {
        std::ranges::stable_sort(out.tops, [&](uint32_t a, uint32_t b) { return q.ascending ? less(a, b) : less(b, a); });
    };
    const auto item = [&](uint32_t t) -> const UnusedReport::Item& { return r.items[r.tops[t].first]; };
    switch (q.column) {
    case UnusedColumn::FileId: order([&](uint32_t a, uint32_t b) { return item(a).file_id < item(b).file_id; }); break;
    case UnusedColumn::Type: order([&](uint32_t a, uint32_t b) { return r.labels[item(a).label] < r.labels[item(b).label]; }); break;
    case UnusedColumn::Size: order([&](uint32_t a, uint32_t b) { return r.tops[a].bytes < r.tops[b].bytes; }); break;
    case UnusedColumn::Lists: order([&](uint32_t a, uint32_t b) { return item(a).lists < item(b).lists; }); break;
    }
    return out;
}

std::string spoken_time(double seconds) {
    const auto s = static_cast<size_t>(std::max(0.0, seconds) + 0.5);
    const std::string rest = counted(s % 60, "second", "seconds");
    return s < 60 ? rest : counted(s / 60, "minute", "minutes") + (s % 60 ? " " + rest : "");
}

// --------------------------------------------------------------- the window --

struct UnusedTool::Impl {
    // Of the pass or the reading that goes on: a new one gets its own.
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);
    std::shared_ptr<std::atomic<float>> progress = std::make_shared<std::atomic<float>>(-1.0f);
    ToolWorker worker;
    std::array<ToolWorker, 2> small;   // the rows' small pictures, a thread per lane
    void fresh() {
        *stop = true;
        stop = std::make_shared<std::atomic<bool>>(false);
        progress = std::make_shared<std::atomic<float>>(-1.0f);
    }
    ~Impl() { *stop = true; }
};

UnusedTool::Host UnusedTool::app_host() {
    Host h;
    const ManifestTool::Host same = ManifestTool::app_host();
    h.dat_path = same.dat_path;
    h.archive = same.archive;
    h.local_dat = same.local_dat;
    h.name = same.name;
    h.search = same.search;
    h.open = same.open;
    h.revision = [] { return db::bound_archive(); };
    h.index = [] { return readable_index(); };
    h.tables = [](SharedList<MftData>& entries, SharedList<MftFileIdData>& ids) {
        if (!g_app || !g_app->dat_loaded) return;
        entries = g_app->data_gw2.mft_data_list;
        ids = g_app->data_gw2.mft_file_id_data_list;
    };
    h.rows = [](std::vector<db::CatalogInput>& rows) { return db::load_catalog_inputs(rows) == nullptr; };
    h.struct_template = [] { return tpl::get_or_auto_load(); };
    h.cache = [] {
        wchar_t exe[MAX_PATH] = L"";
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        return std::filesystem::path(exe).parent_path() / "file_links.bin";
    };
    h.program = [path = h.dat_path] { return std::filesystem::path(path()).parent_path() / "Gw2-64.exe"; };
    return h;
}

UnusedTool::UnusedTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

UnusedTool::~UnusedTool() {
    if (picked_.can_play) snd::stop_voices();
}

void UnusedTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void UnusedTool::set_state(State s) {
    state_ = s;
    emit(Status);
}

void UnusedTool::clear() {
    ++generation_;
    ++small_generation_;
    impl_->fresh();
    report_.reset();
    list_ = {};
    rows_.clear();
    unfolded_.clear();
    work_ = {};
    listing_ = false;
    lanes_ = {};
    small_.clear();
    small_order_.clear();
    name_rows_.clear();
    name_tries_.clear();
    pick(-1);
}

void UnusedTool::start() {
    clear();
    archive_ = host_.archive();
    index_ = host_.index();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
    if (host_.dat_path().empty()) state_ = State::NoArchive;
    else if (!index_ || host_.revision().empty()) state_ = State::NoIndex;
    else state_ = State::Reading;
    emit(Files | Status);
    if (state_ != State::Reading) return;
    impl_->worker.run([this, generation = generation_, cache = host_.cache(), revision = host_.revision()]() -> ToolWorker::Done {
        auto links = std::make_shared<LinkGraph>();
        const bool ok = extract::load_links(*links, cache, revision);
        return [this, generation, links, ok] {
            if (generation != generation_) return;
            if (ok) make_report(links, true);
            else set_state(State::Ask);
        };
    });
}

void UnusedTool::scan() {
    if (busy() || state_ == State::NoArchive || state_ == State::NoIndex) return;
    if (!same_archive() || host_.index() != index_) return start();
    clear();
    state_ = State::Scanning;
    emit(Files | Status);
    impl_->worker.set_timer(kProgressTimer, kProgressMs);
    extract::LinkScanInput in;
    in.dat_path = host_.dat_path();
    in.archive = host_.revision();
    host_.tables(in.entries, in.ids);
    impl_->worker.run([this, generation = generation_, in = std::move(in), rows_of = host_.rows, cache = host_.cache(), stop = impl_->stop,
                       progress = impl_->progress]() mutable -> ToolWorker::Done {
        auto links = std::make_shared<LinkGraph>();
        std::string error;
        bool ok = false;
        try {
            std::vector<db::CatalogInput> rows;
            if (rows_of(rows)) in.closed = extract::closed_entries(in.entries.size(), rows);
            rows = {};
            ok = extract::scan_links(in, *links, *stop, error, [&](size_t done, size_t all) {
                *progress = all ? static_cast<float>(done) / static_cast<float>(all) : 0.0f;
            });
            // A folder that cannot be written only means that the next time takes as long.
            std::string unsaved;
            if (ok) extract::save_links(*links, cache, unsaved);
        } catch (const std::exception& e) {
            ok = false;
            error = e.what();
        }
        return [this, generation, links, ok, error] {
            if (generation != generation_) return;
            if (ok) return make_report(links, false);
            error_ = error;
            set_state(State::Failed);
        };
    });
}

void UnusedTool::cancel() {
    if (state_ != State::Scanning) return;
    clear();
    state_ = State::Ask;
    emit(Files | Status);
}

void UnusedTool::make_report(std::shared_ptr<LinkGraph> links, bool from_cache) {
    if (!same_archive()) return start();
    set_state(State::Reading);
    struct Tables {
        SharedList<MftData> entries;
        SharedList<MftFileIdData> ids;
    };
    auto tables = std::make_shared<Tables>();
    host_.tables(tables->entries, tables->ids);
    extract::UnusedSources in;
    in.dat_path = host_.dat_path();
    in.program = host_.program();
    in.local_dat = host_.local_dat();
    impl_->worker.run([this, generation = generation_, links, tables, in = std::move(in), rows_of = host_.rows, template_of = host_.struct_template,
                       stop = impl_->stop, from_cache]() mutable -> ToolWorker::Done {
        auto report = std::make_shared<UnusedReport>();
        std::string error;
        try {
            const auto tpl = template_of ? template_of() : nullptr;
            in.links = links.get();
            in.entries = tables->entries;
            in.ids = tables->ids;
            in.struct_template = tpl.get();
            if (links->entries() != tables->entries.size()) error = "The kept list is of another Gw2.dat.";
            else if (!rows_of(in.rows)) error = "The index could not be read.";
            else *report = extract::make_unused_report(std::move(in), stop.get());
        } catch (const std::exception& e) {
            error = e.what();
        }
        return [this, generation, report, error, from_cache] {
            if (generation != generation_) return;
            error_ = error;
            // What was kept does not fit: as if there were none.
            if (!error.empty()) return set_state(from_cache ? State::Ask : State::Failed);
            report_ = report;
            state_ = State::Ready;
            list();
        };
    });
}

float UnusedTool::progress() const { return state_ == State::Scanning ? impl_->progress->load() : -1.0f; }

// ---------------------------------------------------------------- the files --

void UnusedTool::list() {
    if (!report_) return;
    hits_.clear();
    guesses_.clear();
    work_ = {};
    if (query_.search.by != ManifestSearch::By::Text) return show_list();
    listing_ = true;
    work_ = host_.search(query_.search.text, hits_, guesses_);
    impl_->worker.set_timer(kStepTimer, 1);
    emit(Status);
}

void UnusedTool::show_list() {
    listing_ = false;
    query_.name_hits = std::move(hits_);
    query_.name_hits.insert(query_.name_hits.end(), guesses_.begin(), guesses_.end());
    std::ranges::sort(query_.name_hits);
    list_ = list_unused(*report_, query_);
    unfolded_ = {list_.inside.begin(), list_.inside.end()};   // what was looked for is on show
    fill_rows();
    emit(Files | Detail | Status);
}

void UnusedTool::fill_rows() {
    rows_.clear();
    picked_row_ = -1;
    for (uint32_t t : list_.tops) {
        const UnusedReport::Top& top = report_->tops[t];
        const uint32_t shown = unfolded_.contains(t) ? top.count : 1;
        for (uint32_t i = top.first; i < top.first + shown; ++i) {
            if (picked_item_ == static_cast<int>(i)) picked_row_ = static_cast<int>(rows_.size());
            rows_.push_back({i, t});
        }
    }
    for (Lane& l : lanes_) l.wanted.clear();
    name_rows_.clear();
}

void UnusedTool::unfold(size_t at) {
    if (at >= rows_.size() || report_->tops[rows_[at].top].count < 2) return;
    const uint32_t top = rows_[at].top;
    if (!unfolded_.erase(top)) unfolded_.insert(top);
    fill_rows();
    emit(Files | Detail);
}

std::vector<UnusedTool::Tab> UnusedTool::tabs() const {
    std::vector<Tab> out;
    if (!report_) return out;
    // The kinds there are at all, also those the search leaves nothing of.
    std::array<bool, extract::kUnusedGroups> has{};
    for (const UnusedReport::Top& t : report_->tops) has[static_cast<size_t>(report_->items[t.first].group)] = true;
    out.push_back({kAllGroups, "Everything", list_.all});
    for (size_t g = 0; g < has.size(); ++g)
        if (has[g]) out.push_back({static_cast<int>(g), extract::unused_group_name(static_cast<extract::UnusedGroup>(g)), list_.counts[g]});
    return out;
}

void UnusedTool::pick_group(int group) {
    if (group == query_.group) return;
    query_.group = group;
    list();
}

void UnusedTool::filter_files(const std::string& typed) {
    filter_ = typed;
    query_.search = parse_manifest_search(typed);
    list();
}

void UnusedTool::sort_by(UnusedColumn column) {
    query_.ascending = query_.column == column ? !query_.ascending : column != UnusedColumn::Size;   // the largest first
    query_.column = column;
    list();
}

UnusedTool::Row UnusedTool::row(size_t at) {
    Row r;
    if (at >= rows_.size()) return r;
    const Line line = rows_[at];
    const UnusedReport::Item& f = report_->items[line.item];
    const UnusedReport::Top& top = report_->tops[line.top];
    r.member = line.item != top.first;
    r.type = report_->labels[f.label];
    r.tone = kind_def(f.kind).tone;
    r.kind = static_cast<int>(f.group);
    r.file_id = std::to_string(f.file_id);
    r.size = format_size(r.member ? f.size : top.bytes);
    r.lists = f.lists;
    if (!r.member && top.count > 1) {
        r.can_unfold = true;
        r.unfolded = unfolded_.contains(line.top);
        r.note = top.ring == top.count ? "These " + format_count(top.count) + " files only use each other"
                                       : "with " + counted(top.count - 1, "file", "files") + " only it uses";
    }
    const RowName n = host_.name(f.base, true);
    if (n.pending) {
        if (int& tries = name_tries_[f.base]; tries < kNameTries) {
            ++tries;
            if (name_rows_.empty()) impl_->worker.set_timer(kNameTimer, kNameMs);
            name_rows_.push_back(at);
        }
    } else {
        name_tries_.erase(f.base);
        r.name = n.text;
        r.guess = n.guess || n.folder;
    }
    if (r.name.empty()) r.name = "File " + r.file_id;
    return r;
}

const ripper::ImageRgba* UnusedTool::small_picture(size_t at, int side) {
    if (at >= rows_.size()) return nullptr;
    if (std::exchange(small_side_, side) != side) {
        small_.clear();
        small_order_.clear();
    }
    const UnusedReport::Item& f = report_->items[rows_[at].item];
    if (!draws(f.kind) || f.size > kPreviewBytes) return nullptr;
    if (const auto it = small_.find(f.base); it != small_.end()) {
        small_order_.splice(small_order_.begin(), small_order_, it->second.place);
        return it->second.picture.px.empty() ? nullptr : &it->second.picture;
    }
    Lane& lane = lanes_[static_cast<size_t>(is_mesh_kind(f.kind) ? kModelLane : kPictureLane)];
    if (lane.wanted.empty() && !lane.drawing) impl_->worker.set_timer(kSmallTimer, kSmallMs);
    lane.wanted.push_back(at);
    return nullptr;
}

void UnusedTool::draw_more(int lane) {
    Lane& l = lanes_[static_cast<size_t>(lane)];
    if (l.drawing || !report_) return;
    // Rows asked for long ago were scrolled past; they ask again when they come back.
    if (l.wanted.size() > kRowsOnShow) l.wanted.erase(l.wanted.begin(), l.wanted.end() - kRowsOnShow);
    std::ranges::sort(l.wanted, std::greater<>());   // from the top down
    struct Wanted {
        size_t row = 0;
        uint32_t base = 0, file = 0;
        ripper::ImageRgba picture;
    };
    auto batch = std::make_shared<std::vector<Wanted>>();
    while (!l.wanted.empty() && batch->size() < (lane == kModelLane ? 1 : kSmallBatch)) {
        const size_t at = l.wanted.back();
        l.wanted.pop_back();
        if (at >= rows_.size()) continue;
        const UnusedReport::Item& f = report_->items[rows_[at].item];
        if (small_.contains(f.base)) {   // drawn meanwhile, for a row that moved
            if (on_row) on_row(at);
            continue;
        }
        if (std::ranges::find(*batch, f.base, &Wanted::base) == batch->end()) batch->push_back({at, f.base, f.file_id, {}});
    }
    if (batch->empty()) return;
    l.drawing = true;
    impl_->small[static_cast<size_t>(lane)].post(0, host_.dat_path(), [this, lane, batch, side = small_side_, generation = small_generation_](Gw2Dat* dat) -> ToolWorker::Done {
        for (Wanted& w : *batch) {
            try {
                if (dat) w.picture = draw_file_picture(*dat, w.file, lane == kModelLane, side).picture;
            } catch (const std::exception&) {   // it stays without one
            }
        }
        return [this, lane, batch, side, generation] {
            if (generation != small_generation_) return;
            lanes_[static_cast<size_t>(lane)].drawing = false;
            if (side != small_side_) return draw_more(lane);
            for (Wanted& w : *batch) {
                small_order_.push_front(w.base);
                small_[w.base] = {std::move(w.picture), small_order_.begin()};
            }
            while (small_.size() > kSmallKept) {
                small_.erase(small_order_.back());
                small_order_.pop_back();
            }
            for (const Wanted& w : *batch)
                if (w.row < rows_.size() && report_->items[rows_[w.row].item].base == w.base && on_row) on_row(w.row);
            draw_more(lane);
        };
    });
}

void UnusedTool::timer(UINT_PTR id) {
    if (id == kStepTimer) {
        if (!listing_) return;
        try {
            if (work_.run_for(milliseconds(10))) return impl_->worker.set_timer(kStepTimer, 1);
        } catch (const std::exception&) {   // out of memory: what was found is listed
        }
        work_ = {};
        return show_list();
    }
    if (id == kNameTimer) {
        std::vector<size_t> rows = std::exchange(name_rows_, {});
        std::ranges::sort(rows);
        rows.erase(std::ranges::unique(rows).begin(), rows.end());
        for (size_t row : rows)
            if (row < rows_.size() && on_row) on_row(row);
        return;
    }
    if (id == kSmallTimer) {
        draw_more(kPictureLane);
        return draw_more(kModelLane);
    }
    if (id == kProgressTimer) {
        if (state_ != State::Scanning) return;
        impl_->worker.set_timer(kProgressTimer, kProgressMs);
        return emit(Status);
    }
    if (id != kWatchTimer) return;
    // Another archive or index came while the window is open. A pass on the same archive goes on.
    if (!same_archive() || (state_ != State::Scanning && host_.index() != index_)) return start();
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

// ---------------------------------------------------------- the file picked --

void UnusedTool::pick(int row) {
    picked_row_ = row >= 0 && static_cast<size_t>(row) < rows_.size() ? row : -1;
    picked_item_ = picked_row_ < 0 ? -1 : static_cast<int>(rows_[static_cast<size_t>(picked_row_)].item);
    show_picked();
}

void UnusedTool::show_picked() {
    const unsigned generation = ++pick_generation_;
    if (picked_.can_play) snd::stop_voices();
    picked_ = {};
    sound_ = {};
    if (picked_item_ < 0 || !report_) return emit(Detail);
    const UnusedReport::Item& f = report_->items[static_cast<size_t>(picked_item_)];
    const UnusedReport::Top& top = report_->tops[rows_[static_cast<size_t>(picked_row_)].top];
    const UnusedReport::Item& first = report_->items[top.first];
    const RowName n = host_.name(f.base, false);
    picked_.any = true;
    picked_.title = n.text.empty() ? "File " + std::to_string(f.file_id) : n.guess ? "~ " + n.text : n.text;
    picked_.line = report_->labels[f.label] + ", " + format_size(f.size);
    picked_.ids = "File ID " + std::to_string(f.file_id) + "\nBase ID " + std::to_string(f.base);
    if (!f.lists.empty()) picked_.ids += "\nManifests: " + f.lists;
    if (&f != &first) {
        picked_.note = "Only file " + std::to_string(first.file_id) + " above it uses this file, and nothing we can read uses that one.";
    } else if (top.ring) {
        picked_.note = format_count(top.ring) + " files here use each other, and nothing else we can read uses them.";
    } else if (f.start_list) {
        picked_.note = "Only the load list of a map's start point names this file.";
    } else {
        picked_.note = "Nothing we can read uses this file.";
    }
    if (&f == &first && top.shared)
        picked_.note += " It also uses " + counted(top.shared, "file", "files") + " that " + (top.shared == 1 ? "stands" : "stand") +
                        " under another file of this list.";

    const uint8_t tone = kind_def(f.kind).tone;
    const bool model = is_mesh_kind(f.kind), picture = draws(f.kind);
    const bool sound = tone == kAudio && f.kind != Kind::AudioScripts && f.kind != Kind::BankIndexes;
    const bool text = is_text(f.kind) || is_strings(f.kind) || f.kind == Kind::Eula;
    if (f.size > kPreviewBytes || !(picture || sound || text)) {
        picked_.caption = tone == kAudio ? "Open it to hear it." : "Open it to see it.";
        return emit(Detail);
    }
    picked_.state = PictureState::Loading;
    emit(Detail);
    struct Look {
        EntryPicture picture;
        EntryLook look;
    };
    impl_->worker.post(kPickJob, host_.dat_path(), [this, generation, file = f.file_id, model, picture, sound](Gw2Dat* dat) -> ToolWorker::Done {
        auto look = std::make_shared<Look>();
        try {
            uint32_t base = 0, row = 0;
            if (dat && mft_row_of_file_id(*dat, file, base, row)) {
                if (picture) look->picture = draw_file_picture(*dat, file, model, kPicture);
                else look->look = look_at_entry(*dat, row, sound);
            }
        } catch (const std::exception&) {   // it stays without a preview
        }
        return [this, generation, look] {
            if (generation != pick_generation_) return;
            picked_.picture = std::move(look->picture.picture);
            picked_.text = look->look.text;
            picked_.caption = look->look.caption.empty() ? look->picture.pixels : look->look.caption;
            sound_ = std::move(look->look.sound);
            picked_.can_play = !sound_.samples.empty();
            const bool any = !picked_.picture.px.empty();
            picked_.state = any ? PictureState::Ready : picked_.text.empty() && picked_.caption.empty() ? PictureState::Failed : PictureState::None;
            emit(Detail);
        };
    });
}

// Only while the ids are of the archive that is open: another one starts again in a moment.
void UnusedTool::open_picked() {
    if (picked_item_ >= 0 && report_ && same_archive()) host_.open(report_->items[static_cast<size_t>(picked_item_)].base);
}

void UnusedTool::play() {
    if (!picked_.can_play) return;
    snd::stop_voices();
    snd::Pcm copy = sound_;
    snd::play_voice(std::move(copy));
}

bool UnusedTool::save(const std::filesystem::path& file, std::string& error) const {
    if (!report_ || list_.tops.empty()) {
        error = "There is nothing to save.";
        return false;
    }
    const auto name = [this](uint32_t base) {
        const RowName n = host_.name(base, false);
        return n.guess && !n.text.empty() ? "~ " + n.text : n.text;
    };
    const auto rows = extract::unused_rows(*report_, name, &list_.tops);
    const bool csv = lower(file.extension().string()) == ".csv";
    return core::write_atomic(file, extract::unused_list_text(rows, csv,
        "Files nothing uses: " + files_line() + ".\r\nNothing Castlemist can read uses them. The game may still ask for one."), error);
}

// ---------------------------------------------------------------- the lines --

std::string UnusedTool::files_line() const {
    if (!report_) return {};
    std::string out = counted(list_.tops.size(), "file", "files");
    if (list_.files > list_.tops.size()) out += " and " + format_count(list_.files - list_.tops.size()) + " under them";
    return out + ", " + format_size(list_.bytes);
}

std::string UnusedTool::status() const {
    switch (state_) {
    case State::Reading: return "Making the list...";
    case State::Scanning: {
        const float p = progress();
        return p < 0 ? "Getting ready..." : "Reading the files: " + std::to_string(static_cast<int>(p * 100)) + " %";
    }
    case State::Ready:
        return format_count(report_->used) + " files are used, " + format_count(report_->items.size()) + " are not. Reading them all took " +
               spoken_time(report_->seconds) + ".";
    default: return {};
    }
}

std::string UnusedTool::message() const {
    switch (state_) {
    case State::NoArchive: return needs_dat();
    case State::NoIndex: return needs_index();
    case State::Reading: return "Making the list...";
    case State::Ask:
        return "This reads every file in Gw2.dat once and notes which other files it uses. Then you see the files that no other file uses.\n\n"
               "It takes 1 to 5 minutes. You can go on working. The result is kept until the game is updated.";
    case State::Scanning: return "Reading every file in Gw2.dat. You can go on working.";
    case State::Failed: return "That did not work: " + error_;
    case State::Ready: return listing_ ? "Searching..." : report_->tops.empty() ? "Every file is used." : "No file matches.";
    }
    return {};
}

std::string UnusedTool::warning() const {
    if (!report_) return {};
    std::string out;
    if (!report_->program) out += "The game's program (Gw2-64.exe) is not beside Gw2.dat, so the list also has files that only the program asks for. ";
    if (report_->lists != extract::LoadListsStatus::Ok) out += "The game's load lists could not be read, so their column is empty. ";
    if (const size_t n = report_->reads.failed()) out += counted(n, "file", "files") + " could not be read. What they use may be in this list. ";
    if (!out.empty()) out.pop_back();
    return out;
}

} // namespace castlemist::ui::shell
