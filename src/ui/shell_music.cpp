/// @file
/// @brief Tools > Music player behind the shell's window (castlemist/ui/shell_music.h).

#include "castlemist/ui/shell_music.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <exception>
#include <random>
#include <utility>

#include "castlemist/core/write_atomic.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/media/video_player.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_tools.h"

namespace castlemist::ui::shell {
namespace {

namespace fs = std::filesystem;
using PlayerState = snd::MusicPlayer::State;

constexpr UINT_PTR kTick = 1;
constexpr UINT kTickMs = 200;
constexpr int kMostFails = 5;   // so many pieces in a row that do not play: the queue stops
constexpr double kLeastFade = 0.5;   // seconds of the way over to another list, also when the old one names none

std::string lower(const std::string& s) {
    std::wstring w = utf8_to_wide(s);
    if (!w.empty()) CharLowerBuffW(w.data(), static_cast<DWORD>(w.size()));
    return wide_to_utf8(w);
}

std::string tracks(size_t n) { return format_count(n) + (n == 1 ? " track" : " tracks"); }

/// The sound file inside one of the archive's files.
extract::SoundFileInfo sound_of(Gw2Dat& dat, uint32_t file, std::vector<uint8_t>& audio) {
    const std::vector<uint8_t> bytes = music::dat_source(dat).read(file, SIZE_MAX);
    if (!bytes.empty()) return extract::read_sound_file(bytes.data(), bytes.size(), &audio);
    extract::SoundFileInfo none;
    none.status = "file " + std::to_string(file) + " is not in this archive";
    return none;
}

} // namespace

// --------------------------------------------------------------------- app --

MusicTool::Host MusicTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.archive = [] { return archive_generation(); };
    h.want_maps = [] { want_map_names(); };
    h.maps = [] {
        const format::MapNames& names = map_names();
        std::vector<Map> out;
        for (const uint32_t file : names.files()) {
            if (file == format::kContentPlaceholderMapFile) continue;
            Map m;
            m.file = file;
            for (const format::MapName* n : names.by_file(file))
                if (!n->codename.empty() && std::ranges::find(m.codenames, n->codename) == m.codenames.end()) m.codenames.push_back(n->codename);
            m.name = names.file_label(file);
            m.named = !m.name.empty();
            if (!m.named) m.name = names.file_codename(file);
            out.push_back(std::move(m));
        }
        return out;
    };
    h.maps_serial = [] { return map_names_serial(); };
    h.maps_status = [] { return map_names_status(); };
    h.maps_coming = [] { return map_names().empty() && map_names_status().starts_with("Reading"); };
    h.open = [](const std::string& path) {
        auto dat = std::make_shared<Gw2Dat>();
        load_dat_file(*dat, path);
        return dat;
    };
    h.read = [](Gw2Dat& dat, const std::vector<music::MapFile>& maps, std::function<bool()> stop,
                std::function<void(LibraryPtr)> lists_ready, std::string& error) {
        music::Source s = music::dat_source(dat);
        s.stop = std::move(stop);
        s.lists_ready = std::move(lists_ready);
        return music::read_library(s, maps, &error);
    };
    h.lengths = [](Gw2Dat& dat, const Files& files, const std::atomic<bool>& stop) {
        const music::Source s = music::dat_source(dat);
        Lengths out;
        for (const uint32_t f : files) {
            if (stop) break;
            out[f] = music::read_length(s, f);
        }
        return out;
    };
    h.decode = [](Gw2Dat& dat, uint32_t file, std::string& error) -> std::shared_ptr<const snd::Pcm> {
        std::vector<uint8_t> audio;
        const extract::SoundFileInfo info = sound_of(dat, file, audio);
        auto pcm = std::make_shared<snd::Pcm>();
        if (info.found && snd::decode(audio.data(), audio.size(), *pcm)) return pcm;
        error = info.found ? info.codec + " that did not decode" : info.status;
        return nullptr;
    };
    h.save = [](Gw2Dat& dat, uint32_t file, fs::path path, std::string& error) {
        std::vector<uint8_t> audio;
        const extract::SoundFileInfo info = sound_of(dat, file, audio);
        if (!info.found) {
            error = info.status;
            return false;
        }
        if (path.extension().empty()) path += audio_extension(info.codec);
        return core::write_atomic(path, audio.data(), audio.size(), error);
    };
    h.extension = [](Gw2Dat& dat, uint32_t file) {
        std::vector<uint8_t> audio;
        const extract::SoundFileInfo info = sound_of(dat, file, audio);
        return info.found ? audio_extension(info.codec) : std::string(".mp3");
    };
    h.lists_file = default_music_lists_file();
    h.setting = [](const char* name) { return wide_to_utf8(read_ui_pref_string(utf8_to_wide(name).c_str())); };
    h.keep_setting = [](const char* name, const std::string& value) { write_ui_pref_string(utf8_to_wide(name).c_str(), utf8_to_wide(value)); };
    h.quiet_viewers = [] {
        snd::stop();
        if (vid::playing() && !vid::muted()) vid::pause();
    };
    h.on_viewer_sound = [](std::function<void()> heard) { snd::on_clip_start(std::move(heard)); };
    return h;
}

