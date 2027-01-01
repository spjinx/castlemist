/// @file
/// @brief Tools > What's new (castlemist/ui/shell_whats_new.h).

#include "castlemist/ui/shell_whats_new.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/content_history.h"
#include "detail/entry_picture.h"
#include "detail/map_notes_job.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <tuple>
#include <utility>

#include "castlemist/db/map_note_store.h"
#include "castlemist/extract/old_file.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_map_changes.h"

namespace castlemist::ui::shell {
namespace {

using db::Change;
using db::NewsCategory;
using db::NewsEntry;
using ripper::ImageRgba;

constexpr int kDetailJob = 1;            // ToolWorker key: the newest pick replaces a queued one
constexpr UINT_PTR kPictureTimer = 1;
constexpr UINT kPictureRestMs = 40;      // a fast scroll asks for nothing it passed
constexpr size_t kPicturesKept = 1500;
constexpr size_t kPicturesWanted = 40;

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string joined(std::initializer_list<std::string> parts) {
    std::string out;
    for (const std::string& p : parts)
        if (!p.empty()) out += (out.empty() ? "" : ", ") + p;
    return out;
}

std::string content_kind_name(uint32_t type) {
    const auto* kind = cmap::content_kind(type);
    return kind ? kind->name : "Entry";
}

bool has_picture(const NewsEntry& n) {
    return n.is_content() || n.category == NewsCategory::Models || n.category == NewsCategory::Textures;
}

using Drawn = EntryPicture;

// An item or skin: its icon is the first of its files that is a texture.
Drawn draw_content(Gw2Dat& dat, const std::array<uint32_t, 3>& files, int side) {
    for (uint32_t f : files)
        if (f)
            if (Drawn d = draw_file_picture(dat, f, false, side); !d.picture.px.empty()) return d;
    return {};
}

Drawn draw_old(Gw2Dat& dat, const NewsEntry& n, bool model, int side, bool& there) {
    const auto old = extract::find_old_file(dat, n.old_offset, n.old_stored, n.old_crc, n.old_flag);
    there = old.has_value();
    return there ? draw_entry_picture(dat, *old, 0, model, side) : Drawn{};
}

template <typename F>
Drawn guarded(F draw) {
    try {
        return draw();
    } catch (const std::exception&) {
        return {};   // it stays without a picture
    }
}

} // namespace

std::string file_size_text(uint64_t bytes) {
    if (bytes == 0) return {};
    char text[32];
    if (bytes < 1024) std::snprintf(text, sizeof text, "%u bytes", static_cast<unsigned>(bytes));
    else if (bytes < 1024 * 1024) std::snprintf(text, sizeof text, "%.0f KB", static_cast<double>(bytes) / 1024);
    else std::snprintf(text, sizeof text, "%.1f MB", static_cast<double>(bytes) / (1024 * 1024));
    return text;
}

struct WhatsNewTool::Impl {
    ToolWorker worker;
};

WhatsNewTool::Host WhatsNewTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.history = [] { return open_index_history(); };
    h.ensure_map = [](HWND notify) {
        switch (ensure_content_map(notify)) {
        case CmapEnsure::Ready: return Map::Ready;
        case CmapEnsure::Building:
        case CmapEnsure::Started: return Map::Building;
        default: return Map::Missing;
        }
    };
    h.note_content = [](const std::filesystem::path& history) { note_content(history); };
    h.name = [](const NewsEntry& n) -> std::string {
        if (n.is_content()) return content_name_copy(n.content_type, n.content_id).value_or(std::string());
        const uint32_t base = base_of_file_id(n.file_id);
        if (!base) return {};
        const RowName name = row_name(base, false);
        if (name.pending || name.text.empty()) return {};
        return name.guess ? "~ " + name.text : viewer_name(name);
    };
    h.open_file = [](uint32_t file_id) {
        const uint32_t base = base_of_file_id(file_id);
        if (!base || !base_exists(base)) return false;
        open_entry(base - 1);
        return true;
    };
    h.map_notes = [] {
        return db::is_open() && db::usable_for_archive() ? db::MapNoteStore::default_path(db::path()) : std::filesystem::path();
    };
    h.maps_line = [] { return map_notes_line(); };
    h.show_map = [](uint32_t file_id, const std::string& revision) { map_changes_open(file_id, revision); };
    return h;
}

