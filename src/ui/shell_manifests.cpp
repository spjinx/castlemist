/// @file
/// @brief Tools > Manifests (castlemist/ui/shell_manifests.h): the window's model.

#include "castlemist/ui/shell_manifests.h"

#include "detail/app_state.h"
#include "detail/entry_picture.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <unordered_set>

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/ui/shell_map_names.h"

namespace castlemist::ui::shell {
namespace {

using extract::LoadGroup;
using extract::LoadLists;
using extract::LoadListsStatus;
using Clock = std::chrono::steady_clock;

enum JobKey : int { kMatchJob = 1, kGroupJob, kListJob, kPickJob };   // the newest of a key counts
constexpr UINT_PTR kStepTimer = 1, kNameTimer = 2, kWatchTimer = 3;
constexpr UINT kNameMs = 350, kWatchMs = 500;
constexpr int kNameTries = 40;             // a name that never comes is not asked for ever
constexpr size_t kTextShown = 1500;        // characters of a text file, in the preview
constexpr uint32_t kPreviewBytes = 48u << 20;

double now_ms() { return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count(); }

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string counted(size_t n, const char* one, const char* many) { return format_count(n) + " " + (n == 1 ? one : many); }

// The first characters, ending on a whole one, without carriage returns.
std::string beginning(const std::wstring& w) {
    std::wstring head;
    for (wchar_t c : w) {
        if (head.size() >= kTextShown) break;
        if (c && c != L'\r') head += c == L'\t' ? L' ' : c;
    }
    const bool cut = head.size() >= kTextShown;
    if (!head.empty() && head.back() >= 0xD800 && head.back() < 0xDC00) head.pop_back();
    return wide_to_utf8(head) + (cut ? "..." : "");
}

struct Look {
    EntryPicture picture;
    std::string caption, text;
    snd::Pcm sound;
};

// The preview of an entry that is no picture. Workers only.
void look_at(Gw2Dat& dat, uint32_t row, bool sound, Look& look) {
    const ExtractedEntry e = extract_entry_indexed(dat.file_info.file_path, dat.mft_data_list[row], row);
    if (!sound) {
        look.text = beginning(e.text_preview);
        return;
    }
    const auto clip = std::ranges::find_if(e.audio_clips, [](const AudioClipCPU& a) { return a.playable(); });
    const bool many = e.audio_clips.size() > 1;
    if (many) look.caption = counted(e.audio_clips.size(), "sound", "sounds") + ". ";
    if (clip == e.audio_clips.end() || !snd::decode(clip->data.data(), clip->data.size(), look.sound, size_t(1) << 25)) {
        look.caption += "This sound cannot be played here.";
        return;
    }
    char length[32];
    std::snprintf(length, sizeof length, "%.1f seconds", look.sound.seconds());
    look.caption += (many ? "The first: " : "") + clip->codec + ", " + length;
}

} // namespace

struct ManifestTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);
    ToolWorker worker;
    ~Impl() { *stop = true; }
};

ManifestTool::Host ManifestTool::app_host() {
    Host h;
    h.local_dat = []() -> std::filesystem::path {
        if (const wchar_t* given = _wgetenv(L"CASTLEMIST_LOCAL_DAT"); given && *given) return given;
        std::error_code ec;
        if (const std::filesystem::path kept = read_ui_pref_string(L"LocalDat"); !kept.empty() && std::filesystem::exists(kept, ec))
            return kept;
        return extract::default_local_dat();
    };
    h.keep_local_dat = [](const std::filesystem::path& p) { write_ui_pref_string(L"LocalDat", p.wstring()); };
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.file_ids = [](size_t& rows) {
        rows = 0;
        if (!g_app || !g_app->dat_loaded) return std::vector<MftFileIdData>();
        rows = g_app->data_gw2.mft_data_list.size();
        return g_app->data_gw2.mft_file_id_data_list;
    };
    h.maps = [] {
        std::vector<std::pair<uint32_t, std::string>> out;
        for (uint32_t file : map_names().files())
            if (std::string label = map_names().file_label(file); !label.empty()) out.emplace_back(file, std::move(label));
        return out;
    };
    h.maps_serial = [] { return map_names_serial(); };
    h.name = [](uint32_t base, bool fetch) { return row_name(base, fetch); };
    h.named = [](std::vector<uint32_t>& bases) { return list_named_bases(bases); };
    h.search = [](std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses) {
        return search_names(std::move(text), names, guesses);
    };
    h.names_epoch = [] { return names_epoch(); };
    h.open = [](uint32_t base) {
        if (base_exists(base)) open_entry(base - 1);
    };
    return h;
}