std::string MusicTool::clock(double seconds) {
    const auto s = static_cast<long long>(seconds + 0.5);
    char b[32];
    if (s >= 3600) std::snprintf(b, sizeof b, "%lld:%02lld:%02lld", s / 3600, s / 60 % 60, s % 60);
    else std::snprintf(b, sizeof b, "%lld:%02lld", s / 60, s % 60);
    return b;
}

// ----------------------------------------------------------------- reading --

struct MusicTool::Impl {
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>>(false);   ///< of the reading under way
    ExportJob save;
    std::mt19937 random{std::random_device{}()};
    ToolWorker worker;
    ~Impl() {
        *stop = true;
        if (save) save->cancel();
    }
};

MusicTool::MusicTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR) { tick(); };
}

MusicTool::~MusicTool() {
    if (host_.on_viewer_sound) host_.on_viewer_sound({});
}

void MusicTool::emit(unsigned changed) {
    if (on_change) on_change(changed);
}

void MusicTool::start() {
    std::string why;
    lists_ok_ = lists_.load(host_.lists_file, &why);
    const std::string volume = host_.setting("MusicVolume"), repeat = host_.setting("MusicRepeat");
    int v = volume_;
    std::from_chars(volume.data(), volume.data() + volume.size(), v);
    set_volume(v, false);
    queue_.set_shuffle(host_.setting("MusicShuffle") == "1");
    pauses_ = host_.setting("MusicPauses") == "1";
    queue_.repeat = repeat == "all" ? MusicRepeat::All : repeat == "one" ? MusicRepeat::One : MusicRepeat::Off;
    host_.on_viewer_sound([this] {
        drop_loading();   // the piece on its way does not start over the viewer
        player_->pause();
        leaving_->stop();
        quiet_held_ = quiet_left_ > 0;
        emit(Playing);
    });
    read();
    if (!lists_ok_) note_ = "Your playlists did not load: " + why;
    emit(Status | Playing);
    impl_->worker.set_timer(kTick, kTickMs);
}

/// Forgets everything of the archive that was open.
void MusicTool::reset() {
    *impl_->stop = true;
    impl_->stop = std::make_shared<std::atomic<bool>>(false);
    if (impl_->save) impl_->save->cancel();
    ++read_gen_;
    stop();
    dat_ = {};
    library_.reset();
    lengths_.clear();
    maps_.clear();
    picked_.clear();
    error_.clear();
    note_.clear();
    reading_ = waiting_for_maps_ = false;
    if (place_.kind == PlaceKind::Map) place_ = {};
}

void MusicTool::read() {
    reset();
    archive_ = host_.archive();
    dat_path_ = host_.dat_path();
    if (!dat_path_.empty()) {
        host_.want_maps();
        maps_ = host_.maps();
        maps_serial_ = host_.maps_serial();
        reading_ = true;
        waiting_for_maps_ = maps_.empty() && host_.maps_coming();   // tick() goes on then
    }
    fill_places();
    fill_pieces();
    if (!reading_ || waiting_for_maps_) return;

    const auto opened = std::make_shared<std::promise<std::shared_ptr<Gw2Dat>>>();
    const auto lists = std::make_shared<std::promise<LibraryPtr>>();
    dat_ = opened->get_future().share();
    std::vector<music::MapFile> files;
    for (const Map& m : maps_) files.push_back({m.file, m.codenames});
    const unsigned gen = read_gen_;
    const auto arrived = [this, gen](const LibraryPtr& lib, bool whole, const std::string& why) {
        if (gen != read_gen_ || (!whole && !reading_)) return;
        if (whole) reading_ = false;
        if (lib) library_ = lib;
        else error_ = why;
        fill_places();
        fill_pieces();
        show_waiting();
        read_lengths();
    };
    // The playlists alone come from inside the reading: a second task brings them over.
    impl_->worker.run([arrived, early = std::make_shared<std::future<LibraryPtr>>(lists->get_future())]() -> ToolWorker::Done {
        const LibraryPtr lib = early->get();
        if (!lib) return nullptr;
        return [arrived, lib] { arrived(lib, false, {}); };
    });
    impl_->worker.run([arrived, opened, lists, files = std::move(files), path = dat_path_, stop = impl_->stop, open = host_.open,
                       read = host_.read]() -> ToolWorker::Done {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::string why;
        LibraryPtr lib;
        std::shared_ptr<Gw2Dat> dat;
        bool told = false;
        const auto tell = [&](LibraryPtr l) {
            if (!std::exchange(told, true)) lists->set_value(std::move(l));
        };
        try {
            dat = open(path);
        } catch (const std::exception& e) {
            why = e.what();
        }
        opened->set_value(dat);
        try {
            if (dat) lib = read(*dat, files, [stop] { return stop->load(); }, tell, why);
        } catch (const std::exception& e) {
            why = e.what();
        }
        tell(nullptr);
        return [arrived, lib, why] { arrived(lib, true, why); };
    });
}