WhatsNewTool::WhatsNewTool(Host host) : host_(std::move(host)) { new_worker(); }

// What the one before still does is dropped, and the archive it had open with it: a game
// update writes the same file.
void WhatsNewTool::new_worker() {
    impl_ = std::make_unique<Impl>();
    busy_ = drawing_ = map_wait_ = false;
    wanted_.clear();
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kPictureTimer) next_picture();
    };
    impl_->worker.on_content_map = [this] {
        if (!map_wait_) return;
        map_wait_ = false;
        compare_content();
    };
}

WhatsNewTool::~WhatsNewTool() = default;

void WhatsNewTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void WhatsNewTool::clear_list() {
    ++list_;
    revisions_.clear();
    updates_.clear();
    news_ = {};
    rows_.clear();
    pictures_.clear();
    wanted_.clear();
    error_.clear();
    status_.clear();
    update_ = picked_row_ = -1;
    ++pick_generation_;
    picked_ = {};
}

void WhatsNewTool::start() {
    new_worker();
    map_note_.clear();
    const std::filesystem::path history = host_.history();
    const std::u8string at = history.u8string();
    std::string source = host_.dat_path() + '\n' + std::string(at.begin(), at.end());
    if (history.empty() || source != source_) clear_list();
    source_ = std::move(source);
    if (history.empty()) {
        empty_ = host_.dat_path().empty() ? needs_dat() : needs_index();
        return emit(Updates | List | Status | Detail);
    }
    emit(Updates | List | Detail);
    load();
    compare_content();
}

// Items and skins need the content map of this game version. The list of files shows meanwhile.
void WhatsNewTool::compare_content() {
    map_note_.clear();
    switch (host_.ensure_map(impl_->worker.window())) {
    case Map::Missing: return;
    case Map::Building:
        map_wait_ = true;
        map_note_ = "Reading the game's items and skins. They join the list when that is done.";
        return fill();
    case Map::Ready: break;
    }
    impl_->worker.run([this, history = host_.history(), note = host_.note_content,
                       map = std::make_shared<MapReader>()]() -> ToolWorker::Done {
        if (note) note(history);
        return [this] { load(); };
    });
}

void WhatsNewTool::pick_update(int at) {
    if (at < 0 || at >= static_cast<int>(updates_.size()) || at == update_) return;
    update_ = at;
    load();
}