ManifestTool::ManifestTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) { timer(id); };
}

ManifestTool::~ManifestTool() {
    if (picked_.can_play) snd::stop_voices();
}

void ManifestTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

// ---------------------------------------------------------------- the lists --

void ManifestTool::start() { read(host_.local_dat(), false); }
void ManifestTool::choose(const std::filesystem::path& local_dat) { read(local_dat, true); }

void ManifestTool::read(std::filesystem::path path, bool keep) {
    reading_ = true;
    emit(Groups | Status);
    impl_->worker.run([this, path = std::move(path), keep, generation = ++read_gen_, stop = impl_->stop]() -> ToolWorker::Done {
        const double t = now_ms();
        auto lists = std::make_shared<LoadLists>(extract::read_load_lists(path, stop.get()));
        return [this, lists, keep, path, generation, ms = now_ms() - t] {
            if (generation != read_gen_) return;
            reading_ = listing_ = matching_ = false;
            times_.read = ms;
            const std::string kept = group_name();
            lists_ = lists;
            matched_.reset();
            files_.reset();
            list_ = {};
            work_ = {};
            ++match_gen_, ++group_gen_, ++list_gen_;
            group_ = -1;
            for (size_t i = 0; i < lists->groups.size(); ++i)
                if (!kept.empty() && lists->groups[i].head.name == kept) group_ = static_cast<int>(i);
            pick(-1);
            if (lists->status == LoadListsStatus::Ok) {
                if (keep && host_.keep_local_dat) host_.keep_local_dat(path);
                match();
            }
            fill_groups();
            emit(Groups | Files | Status);
        };
    });
}