/// Asks for the lengths still missing, in portions, so that the first come at once.
void MusicTool::read_lengths() {
    constexpr size_t kPortion = 250;
    Files files;
    if (library_)
        for (const music::Piece& p : library_->all())
            if (!lengths_.contains(p.file) && files.size() < kPortion) files.push_back(p.file);
    if (files.empty()) return;
    impl_->worker.run([this, gen = read_gen_, lib = library_, dat = dat_, files = std::move(files), stop = impl_->stop,
                       read = host_.lengths]() -> ToolWorker::Done {
        const std::shared_ptr<Gw2Dat> d = dat.get();
        if (!d) return nullptr;
        const auto got = std::make_shared<Lengths>(read(*d, files, *stop));
        return [this, gen, lib, got] {
            if (gen != read_gen_ || got->empty()) return;
            lengths_.merge(*got);
            if (column_ == Column::Length) arrange();
            emit((column_ == Column::Length ? Pieces : Marks) | Status);
            if (lib == library_) read_lengths();   // else the newer library goes on
        };
    });
}

void MusicTool::tick() {
    impl_->worker.set_timer(kTick, kTickMs);
    const bool other = host_.archive() != archive_ || host_.dat_path() != dat_path_;
    // The maps' names came, or will not come: with them if nothing plays that would stop.
    const bool named = !dat_path_.empty() && maps_.empty() &&
                       (waiting_for_maps_ ? !host_.maps_coming() : !reading_ && queue_.empty() && host_.maps_serial() != maps_serial_);
    if (other || named) return read();
    if (leaving_->state() == PlayerState::Ended) leaving_->stop();   // gone for good: its samples are let go
    if (quiet_left_ > 0) {
        const double was = quiet_left_, now = clock_now();
        if (!quiet_held_) quiet_left_ = std::max(0.0, quiet_left_ - (now - quiet_seen_));
        quiet_seen_ = now;
        if (quiet_left_ <= 0) return play_now(true);
        if (std::ceil(was) != std::ceil(quiet_left_)) emit(Playing);
        return;
    }
    const PlayerState s = player_->state();
    if (sounding_ && s == PlayerState::Ended) return advance();
    if (s == PlayerState::NoDevice && play_error_.empty()) {
        play_error_ = "No sound output was found. Press Play to try again.";
        emit(Playing);
    }
    if (s == PlayerState::Playing) emit(Time);
}

// ------------------------------------------------------------------ places --

std::string MusicTool::map_name(uint32_t file) const {
    const auto m = std::ranges::find(maps_, file, &Map::file);
    return m == maps_.end() ? std::to_string(file) : m->name;
}

void MusicTool::fill_places() {
    places_.clear();
    const std::string want = lower(place_filter_);
    const auto fits = [&](const std::string& name) { return want.empty() || lower(name).find(want) != std::string::npos; };
    const auto add = [&](PlaceKind k, uint32_t id, const std::string& name, bool named = true) { places_.push_back({Place{k, id}, name, named}); };
    const bool tied = library_ && library_->tied;
    if (want.empty()) {
        add(PlaceKind::All, 0, "All music");
        if (tied) add(PlaceKind::Elsewhere, 0, "Not on a map");
    }
    bool first = true;
    for (uint32_t i = 0; i < lists().size(); ++i) {
        if (!fits(lists()[i].name)) continue;
        if (std::exchange(first, false)) places_.push_back({std::nullopt, "My playlists"});
        add(PlaceKind::Own, i, lists()[i].name);
    }
    // Until the maps are read every named one is here; then those with music. The developers' names come last.
    std::vector<std::pair<std::string, const Map*>> maps;
    for (const Map& m : maps_)
        if ((tied ? library_->map_count(m.file) > 0 : m.named) && fits(m.name)) maps.emplace_back((m.named ? "0" : "1") + lower(m.name), &m);
    std::ranges::stable_sort(maps, {}, [](const auto& m) { return std::string_view(m.first); });
    if (!maps.empty()) places_.push_back({std::nullopt, "Maps"});
    for (const auto& [key, m] : maps) add(PlaceKind::Map, m->file, m->name, m->named);
    emit(Places);
}

MusicTool::PlaceRow MusicTool::place_row(size_t row) const {
    const Row& r = places_[row];
    PlaceRow out;
    out.name = r.name;
    out.heading = !r.place;
    out.dim = !r.named;
    if (!r.place) return out;
    size_t n = 0;
    switch (r.place->kind) {
    case PlaceKind::All: n = library_ ? library_->all().size() : 0; break;
    case PlaceKind::Elsewhere: n = library_ ? library_->elsewhere().size() : 0; break;
    case PlaceKind::Own: return out.count = format_count(lists()[r.place->id].files.size()), out;
    case PlaceKind::Map:
        n = library_ ? library_->map_count(r.place->id) : 0;
        out.quiet_night = library_ && library_->quiet_night(r.place->id) != music::QuietNight::No;
        break;
    }
    if (n) out.count = format_count(n);
    return out;
}

int MusicTool::place_at() const {
    const auto it = std::ranges::find(places_, std::optional<Place>(place_), &Row::place);
    return it == places_.end() ? -1 : static_cast<int>(it - places_.begin());
}