void WhatsNewTool::load() {
    struct Read {
        std::vector<db::ArchiveRevision> revisions;
        db::WhatsNew news;
        std::string error;
    };
    busy_ = true;
    emit(Status);
    // The update on show by its number: a newer one may have come in front of it. The newest: still that.
    const int wanted = update_ <= 0 ? 0 : static_cast<int>(updates_.size()) - update_;
    impl_->worker.run([this, generation = ++generation_, path = host_.history(), wanted]() -> ToolWorker::Done {
        auto read = std::make_shared<Read>();
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            if (const auto history = db::ArchiveHistory::open(path, read->error)) {
                read->revisions = history->revisions(read->error);
                const int newest = static_cast<int>(read->revisions.size()) - 1;
                if (read->error.empty() && newest >= 1)
                    db::load_whats_new(*history, wanted < 1 || wanted > newest ? newest : wanted, read->news, read->error);
            }
        }
        return [this, generation, read] {
            if (generation != generation_) return;
            busy_ = false;
            // The same update read again (its items and skins came): the row picked stays.
            NewsEntry kept;
            const bool keep = picked_row_ >= 0 && read->error.empty() && read->news.revision == news_.revision;
            if (keep) kept = entry(static_cast<size_t>(picked_row_));
            revisions_ = std::move(read->revisions);
            news_ = std::move(read->news);
            ++list_;
            error_ = std::move(read->error);
            updates_.clear();
            for (size_t i = revisions_.size(); i-- > 1;) updates_.push_back(db::utc_day(revisions_[i].observed_at_utc));
            update_ = updates_.empty() || news_.revision < 1 ? -1 : static_cast<int>(updates_.size()) - news_.revision;
            pictures_.clear();
            wanted_.clear();
            picked_row_ = -1;
            fill();
            if (keep)
                for (size_t i = 0; i < rows_.size(); ++i)
                    if (entry(i).file_id == kept.file_id && entry(i).content_id == kept.content_id &&
                        entry(i).content_type == kept.content_type)
                        picked_row_ = static_cast<int>(i);
            if (picked_row_ < 0) {
                ++pick_generation_;
                picked_ = {};
            } else if (picked_.before.state == PictureState::Loading || picked_.now.state == PictureState::Loading) {
                pick(picked_row_);   // its pictures may have gone with the worker before
            }
            emit(Updates | Detail);
        };
    });
}

size_t WhatsNewTool::count(int category) const {
    size_t n = 0;
    for (size_t c = 0; c < db::kNewsCategories; ++c)
        for (size_t k = 0; k < db::kChanges; ++k)
            if ((category < 0 || static_cast<size_t>(category) == c) && (change_ < 0 || static_cast<size_t>(change_) == k))
                n += news_.counts[c][k];
    return n;
}

size_t WhatsNewTool::change_count(int change) const {
    size_t n = 0;
    for (size_t c = 0; c < db::kNewsCategories; ++c)
        for (size_t k = 0; k < db::kChanges; ++k)
            if ((category_ < 0 || static_cast<size_t>(category_) == c) && (change < 0 || static_cast<size_t>(change) == k))
                n += news_.counts[c][k];
    return n;
}

void WhatsNewTool::pick_category(int category) {
    category_ = category;
    pick(-1);
    fill();
}

void WhatsNewTool::pick_change(int change) {
    change_ = change;
    pick(-1);
    fill();
}

void WhatsNewTool::fill() {
    rows_.clear();
    for (size_t i = 0; i < news_.entries.size(); ++i) {
        const NewsEntry& n = news_.entries[i];
        if ((category_ < 0 || static_cast<int>(n.category) == category_) &&
            (change_ < 0 || static_cast<int>(n.change) == change_))
            rows_.push_back(i);
    }
    // Items and skins the game's text has no name for come after those it has.
    std::ranges::stable_sort(rows_, {}, [&](size_t i) {
        const NewsEntry& n = news_.entries[i];
        return std::tuple(n.category, n.change, n.is_content() && n.name.empty() && n.old_name.empty());
    });
    status_ = map_note_;
    if (!error_.empty()) {
        empty_ = "The history could not be read: " + error_;
    } else if (updates_.empty()) {
        empty_ = db::nothing_to_compare(revisions_);
    } else {
        status_ = grouped(rows_.size()) + (rows_.size() == 1 ? " entry" : " entries") + ". Compared with the game of " +
                  db::utc_day(news_.before_utc) + ".";
        const std::string note = map_note_.empty() ? db::content_note(news_) : map_note_;
        if (!note.empty()) status_ += " " + note;
        if (const std::string maps = category_ == static_cast<int>(NewsCategory::Maps) && host_.maps_line ? host_.maps_line() : ""; !maps.empty())
            status_ += " " + maps;
        empty_ = "Nothing here for this update.";
    }
    emit(List | Status);
}