// What the open archive has of the lists, and what a group is called besides its own name.
void ManifestTool::match() {
    archive_ = host_.archive();
    maps_ = host_.maps_serial();
    catalog_ = host_.catalog();
    matching_ = true;
    size_t rows = 0;
    auto ids = host_.file_ids(rows);
    impl_->worker.post(kMatchJob, "", [this, lists = lists_, ids = std::move(ids), rows, maps = host_.maps(),
                                       generation = ++match_gen_](Gw2Dat*) -> ToolWorker::Done {
        const double t = now_ms();
        auto m = std::make_shared<Matched>();
        m->table = extract::FileTable(ids, rows);
        const auto coverage = extract::load_list_coverage(*lists, m->table);
        std::unordered_map<uint32_t, const std::string*> map_of;
        for (const auto& [file, name] : maps) map_of.emplace(file, &name);
        for (size_t i = 0; i < lists->groups.size(); ++i) {
            const LoadGroup& g = lists->groups[i];
            const bool absent = extract::language_not_installed(*lists, coverage, i);
            std::string note;
            if (!g.ok) {
                note = "This list could not be read";
            } else if (absent) {
                note = "Language pack not installed";
            } else if (g.head.name.starts_with("Map")) {
                // Proof of a map's name: the group holds that map's own file, and no other map's.
                std::unordered_set<std::string_view> names;
                for (const auto& f : g.files)
                    for (uint32_t id : {f.file_id, f.asset_id})
                        if (const auto it = map_of.find(id); it != map_of.end()) names.insert(*it->second);
                if (names.size() == 1) note = std::string(*names.begin());
                else if (names.size() > 1) note = std::to_string(names.size()) + " maps";
            }
            if (note.empty() && rows && coverage[i].found < g.files.size()) note = format_count(g.files.size() - coverage[i].found) + " missing";
            m->notes.push_back(std::move(note));
            m->absent.push_back(absent);
            m->dim.push_back(absent || !g.ok);
        }
        return [this, m, generation, ms = now_ms() - t] {
            if (generation != match_gen_) return;
            matching_ = false;
            times_.match = ms;
            matched_ = m;
            fill_groups();
            if (find_) find(*std::exchange(find_, std::nullopt));
            else if (group_ >= 0) open_group(static_cast<size_t>(group_));
            emit(Groups | Status);
        };
    });
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

void ManifestTool::find(uint32_t base_id) {
    if (!matched_) {
        find_ = base_id;
        return;
    }
    group_filter_ = file_filter_ = "base:" + std::to_string(base_id);
    query_.search = parse_manifest_search(file_filter_);
    query_.category = kAllFiles;
    group_ = -1;
    files_.reset();
    list_ = {};
    pick(-1);
    fill_groups();
    pick_group(0);
    emit(Groups | Files | Status | Boxes);
}

void ManifestTool::fill_groups() {
    using By = ManifestSearch::By;
    group_view_.clear();
    if (!lists_) return;
    const auto& groups = lists_->groups;
    const ManifestSearch s = parse_manifest_search(group_filter_);
    // Every key of the search box comes here, so an id is compared as a whole: 2.5 million files in a few ms.
    const auto holds = [&](const LoadGroup& g) {
        return std::ranges::any_of(g.files, [&](const format::ManifestFile& f) {
            return ((s.by == By::Any || s.by == By::Asset) && f.asset_id == s.id) ||
                   ((s.by == By::Any || s.by == By::File) && f.file_id == s.id) ||
                   (s.by == By::Base && matched_ && matched_->table.base(f.file_id) == s.id);
        });
    };
    for (size_t i = 0; i < groups.size(); ++i) {
        const bool in = s.id ? holds(groups[i])
                             : s.by != By::Invalid && (lower(groups[i].head.name).find(s.text) != std::string::npos ||
                                                       (matched_ && lower(matched_->notes[i]).find(s.text) != std::string::npos));
        if (in) group_view_.push_back(i);
    }
    std::ranges::stable_sort(group_view_, [&](size_t a, size_t b) {
        const LoadGroup &x = groups[a], &y = groups[b];
        if (group_order_ == GroupOrder::Files && x.files.size() != y.files.size()) return x.files.size() > y.files.size();
        if (group_order_ == GroupOrder::Size && x.bytes != y.bytes) return x.bytes > y.bytes;
        return lower(x.head.name) < lower(y.head.name);
    });
}

void ManifestTool::filter_groups(const std::string& typed) {
    group_filter_ = typed;
    fill_groups();
    emit(Groups);
}

void ManifestTool::order_groups(GroupOrder by) {
    group_order_ = by;
    fill_groups();
    emit(Groups);
}

ManifestTool::GroupRow ManifestTool::group_row(size_t at) const {
    const size_t i = group_view_[at];
    const LoadGroup& g = lists_->groups[i];
    GroupRow r;
    r.name = g.head.name;
    if (g.ok) {
        r.files = format_count(g.files.size());
        r.size = format_size(g.bytes);
    }
    if (matched_) {
        r.note = matched_->notes[i];
        r.dim = matched_->dim[i];
    }
    return r;
}

int ManifestTool::group_at() const {
    if (group_ < 0) return -1;
    const auto it = std::ranges::find(group_view_, static_cast<size_t>(group_));
    return it == group_view_.end() ? -1 : static_cast<int>(it - group_view_.begin());
}

std::string ManifestTool::group_name() const {
    return lists_ && group_ >= 0 ? lists_->groups[static_cast<size_t>(group_)].head.name : std::string();
}

void ManifestTool::pick_group(int row) {
    if (row < 0 || static_cast<size_t>(row) >= group_view_.size()) return;
    const size_t group = group_view_[static_cast<size_t>(row)];
    if (static_cast<int>(group) == group_ && files_) return;
    group_ = static_cast<int>(group);
    files_.reset();
    list_ = {};
    work_ = {};
    ++list_gen_;
    pick(-1);
    if (matched_) open_group(group);
    emit(Groups | Files | Status);
}

void ManifestTool::open_group(size_t group) {
    listing_ = true;
    impl_->worker.post(kGroupJob, "", [this, group, lists = lists_, matched = matched_, catalog = catalog_,
                                       generation = ++group_gen_](Gw2Dat*) -> ToolWorker::Done {
        const double t = now_ms();
        auto files = std::make_shared<GroupFiles>(match_group(lists->groups[group], matched->table, catalog));
        files->group = group;
        return [this, files, generation, ms = now_ms() - t] {
            if (generation != group_gen_) return;
            times_.group = ms;
            // The same group again (an index or another archive was opened): the file picked stays.
            const bool again = files_ && files_->group == files->group && picked_file_ >= 0;
            files_ = files;
            // A tab this group has nothing for would show an empty list.
            const int c = query_.category;
            if (c != kAllFiles && std::ranges::none_of(files->files, [&](const auto& f) { return c == kMissingFiles ? !f.base_id : f.category == c; }))
                query_.category = kAllFiles;
            list();
            if (again) show_picked();
        };
    });
}

// ---------------------------------------------------------------- the files --

// The names a search or the Name order needs, off this thread's slices.
Sliced ManifestTool::gather(bool search, bool names) {
    if (search) co_await host_.search(query_.search.text, hits_, guesses_);
    if (!names) co_return;
    named_.clear();
    co_await host_.named(named_);
    std::ranges::sort(named_);
    const std::shared_ptr<const GroupFiles> files = files_;
    auto keys = std::make_shared<std::vector<NameKey>>(files->files.size());
    size_t step = 0;
    for (size_t i = 0; i < files->files.size(); ++i) {
        if (++step >= 512) {
            step = 0;
            co_await Sliced::Pause{};
        }
        const uint32_t base = files->files[i].base_id;
        if (!base || !std::ranges::binary_search(named_, base)) continue;
        step += 8;
        const RowName n = host_.name(base, false);
        (*keys)[i] = {lower(n.text), static_cast<uint8_t>(n.folder ? 2 : n.guess ? 1 : 0)};
    }
    keys_ = std::move(keys);
    keys_of_ = files;
    keys_epoch_ = work_epoch_;
}

// Filters and sorts on the worker; the names it needs are gathered first.
void ManifestTool::list() {
    if (!files_) return;
    listing_ = true;
    ++list_gen_;   // one still on its way is of what was asked before
    list_started_ = now_ms();
    work_ = {};    // before what it writes to
    hits_.clear();
    guesses_.clear();
    work_epoch_ = host_.names_epoch();
    const bool search = query_.search.by == ManifestSearch::By::Text;
    const bool names = query_.column == FileColumn::Name && (keys_of_ != files_ || keys_epoch_ != work_epoch_);
    if (!search && !names) return post_list();
    work_ = gather(search, names);
    impl_->worker.set_timer(kStepTimer, 1);
    emit(Status);
}

void ManifestTool::step() {
    if (!files_ || !listing_) return;
    if (host_.names_epoch() != work_epoch_) return list();   // what it reads was replaced: from the start
    try {
        if (work_.run_for(std::chrono::milliseconds(10))) return impl_->worker.set_timer(kStepTimer, 1);
    } catch (const std::exception&) {   // out of memory: what was found is listed
    }
    work_ = {};
    post_list();
}

void ManifestTool::post_list() {
    FileQuery q = query_;
    q.name_hits = std::move(hits_);
    q.name_hits.insert(q.name_hits.end(), guesses_.begin(), guesses_.end());
    if (q.column == FileColumn::Name) q.names = keys_;
    emit(Status);
    impl_->worker.post(kListJob, "", [this, files = files_, q = std::move(q), generation = list_gen_](Gw2Dat*) mutable -> ToolWorker::Done {
        std::ranges::sort(q.name_hits);
        auto out = std::make_shared<FileList>(list_files(*files, q));
        return [this, out, generation] {
            if (generation != list_gen_) return;
            listing_ = false;
            times_.list = now_ms() - list_started_;
            list_ = std::move(*out);
            const auto at = picked_file_ < 0 ? list_.rows.end() : std::ranges::find(list_.rows, static_cast<uint32_t>(picked_file_));
            picked_row_ = at == list_.rows.end() ? -1 : static_cast<int>(at - list_.rows.begin());
            name_rows_.clear();
            emit(Files | Status | Detail);
        };
    });
}

std::vector<ManifestTool::Tab> ManifestTool::tabs() const {
    std::vector<Tab> out;
    if (!files_) return out;
    // The kinds this group has at all, also those the search leaves nothing of.
    std::vector<uint8_t> has(manifest_categories().size(), 0);
    bool missing = false;
    for (const auto& f : files_->files) {
        if (f.category < has.size()) has[f.category] = 1;
        missing |= !f.base_id;
    }
    out.push_back({kAllFiles, "Everything", list_.all});
    for (size_t i = 0; i < has.size(); ++i)
        if (has[i]) out.push_back({static_cast<int>(i), manifest_categories()[i], i < list_.counts.size() ? list_.counts[i] : 0});
    // The ones people look for come first.
    static const std::vector<std::string> first = {"Models", "Textures", "Sounds", "Maps", "Materials", "Texts", "Cinematics"};
    std::stable_sort(out.begin() + 1, out.end(), [&](const Tab& a, const Tab& b) {
        return std::ranges::find(first, a.label) < std::ranges::find(first, b.label);
    });
    if (missing) out.push_back({kMissingFiles, "Missing", list_.missing});
    return out;
}

void ManifestTool::pick_category(int category) {
    if (category == query_.category) return;
    query_.category = category;
    list();
}

void ManifestTool::filter_files(const std::string& typed) {
    file_filter_ = typed;
    query_.search = parse_manifest_search(typed);
    list();
}

void ManifestTool::sort_by(FileColumn column) {
    query_.ascending = query_.column == column ? !query_.ascending : column != FileColumn::Size;   // the largest first
    query_.column = column;
    list();
}

std::string ManifestTool::missing_reason(const GroupFiles::File& f) const {
    if (host_.dat_path().empty()) return "Gw2.dat is not open";
    if (matched_ && group_ >= 0 && matched_->absent[static_cast<size_t>(group_)]) return "Language pack not installed";
    return f.other_version ? "Your Gw2.dat has another version of it" : "Not in your Gw2.dat";
}

ManifestTool::FileRow ManifestTool::file_row(size_t at) {
    FileRow r;
    const GroupFiles::File& f = files_->files[list_.rows[at]];
    r.file_id = std::to_string(f.file_id);
    r.asset_id = std::to_string(f.asset_id);
    r.size = format_size(f.size);
    r.link = f.larger != UINT32_MAX;
    r.missing = !f.base_id;
    if (r.missing) {
        r.name = missing_reason(f);
        return r;
    }
    if (const Catalog* c = files_->catalog.get(); c && c->indexed && f.catalog_row != UINT32_MAX) {
        r.type = c->labels[c->label[f.catalog_row]];
        r.tone = kind_def(c->kind_of_row(f.catalog_row)).tone;
    }
    const RowName n = host_.name(f.base_id, true);
    if (n.pending) {
        if (int& tries = name_tries_[f.base_id]; tries < kNameTries) {
            ++tries;
            if (name_rows_.empty()) impl_->worker.set_timer(kNameTimer, kNameMs);
            name_rows_.push_back(at);
        }
        return r;
    }
    name_tries_.erase(f.base_id);
    r.name = n.text;
    r.guess = n.guess || n.folder;
    return r;
}

void ManifestTool::timer(UINT_PTR id) {
    if (id == kStepTimer) return step();
    if (id == kNameTimer) {
        std::vector<size_t> rows = std::exchange(name_rows_, {});
        std::ranges::sort(rows);
        rows.erase(std::ranges::unique(rows).begin(), rows.end());
        for (size_t row : rows)
            if (row < list_.rows.size() && on_named) on_named(row);
        return;
    }
    if (id != kWatchTimer || !lists_ || lists_->status != LoadListsStatus::Ok) return;
    // Another archive, its catalogue or the maps' names came while the window is open.
    if (!matching_ && !reading_ && (host_.archive() != archive_ || host_.maps_serial() != maps_ || host_.catalog() != catalog_)) {
        name_tries_.clear();
        match();   // sets this timer again
        return emit(Status);
    }
    impl_->worker.set_timer(kWatchTimer, kWatchMs);
}

// ---------------------------------------------------------- the file picked --

void ManifestTool::pick(int row) {
    picked_row_ = row >= 0 && static_cast<size_t>(row) < list_.rows.size() ? row : -1;
    picked_file_ = picked_row_ < 0 ? -1 : static_cast<int>(list_.rows[static_cast<size_t>(picked_row_)]);
    show_picked();
}

void ManifestTool::show_picked() {
    const unsigned generation = ++pick_gen_;
    if (picked_.can_play) snd::stop_voices();
    picked_ = {};
    sound_ = {};
    if (picked_file_ < 0 || !files_) return emit(Detail);
    const GroupFiles::File& f = files_->files[static_cast<size_t>(picked_file_)];
    const Catalog* c = files_->catalog.get();
    const bool known = c && c->indexed && f.catalog_row != UINT32_MAX;
    const Kind kind = known ? c->kind_of_row(f.catalog_row) : Kind::Unknown;
    const RowName n = f.base_id ? host_.name(f.base_id, false) : RowName{};
    picked_.any = true;
    picked_.can_open = f.base_id != 0;
    picked_.title = n.text.empty() ? "File " + std::to_string(f.file_id) : n.guess ? "~ " + n.text : n.text;
    picked_.line = (known ? c->labels[c->label[f.catalog_row]] + ", " : "") + format_size(f.size);
    picked_.ids = "File ID " + std::to_string(f.file_id) + "\nAsset ID " + std::to_string(f.asset_id);
    if (f.base_id) picked_.ids += "\nBase ID " + std::to_string(f.base_id);
    if (!f.base_id) {
        picked_.note = missing_reason(f) + ".";
    } else if (f.larger != UINT32_MAX) {
        const GroupFiles::File& l = files_->files[f.larger];
        picked_.can_open_larger = l.base_id != 0;
        picked_.note = "This picture has a larger version: file " + std::to_string(l.file_id) + ", " + format_size(l.size) +
                       (l.base_id ? "." : ". It is not in your Gw2.dat.");
    } else if (f.smaller != UINT32_MAX) {
        picked_.note = "This is the larger version of file " + std::to_string(files_->files[f.smaller].file_id) + ".";
    }

    // Which other groups have it.
    impl_->worker.run([this, generation, lists = lists_, ids = std::vector<uint32_t>{f.file_id, f.asset_id}]() -> ToolWorker::Done {
        std::vector<std::string> names;
        for (size_t i : extract::groups_with(*lists, ids)) names.push_back(lists->groups[i].head.name);
        std::ranges::sort(names);
        constexpr size_t shown = 12;
        std::string text;
        for (size_t i = 0; i < names.size() && i < shown; ++i) text += (i ? ", " : "") + names[i];
        if (names.size() > shown) text += " and " + format_count(names.size() - shown) + " more";
        return [this, generation, text] {
            if (generation != pick_gen_) return;
            picked_.groups = text;
            emit(Detail);
        };
    });

    const uint8_t tone = kind_def(kind).tone;
    const bool model = is_mesh_kind(kind), texture = tone == kTextures;
    const bool sound = tone == kAudio && kind != Kind::AudioScripts && kind != Kind::BankIndexes;
    const bool text = is_text(kind) || is_strings(kind) || kind == Kind::Eula;
    if (!f.base_id || !known || f.size > kPreviewBytes || !(model || texture || sound || text)) {
        if (f.base_id) picked_.caption = "Open it to see it.";
        return emit(Detail);
    }
    picked_.state = PictureState::Loading;
    emit(Detail);
    impl_->worker.post(kPickJob, host_.dat_path(), [this, generation, file = f.file_id, model, texture, sound](Gw2Dat* dat) -> ToolWorker::Done {
        auto look = std::make_shared<Look>();
        try {
            uint32_t base = 0, row = 0;
            if (dat && mft_row_of_file_id(*dat, file, base, row)) {
                if (model || texture) look->picture = draw_file_picture(*dat, file, model, kPicture);
                else look_at(*dat, row, sound, *look);
            }
        } catch (const std::exception&) {   // it stays without a preview
        }
        return [this, generation, look] {
            if (generation != pick_gen_) return;
            picked_.picture = std::move(look->picture.picture);
            picked_.text = look->text;
            picked_.caption = look->caption.empty() ? look->picture.pixels : look->caption;
            sound_ = std::move(look->sound);
            picked_.can_play = !sound_.samples.empty();
            const bool any = !picked_.picture.px.empty();
            picked_.state = any ? PictureState::Ready : picked_.text.empty() && picked_.caption.empty() ? PictureState::Failed : PictureState::None;
            emit(Detail);
        };
    });
}

// Only while the ids are of the archive that is open: another one matches again in a moment.
void ManifestTool::open_place(uint32_t place) {
    if (!files_ || place >= files_->files.size() || host_.archive() != archive_) return;
    if (const uint32_t base = files_->files[place].base_id) host_.open(base);
}

void ManifestTool::open_picked() {
    if (picked_file_ >= 0) open_place(static_cast<uint32_t>(picked_file_));
}

void ManifestTool::open_larger() {
    if (picked_file_ >= 0 && files_) open_place(files_->files[static_cast<size_t>(picked_file_)].larger);
}

void ManifestTool::play() {
    if (!picked_.can_play) return;
    snd::stop_voices();
    snd::Pcm copy = sound_;
    snd::play_voice(std::move(copy));
}

// ---------------------------------------------------------------- the lines --

std::string ManifestTool::files_line() const {
    if (!files_) return {};
    std::string out = counted(list_.rows.size(), "file", "files") + ", " + format_size(list_.bytes);
    if (files_->files.size() != list_.rows.size()) out += " (of " + format_count(files_->files.size()) + ")";
    return out;
}

std::string ManifestTool::status() const {
    if (reading_) return "Reading the game's lists...";
    if (!lists_ || failed()) return {};
    std::string out = "Game build " + format_count(lists_->build) + ", " + counted(lists_->groups.size(), "group", "groups") + ".";
    if (lists_->unread) out += " " + counted(lists_->unread, "list", "lists") + " could not be read.";
    if (host_.dat_path().empty()) out += " Open Gw2.dat (File menu) to see the files.";
    else if (!catalog_ || !catalog_->indexed) out += " Files have no type without an index: open or build one (File menu).";
    return out;
}

std::string ManifestTool::groups_empty_text() const {
    if (reading_ || !lists_) return "Reading the game's lists...";
    return failed() ? extract::load_lists_message(lists_->status) : "No group matches.";
}

std::string ManifestTool::files_empty_text() const {
    if (failed() || !lists_) return {};
    if (group_ < 0) return "Pick a group on the left to see its files.";
    if (!lists_->groups[static_cast<size_t>(group_)].ok) return "This list could not be read. Close the game, then press Read again.";
    if (!files_ || listing_) return "Reading the files...";
    return files_->files.empty() ? "This group has no files." : "No file matches.";
}

} // namespace castlemist::ui::shell