std::string MusicTool::place_name() const {
    switch (place_.kind) {
    case PlaceKind::All: return "All music";
    case PlaceKind::Elsewhere: return "Not on a map";
    case PlaceKind::Own: return place_.id < lists().size() ? lists()[place_.id].name : std::string();
    case PlaceKind::Map: return map_name(place_.id);
    }
    return {};
}

void MusicTool::pick_place(int row) {
    if (row < 0 || static_cast<size_t>(row) >= places_.size()) return;
    if (const std::optional<Place> p = places_[static_cast<size_t>(row)].place) pick_place(*p);
}

void MusicTool::pick_place(const Place& place) {
    if (place == place_) return;
    place_ = place;
    picked_.clear();
    note_.clear();
    column_ = Column::Order;
    ascending_ = true;
    piece_filter_.clear();
    // A place the search hides was picked elsewhere (what plays, a link): the list shows it.
    if (!place_filter_.empty() && place_at() < 0) {
        place_filter_.clear();
        fill_places();
    }
    fill_pieces();
    emit(Places);
}

void MusicTool::filter_places(const std::string& typed) {
    place_filter_ = typed;
    fill_places();
}

// ------------------------------------------------------------------ pieces --

MusicTool::Piece MusicTool::piece_of(uint32_t file) const {
    const music::Piece* p = library_ ? library_->find(file) : nullptr;
    return {p ? *p : music::Piece{}, file, p != nullptr};
}

std::string MusicTool::title_of(const Piece& p) const {
    if (!p.known) return "File " + std::to_string(p.file);
    const music::List& l = library_->lists[p.piece.list];
    const std::string name = l.name.empty() ? "File " + std::to_string(p.file) : l.name;
    return l.files.size() < 2 ? name : name + " \xC2\xB7 " + std::to_string(p.piece.place + 1) + " of " + std::to_string(l.files.size());
}

void MusicTool::fill_pieces() {
    pieces_.clear();
    if (place_.kind == PlaceKind::Own) {
        if (place_.id < lists().size())
            for (const uint32_t f : lists()[place_.id].files) pieces_.push_back(piece_of(f));
    } else if (library_) {
        for (const music::Piece& p : place_.kind == PlaceKind::All         ? library_->all()
                                     : place_.kind == PlaceKind::Elsewhere ? library_->elsewhere()
                                                                           : library_->of_map(place_.id))
            pieces_.push_back({p, p.file, true});
    }
    std::set<uint32_t> here;
    for (const Piece& p : pieces_) here.insert(p.file);
    std::erase_if(picked_, [&](uint32_t f) { return !here.contains(f); });
    arrange();
    emit(Pieces | Status);
}

/// The rows: what the search leaves, in the order asked for. An own list lies in its order already.
void MusicTool::arrange() {
    view_.clear();
    current_ = -1;
    const std::string want = lower(piece_filter_);
    for (uint32_t i = 0; i < pieces_.size(); ++i) {
        const Piece& p = pieces_[i];
        std::string text = title_of(p) + "\n" + std::to_string(p.file);
        if (p.known) text += std::string("\n") + music::kind_label(library_->lists[p.piece.list].kind) + "\n" + music::when_label(p.piece.when);
        if (want.empty() || lower(text).find(want) != std::string::npos) view_.push_back(i);
    }
    if (column_ == Column::Order || place_.kind == PlaceKind::Own) return;
    const auto less = [&](uint32_t a, uint32_t b) {
        const Piece &x = pieces_[a], &y = pieces_[b];
        const auto length = [&](const Piece& p) {
            const auto l = lengths_.find(p.file);
            return l == lengths_.end() ? 0.0f : l->second;
        };
        switch (column_) {
        case Column::Name:
            return std::pair(std::string_view(library_->lists[x.piece.list].name), x.piece.place) <
                   std::pair(std::string_view(library_->lists[y.piece.list].name), y.piece.place);
        case Column::Kind: return library_->lists[x.piece.list].kind < library_->lists[y.piece.list].kind;
        case Column::When: return x.piece.when < y.piece.when;
        case Column::Length: return length(x) < length(y);
        default: return x.file < y.file;
        }
    };
    std::ranges::stable_sort(view_, [&](uint32_t a, uint32_t b) { return ascending_ ? less(a, b) : less(b, a); });
}

MusicTool::PieceRow MusicTool::piece_row(size_t row) const {
    const Piece& p = pieces_[view_[row]];
    PieceRow out;
    out.name = title_of(p);
    out.file_id = std::to_string(p.file);
    out.picked = picked_.contains(p.file);
    out.playing = queue_.file() == p.file;
    out.missing = !p.known && library_ && library_->tied;
    if (p.known) {
        out.kind = music::kind_label(library_->lists[p.piece.list].kind);
        out.when = music::when_label(p.piece.when);
        out.guess = p.piece.proof == music::Proof::Name;
    } else if (out.missing) {
        out.kind = "Not in this archive";
    }
    if (const auto l = lengths_.find(p.file); l != lengths_.end() && l->second > 0) out.length = clock(l->second);
    return out;
}