WhatsNewTool::Row WhatsNewTool::row(size_t at) const {
    const NewsEntry& n = entry(at);
    Row r;
    r.change = n.change;
    r.category = n.category;
    const std::string kind = n.is_content() ? content_kind_name(n.content_type) : n.kind.empty() ? n.old_kind : n.kind;
    const std::string number =
        (kind.empty() ? "File" : kind) + " " + std::to_string(n.is_content() ? n.content_id : n.file_id);
    r.name = n.change == Change::Gone ? n.old_name : n.name;
    if (r.name.empty() && n.change != Change::Gone && host_.name) r.name = host_.name(n);
    if (r.name.empty()) r.name = number;
    else r.detail = number;
    if (n.is_content()) {
        if (n.change == Change::Changed) {
            const bool renamed = n.name != n.old_name && !n.name.empty() && !n.old_name.empty();
            r.detail = joined({r.detail, renamed ? "was called " + n.old_name : "other icon or model"});
        }
    } else if (n.change == Change::Changed && n.old_size &&
               file_size_text(n.old_size) != file_size_text(n.size)) {
        r.detail = joined({r.detail, "was " + file_size_text(n.old_size), "now " + file_size_text(n.size)});
    } else {
        r.detail = joined({r.detail, file_size_text(n.change == Change::Gone ? n.old_size : n.size)});
    }
    return r;
}

const ImageRgba* WhatsNewTool::picture(size_t at, int side) {
    if (std::exchange(side_, side) != side) {
        pictures_.clear();
        wanted_.clear();
    }
    const size_t i = rows_[at];
    if (const auto it = pictures_.find(i); it != pictures_.end()) return it->second.px.empty() ? nullptr : &it->second;
    if (!has_picture(news_.entries[i]) || host_.dat_path().empty()) return nullptr;
    std::erase(wanted_, i);
    wanted_.push_back(i);
    if (wanted_.size() > kPicturesWanted) wanted_.erase(wanted_.begin());
    if (!drawing_) impl_->worker.set_timer(kPictureTimer, kPictureRestMs);
    return nullptr;
}

void WhatsNewTool::next_picture() {
    if (drawing_ || wanted_.empty()) return;
    const size_t i = wanted_.back();
    wanted_.pop_back();
    drawing_ = true;
    impl_->worker.post(0, host_.dat_path(), [this, i, side = side_, n = news_.entries[i], list = list_](Gw2Dat* dat) -> ToolWorker::Done {
        auto drawn = std::make_shared<Drawn>();
        if (dat) *drawn = guarded([&] {
            const bool model = n.category == NewsCategory::Models;
            bool there = false;
            if (n.is_content()) return draw_content(*dat, n.change == Change::Gone ? n.old_files : n.files, side);
            if (n.change == Change::Gone) return draw_old(*dat, n, model, side, there);
            return draw_file_picture(*dat, n.file_id, model, side);
        });
        return [this, i, side, list, drawn] {
            drawing_ = false;
            if (list == list_ && side == side_) {
                if (pictures_.size() >= kPicturesKept) pictures_.clear();
                pictures_[i] = std::move(drawn->picture);
                if (const auto it = std::ranges::find(rows_, i); it != rows_.end() && on_picture)
                    on_picture(static_cast<size_t>(it - rows_.begin()));
            }
            next_picture();
        };
    });
}