void MusicTool::filter_pieces(const std::string& typed) {
    piece_filter_ = typed;
    arrange();
    emit(Pieces | Status);
}

void MusicTool::sort_by(Column column) {
    if (place_.kind == PlaceKind::Own && (!library_ || !library_->tied || !lists_ok_)) return;
    ascending_ = column != column_ || !ascending_;
    column_ = column;
    if (place_.kind != PlaceKind::Own) {
        arrange();
        return emit(Pieces);
    }
    // The list itself: sorted as a table of the same pieces is, those the archive lacks at the end.
    const auto lacking = std::ranges::stable_partition(pieces_, &Piece::known);
    Files rest;
    for (const Piece& p : lacking) rest.push_back(p.file);
    pieces_.erase(lacking.begin(), lacking.end());
    const std::string filter = std::exchange(piece_filter_, std::string());
    place_.kind = PlaceKind::All;
    arrange();
    place_.kind = PlaceKind::Own;
    piece_filter_ = filter;
    Files files;
    for (size_t i = 0; i < view_.size(); ++i) files.push_back(piece_file(i));
    files.insert(files.end(), rest.begin(), rest.end());
    lists_.reorder(place_.id, std::move(files));
    lists_changed({});
}

void MusicTool::pick(int row, bool ctrl, bool shift) {
    if (row < 0 || static_cast<size_t>(row) >= view_.size()) return;
    const uint32_t file = piece_file(static_cast<size_t>(row));
    if (shift && current_ >= 0) {
        if (!ctrl) picked_.clear();
        for (int i = std::min(row, current_); i <= std::max(row, current_); ++i) picked_.insert(piece_file(static_cast<size_t>(i)));
        return emit(Marks | Status);   // the row the range began at stays
    }
    if (!ctrl) picked_ = {file};
    else if (!picked_.erase(file)) picked_.insert(file);
    current_ = row;
    emit(Marks | Status);
}

std::optional<character::FavoriteThing> MusicTool::picked_thing() const {
    if (current_ < 0 || static_cast<size_t>(current_) >= view_.size()) return std::nullopt;
    const Piece& p = pieces_[view_[static_cast<size_t>(current_)]];
    return favorite_thing(favorite::kMusic, favorite_id(p.file), title_of(p), 0);
}

void MusicTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    show_waiting();
}

void MusicTool::show_waiting() {
    if (reading_ || !library_) return;   // the row would go again when the maps are matched
    const auto want = wait_.take();
    if (!want) return;
    const uint32_t file = favorite_number(want->second);
    if (!library_->find(file)) {
        wait_.missing(*want);
        note_ = wait_.gone();
        return emit(Status);
    }
    const auto row = [&] {
        for (size_t i = 0; i < view_.size(); ++i)
            if (piece_file(i) == file) return static_cast<int>(i);
        return -1;
    };
    if (row() < 0) {
        if (place_.kind == PlaceKind::All) filter_pieces({});
        else pick_place(Place{});
    }
    pick(row());
    if (on_shown) on_shown(current_);
}

void MusicTool::pick_all() {
    for (size_t i = 0; i < view_.size(); ++i) picked_.insert(piece_file(i));
    emit(Marks | Status);
}

std::string MusicTool::pieces_line() const {
    double seconds = 0;
    bool all = true;
    for (const uint32_t i : view_) {
        const auto l = lengths_.find(pieces_[i].file);
        if (l != lengths_.end()) seconds += l->second;
        else if (pieces_[i].known) all = false;
    }
    std::string out = tracks(view_.size());
    if (seconds > 0 && all) out += ", " + clock(seconds);
    if (picked_.size() > 1) out += ", " + format_count(picked_.size()) + " picked";
    if (place_.kind == PlaceKind::Map && library_)
        switch (library_->quiet_night(place_.id)) {
        case music::QuietNight::Yes: out += ". Quiet at night: the game starts no music here then"; break;
        case music::QuietNight::Likely: out += ". Likely quiet at night: the game has no night music for this map"; break;
        case music::QuietNight::No: break;
        }
    return out;
}

std::string MusicTool::empty_text() const {
    if (dat_path_.empty()) return needs_dat();
    if (!error_.empty()) return error_;
    if (!piece_filter_.empty()) return "No track fits the search.";
    if (place_.kind == PlaceKind::Own) return "This playlist is empty. Pick tracks elsewhere, then press Add to playlist.";
    return reading_ ? "Reading the music..." : "No music here.";
}

std::string MusicTool::status() const {
    if (!note_.empty()) return note_;
    if (dat_path_.empty() || !error_.empty()) return error_;
    if (reading_) return library_ ? "Looking up which music belongs to which map..." : "Reading the music...";
    if (!library_) return {};
    const size_t loose = library_->elsewhere().size(), all = library_->all().size();
    if (maps_.empty()) return tracks(all) + ". " + host_.maps_status();
    std::string out = tracks(all) + ": " + format_count(all - loose) + " on " + format_count(library_->maps.size()) + " maps, " + format_count(loose) + " on none.";
    if (place_.kind == PlaceKind::Map && std::ranges::any_of(pieces_, [](const Piece& p) { return p.piece.proof == music::Proof::Name; }))
        out += "  A track with ~ was matched by its name, so it can be wrong.";
    return out;
}

// ----------------------------------------------------------------- playing --

void MusicTool::play_row(int row) {
    if (row < 0 || static_cast<size_t>(row) >= view_.size()) return;
    Files files;
    queued_.clear();
    std::vector<size_t> leads;
    for (const uint32_t i : view_) {
        const Piece& p = pieces_[i];
        files.push_back(p.file);
        Queued q;
        q.title = title_of(p);
        if (p.known) {
            const music::List& l = library_->lists[p.piece.list];
            q.list = p.piece.list;
            q.volume = l.volume;
            q.fade_in = l.fade_in;
            q.fade_out = l.fade_out;
            for (int k = 0; k < 2; ++k) q.first_silence[k] = l.first_silence[k], q.silence[k] = l.silence[k];
        }
        queued_.push_back(std::move(q));
        leads.push_back(lead_of(i));
    }
    queue_.set(std::move(files), static_cast<size_t>(row), std::move(leads));
    from_ = place_name();
    fails_ = 0;
    play_now(false);
}

void MusicTool::play_all() {
    if (view_.empty()) return;
    size_t row = queue_.shuffle() ? static_cast<size_t>(GetTickCount64() % view_.size()) : 0;
    if (const size_t lead = lead_of(view_[row]); queue_.shuffle() && lead != PlayQueue::kAlone) row = lead;
    play_row(static_cast<int>(row));
}

/// The row of the piece that comes before the others of its list, for one of a list that opens with its first file.
size_t MusicTool::lead_of(uint32_t piece) const {
    const Piece& p = pieces_[piece];
    if (!p.known || !library_->lists[p.piece.list].opens_with_first()) return PlayQueue::kAlone;
    const auto it = std::ranges::find_if(view_, [&](uint32_t i) { return pieces_[i].known && pieces_[i].piece.list == p.piece.list && pieces_[i].piece.place == 0; });
    return it == view_.end() ? PlayQueue::kAlone : static_cast<size_t>(it - view_.begin());
}

/// Plays the queue's piece. @p on_its_own: nobody clicked, so one that fails is passed over.
/// When the user goes over to another list, the old piece sounds until the new one is there, and then fades out.
void MusicTool::play_now(bool on_its_own) {
    const bool soft = !on_its_own && (sounding_ || loading_) && player_->state() == PlayerState::Playing && !queue_.empty() && queued_[queue_.at()].list != on_.list;
    if (!soft) player_->stop();
    sounding_ = loading_ = quiet_held_ = false;
    quiet_left_ = 0;
    play_error_.clear();
    const unsigned gen = ++play_gen_;
    if (queue_.empty() || !dat_.valid()) return emit(Playing | Marks);
    loading_ = true;
    emit(Playing | Marks);
    impl_->worker.run([this, gen, on_its_own, file = queue_.file(), dat = dat_, decode = host_.decode]() -> ToolWorker::Done {
        std::string why;
        std::shared_ptr<const snd::Pcm> pcm;
        try {
            if (const std::shared_ptr<Gw2Dat> d = dat.get()) pcm = decode(*d, file, why);
        } catch (const std::exception& e) {
            why = e.what();
        }
        return [this, gen, on_its_own, pcm, why] {
            if (gen != play_gen_) return;
            loading_ = false;
            if (pcm) {
                host_.quiet_viewers();
                if (player_->state() == PlayerState::Playing) {   // the old list's: it goes while the new one comes
                    std::swap(player_, leaving_);                 // one that was still going is cut
                    leaving_volume_ = on_.volume;
                    leaving_->fade_out(std::max(static_cast<double>(on_.fade_out), kLeastFade));
                }
                on_ = queued_[queue_.at()];
                set_levels();
                sounding_ = player_->play(pcm, 0, on_.fade_in);
            } else {
                player_->stop();
            }
            if (sounding_) fails_ = 0;
            else play_error_ = "It does not play: " + (why.empty() ? "there is no sound in it" : why);
            emit(Playing);
            if (!sounding_ && on_its_own && ++fails_ < kMostFails) advance(true);
        };
    });
}

/// The piece came to its end by itself, or did not play at all.
void MusicTool::advance(bool failed) {
    sounding_ = false;
    if (!queue_.ended()) return emit(Playing);   // the very end: Play starts the last piece again
    const Queued& q = queued_[queue_.at()];
    const float* range = q.list == on_.list ? q.silence : q.first_silence;
    if (!pauses_ || failed || !(range[1] > 0)) return play_now(true);
    player_->stop();
    quiet_left_ = std::uniform_real_distribution<double>(range[0], std::max(range[0], range[1]))(impl_->random);
    quiet_held_ = false;
    quiet_seen_ = clock_now();
    emit(Playing | Marks);
}

/// The piece on its way does not come, and the one it would have followed is over.
void MusicTool::drop_loading() {
    if (!std::exchange(loading_, false)) return;
    ++play_gen_;
    player_->stop();
}