void WhatsNewTool::pick(int row) {
    ++pick_generation_;
    picked_ = {};
    picked_row_ = row >= 0 && row < static_cast<int>(rows_.size()) ? row : -1;
    if (picked_row_ < 0) return emit(Detail);
    const NewsEntry n = entry(static_cast<size_t>(row));
    const Row r = this->row(static_cast<size_t>(row));
    const bool then = n.change != Change::New, now = n.change != Change::Gone;
    picked_.any = true;
    picked_.title = r.name;
    picked_.line = r.detail;
    picked_.can_open = now;
    if (now) picked_.now.caption = n.is_content() ? n.name : joined({n.kind, file_size_text(n.size)});
    if (then) picked_.before.caption = n.is_content() ? n.old_name : joined({n.old_kind, file_size_text(n.old_size)});
    if (!now)
        picked_.note = n.is_content() ? "The game no longer has this." : "This file is no longer in the game.";
    else if (then && !n.is_content() && n.old_size == 0)
        picked_.note = "The old size and type were not written down for this update.";
    if (then && now && n.kind == "Map" && host_.map_notes && !host_.dat_path().empty()) return tell_map(n);
    if (!has_picture(n) || host_.dat_path().empty()) return emit(Detail);

    if (then) picked_.before.state = PictureState::Loading;
    if (now) picked_.now.state = PictureState::Loading;
    emit(Detail);
    impl_->worker.post(kDetailJob, host_.dat_path(), [this, n, then, now, generation = pick_generation_](Gw2Dat* dat) -> ToolWorker::Done {
        auto before = std::make_shared<Drawn>(), after = std::make_shared<Drawn>();
        bool there = false;
        const bool model = n.category == NewsCategory::Models;
        if (dat && now) *after = guarded([&] {
            return n.is_content() ? draw_content(*dat, n.files, kLarge) : draw_file_picture(*dat, n.file_id, model, kLarge);
        });
        if (dat && then) *before = guarded([&] {
            return n.is_content() ? draw_content(*dat, n.old_files, kLarge) : draw_old(*dat, n, model, kLarge, there);
        });
        return [this, before, after, then, now, generation, lost = then && !n.is_content() && !there] {
            if (generation != pick_generation_) return;
            const auto put = [](Side& side, Drawn& drawn) {
                side.state = drawn.picture.px.empty() ? PictureState::Failed : PictureState::Ready;
                side.picture = std::move(drawn.picture);
                side.caption = joined({drawn.pixels, side.caption});
            };
            if (now) put(picked_.now, *after);
            if (then) put(picked_.before, *before);
            if (lost) {
                if (!picked_.note.empty()) picked_.note += " ";
                picked_.note += "There is no old picture: the old file is not in Gw2.dat any more.";
            }
            emit(Detail);
        };
    });
}

// What the update changed on it, in place of pictures.
void WhatsNewTool::tell_map(const NewsEntry& n) {
    const auto at = static_cast<size_t>(news_.revision);
    if (at < 1 || at >= revisions_.size()) return emit(Detail);
    const std::string file = std::exchange(picked_.note, "Comparing the map...");
    emit(Detail);
    impl_->worker.post(kDetailJob, host_.dat_path(), [this, n, file, notes = host_.map_notes(), before = revisions_[at - 1].revision, now = revisions_[at].revision,
                                                      generation = pick_generation_](Gw2Dat* dat) -> ToolWorker::Done {
        MapNews news;
        try {
            if (dat) news = map_news(*dat, notes, n, before, now);
        } catch (const std::exception&) {
            news = {"This map could not be compared.", false};
        }
        return [this, file, news, generation] {
            if (generation != pick_generation_) return;
            picked_.note = file + (file.empty() || news.words.empty() ? "" : " ") + news.words;
            picked_.can_show = news.can_show && host_.show_map;
            emit(Detail);
        };
    });
}

void WhatsNewTool::show_picked() {
    const auto at = static_cast<size_t>(news_.revision);
    if (picked_row_ < 0 || !picked_.can_show || at < 1 || at >= revisions_.size()) return;
    host_.show_map(entry(static_cast<size_t>(picked_row_)).file_id, revisions_[at - 1].revision);
}

void WhatsNewTool::open_picked() {
    if (picked_row_ < 0 || !picked_.can_open) return;
    const NewsEntry n = entry(static_cast<size_t>(picked_row_));
    if (!n.is_content()) {
        if (host_.open_file(n.file_id)) return;
    } else {
        for (uint32_t f : n.files)
            if (f && host_.open_file(f)) return;
    }
    picked_.note = "This file is no longer in the game.";
    emit(Detail);
}

} // namespace castlemist::ui::shell