double MusicTool::clock_now() const {
    if (host_.seconds) return host_.seconds();
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

void MusicTool::set_pauses(bool on) {
    pauses_ = on;
    host_.keep_setting("MusicPauses", on ? "1" : "0");
    if (!on && quiet_left_ > 0) {
        if (!quiet_held_) return play_now(true);
        quiet_left_ = 0;   // it was stopped: Play starts the one that waited
        quiet_held_ = false;
    }
    emit(Playing);
}

void MusicTool::toggle() {
    if (loading_) {   // it was on its way: not any more
        drop_loading();
        return emit(Playing);
    }
    if (quiet_left_ > 0) {
        quiet_held_ = !quiet_held_;
        return emit(Playing);
    }
    switch (player_->state()) {
    case PlayerState::Playing:
        player_->pause();
        leaving_->stop();
        break;
    case PlayerState::Paused:
    case PlayerState::NoDevice:
    case PlayerState::Ended:
        play_error_.clear();
        host_.quiet_viewers();
        player_->resume();
        sounding_ = true;
        break;
    case PlayerState::Empty:
        if (!queue_.empty()) return play_now(false);
        if (current_ >= 0) return play_row(current_);
        return play_all();
    }
    emit(Playing);
}

void MusicTool::next() {
    fails_ = 0;
    if (quiet_left_ > 0 || queue_.next()) play_now(false);   // in a pause: the one that waits
}

void MusicTool::previous() {
    fails_ = 0;
    // As every player has it: well into a piece, back to its start first.
    if ((!loading_ && player_->position() > 3) || !queue_.previous()) return seek(0);
    play_now(false);
}

void MusicTool::seek(double seconds) {
    const PlayerState s = player_->state();
    if (s == PlayerState::Empty || loading_) return;
    if (s == PlayerState::Ended) {   // it plays again from there
        host_.quiet_viewers();
        sounding_ = true;
    }
    player_->seek(seconds);
    emit(Time | Playing);
}

void MusicTool::stop() {
    ++play_gen_;
    loading_ = sounding_ = quiet_held_ = false;
    quiet_left_ = 0;
    player_->stop();
    leaving_->stop();
    queue_.clear();
    play_error_.clear();
    from_.clear();
    emit(Playing | Marks);
}

MusicTool::Now MusicTool::now() const {
    Now n;
    if (queue_.empty()) return n;
    const uint32_t file = queue_.file();
    n.any = true;
    n.loading = loading_;
    const bool quiet = quiet_left_ > 0;
    n.playing = loading_ || (quiet ? !quiet_held_ : player_->state() == PlayerState::Playing);
    n.title = queued_[queue_.at()].title;
    n.error = !play_error_.empty();
    n.line = n.error ? play_error_ : quiet ? "Quiet as in the game: " + clock(std::ceil(quiet_left_)) + " left" : from_;
    if (!loading_) {   // else the player still has the one before
        n.position = player_->position();
        n.duration = player_->duration();
    }
    if (const auto l = lengths_.find(file); n.duration <= 0 && l != lengths_.end()) n.duration = l->second;
    return n;
}

void MusicTool::set_volume(int percent, bool keep) {
    volume_ = std::clamp(percent, 0, 100);
    set_levels();
    if (keep) host_.keep_setting("MusicVolume", std::to_string(volume_));
    emit(Playing);
}

/// The slider's level, times what the game gives the list.
void MusicTool::set_levels() {
    // Loudness is heard by the ratio: the square makes the slider even.
    const float v = static_cast<float>(volume_) / 100;
    player_->set_volume(v * v * on_.volume);
    leaving_->set_volume(v * v * leaving_volume_);
}

void MusicTool::set_shuffle(bool on) {
    queue_.set_shuffle(on);
    host_.keep_setting("MusicShuffle", on ? "1" : "0");
    emit(Playing);
}

void MusicTool::next_repeat() {
    queue_.repeat = static_cast<MusicRepeat>((static_cast<int>(queue_.repeat) + 1) % 3);
    host_.keep_setting("MusicRepeat", queue_.repeat == MusicRepeat::All ? "all" : queue_.repeat == MusicRepeat::One ? "one" : "off");
    emit(Playing);
}

// ----------------------------------------------------------- own playlists --

/// Saves the playlists and shows them again. @p done: what to say.
void MusicTool::lists_changed(const std::string& done) {
    std::string why;
    note_ = done;
    if (!lists_ok_) note_ = "Your playlists are not saved: " + host_.lists_file.string() + " is damaged. Move it away, then open this window again.";
    else if (!lists_.save(host_.lists_file, &why)) note_ = "Your playlists are not saved: " + why;
    fill_places();
    if (place_.kind == PlaceKind::Own) fill_pieces();
    emit(Status);
}

size_t MusicTool::new_list(const std::string& name, bool with_chosen) {
    const size_t at = lists_.add(name);
    if (with_chosen) lists_.put(at, chosen());
    lists_changed("Made the playlist " + lists()[at].name + " with " + tracks(lists()[at].files.size()) + ".");
    return at;
}

void MusicTool::rename_list(size_t list, const std::string& name) {
    if (lists_.rename(list, name)) return lists_changed({});
    note_ = "Give the playlist a name that no other one has.";
    emit(Status);
}

void MusicTool::remove_list(size_t list) {
    if (list >= lists().size()) return;
    const std::string name = lists()[list].name;
    if (place_ == Place{PlaceKind::Own, static_cast<uint32_t>(list)}) pick_place(Place{});
    else if (place_.kind == PlaceKind::Own && place_.id > list) --place_.id;
    lists_.remove(list);
    lists_changed("Deleted the playlist " + name + ".");
}

void MusicTool::put_chosen(size_t list) {
    if (list >= lists().size()) return;
    const Files files = chosen();
    const size_t fresh = lists_.put(list, files);
    const std::string& name = lists()[list].name;
    lists_changed(fresh ? "Added " + tracks(fresh) + " to " + name + "."
                        : name + " has " + (files.size() == 1 ? "this track" : "these tracks") + " already.");
}

void MusicTool::take_picked() {
    if (place_.kind != PlaceKind::Own || picked_.empty()) return;
    const Files files(picked_.begin(), picked_.end());
    lists_.take(place_.id, files);
    lists_changed("Took " + tracks(files.size()) + " out of " + place_name() + ".");
}

void MusicTool::move_picked(bool up) {
    if (place_.kind != PlaceKind::Own || !lists_.move(place_.id, Files(picked_.begin(), picked_.end()), up)) return;
    column_ = Column::Order;
    lists_changed({});
}

// ------------------------------------------------------------------ saving --

MusicTool::Files MusicTool::chosen() const {
    Files out;
    for (size_t i = 0; i < view_.size(); ++i)
        if (picked_.empty() || picked_.contains(piece_file(i))) out.push_back(piece_file(i));
    return out;
}

/// "valleyday01 3 (192345)".
std::string MusicTool::plain_name(uint32_t file) const {
    const std::string id = "(" + std::to_string(file) + ")";
    const auto row = std::ranges::find(pieces_, file, &Piece::file);   // by the name its row has
    const Piece p = row != pieces_.end() ? *row : piece_of(file);
    if (!p.known) return id;
    const music::List& l = library_->lists[p.piece.list];
    return l.name + (l.files.size() > 1 ? " " + std::to_string(p.piece.place + 1) : "") + " " + id;
}

std::string MusicTool::file_name(uint32_t file) const {
    std::string ext;
    if (dat_.valid() && dat_.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
        if (const std::shared_ptr<Gw2Dat> d = dat_.get()) ext = host_.extension(*d, file);
    return wide_to_utf8(file_safe_name(utf8_to_wide(plain_name(file) + ext)));
}

void MusicTool::run_save(Files files, std::function<fs::path(size_t)> path, std::string where) {
    if (saving_ || files.empty() || !dat_.valid()) return;
    saving_ = true;
    note_ = "Saving " + tracks(files.size()) + "...";
    const ExportJob job = begin_export_job(ExportOwner::Music, "Saving music: " + place_name(), true);
    impl_->save = job;
    emit(Status);
    impl_->worker.run([this, job, files = std::move(files), path = std::move(path), where = std::move(where), dat = dat_, save = host_.save]() -> ToolWorker::Done {
        size_t done = 0;
        std::string why = "the archive did not open";
        if (const std::shared_ptr<Gw2Dat> d = dat.get()) {
            why.clear();
            job->next("Saving the tracks");
            for (size_t i = 0; i < files.size() && !job->cancelled(); ++i) {
                job->count(i, files.size(), "tracks");
                std::string error;
                try {
                    done += save(*d, files[i], path(i), error);
                } catch (const std::exception& e) {
                    error = e.what();
                }
                if (why.empty()) why = error;
            }
        }
        const bool cancelled = job->cancelled();
        job->finish();
        return [this, done, all = files.size(), cancelled, why, where] {
            saving_ = false;
            impl_->save.reset();
            if (done == all) note_ = "Saved " + tracks(done) + " to " + where + ".";
            else if (cancelled) note_ = "Stopped. " + format_count(done) + " of " + tracks(all) + " saved to " + where + ".";
            else note_ = format_count(all - done) + " of " + tracks(all) + " not saved: " + why;
            emit(Status);
        };
    });
}

void MusicTool::save_one(uint32_t file, const fs::path& path) {
    run_save({file}, [path](size_t) { return path; }, wide_to_utf8(path.wstring()));
}

void MusicTool::save_all(const Files& files, const fs::path& folder) {
    std::vector<std::wstring> names;
    const size_t digits = std::max<size_t>(2, std::to_string(files.size()).size());
    for (size_t i = 0; i < files.size(); ++i) {
        const std::string n = std::to_string(i + 1);
        names.push_back(file_safe_name(utf8_to_wide(std::string(digits - n.size(), '0') + n + " " + plain_name(files[i]))));
    }
    run_save(files, [folder, names = std::move(names)](size_t i) { return folder / names[i]; }, wide_to_utf8(folder.wstring()));
}

} // namespace castlemist::ui::shell
