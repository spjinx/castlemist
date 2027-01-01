/// @file
/// @brief Tools > Music player behind the shell's window: the maps and playlists, the pieces of the
///        one picked, what plays, and saving pieces as sound files.
/// @ingroup ui
///
/// The library (castlemist/extract/music.h) is read once per archive on a thread of its own: the
/// playlists first, the maps a few seconds later, the lengths after that. The sound has its own
/// output (castlemist/media/music_player.h), so it goes on while the main window shows other
/// things; when a sound or a video starts there, the music pauses, and the other way round the
/// viewers' sound stops. Closing the window or the archive stops the music.
///
/// The window (src/shell/music_window.cpp) reads the state after each on_change and calls the
/// actions. No Slint here. UI thread only.
#pragma once

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/extract/music.h"
#include "castlemist/media/music_player.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/music_lists.h"

struct Gw2Dat;

namespace castlemist::ui::shell {

class MusicTool {
public:
    /// What an on_change tells the window to read again. Marks: the same rows, but what they say changed.
    enum Changed : unsigned { Places = 1, Pieces = 2, Playing = 4, Status = 8, Time = 16, Marks = 32 };

    struct Map {
        uint32_t file = 0;
        std::string name;                     ///< "Queensdale"; the developers' word when it has none
        bool named = false;
        std::vector<std::string> codenames;
    };
    using Files = std::vector<uint32_t>;
    using Lengths = std::unordered_map<uint32_t, float>;
    using LibraryPtr = std::shared_ptr<const music::Library>;

    /// What the tool asks of the app; the tests bring their own. Those with a Gw2Dat run on other threads.
    struct Host {
        std::function<std::string()> dat_path;                    ///< "" when no archive is open
        std::function<uint64_t()> archive;                        ///< moves when another one is opened
        std::function<void()> want_maps;
        std::function<std::vector<Map>()> maps;                   ///< empty until their names are read
        std::function<uint64_t()> maps_serial;                    ///< moves when those change
        std::function<std::string()> maps_status;                 ///< why they are not here
        std::function<bool()> maps_coming;                        ///< they are being read
        std::function<std::shared_ptr<Gw2Dat>(const std::string& path)> open;
        std::function<LibraryPtr(Gw2Dat&, const std::vector<music::MapFile>&, std::function<bool()> stop,
                                 std::function<void(LibraryPtr)> lists_ready, std::string& error)> read;
        std::function<Lengths(Gw2Dat&, const Files&, const std::atomic<bool>& stop)> lengths;
        std::function<std::shared_ptr<const snd::Pcm>(Gw2Dat&, uint32_t file, std::string& error)> decode;
        /// Writes the sound file as it is in the archive to @p path; without an extension it gets the right one.
        std::function<bool(Gw2Dat&, uint32_t file, std::filesystem::path path, std::string& error)> save;
        std::function<std::string(Gw2Dat&, uint32_t file)> extension;   ///< ".mp3"
        std::filesystem::path lists_file;
        std::function<std::string(const char* name)> setting;
        std::function<void(const char* name, const std::string& value)> keep_setting;
        std::function<void()> quiet_viewers;                      ///< the viewers' own sound and video stop
        std::function<void(std::function<void()> heard)> on_viewer_sound;   ///< {} takes it back
        std::function<double()> seconds;                          ///< a clock for the pauses; empty: the real one
    };
    static Host app_host();
    static std::string clock(double seconds);     ///< "3:07", "1:02:03"

    enum class PlaceKind { All, Elsewhere, Own, Map };
    struct Place {
        PlaceKind kind = PlaceKind::All;
        uint32_t id = 0;                      ///< Own: its place in lists(); Map: the map file
        bool operator==(const Place&) const = default;
    };
    struct PlaceRow {
        std::string name, count;
        bool heading = false;                 ///< a title over the rows that follow
        bool dim = false;
        bool quiet_night = false;             ///< the game starts no music there at night, for sure or likely
    };
    struct PieceRow {
        std::string name, kind, when, length, file_id;
        bool picked = false, playing = false;
        bool guess = false;                   ///< it is on this map by its name only
        bool missing = false;                 ///< the archive has no such piece (any more)
    };
    enum class Column : int { Order = -1, Name = 0, Kind = 1, When = 2, Length = 3, FileId = 4 };

    /// What plays, for the bar at the bottom.
    struct Now {
        bool any = false, playing = false, loading = false;
        std::string title;                    ///< "valleyday01 · 3 of 12"
        std::string line;                     ///< "Queensdale", or why it does not play
        bool error = false;
        double position = 0, duration = 0;
    };

    explicit MusicTool(Host host);
    ~MusicTool();
    MusicTool(const MusicTool&) = delete;
    MusicTool& operator=(const MusicTool&) = delete;

    std::function<void(unsigned changed)> on_change;

    void start();

    // ---- left: where from
    size_t place_count() const { return places_.size(); }
    PlaceRow place_row(size_t row) const;
    int place_at() const;                     ///< the row of the place picked, -1 when it is filtered away
    const Place& place() const { return place_; }
    std::string place_name() const;
    void pick_place(int row);
    void pick_place(const Place& place);
    void filter_places(const std::string& typed);
    const std::string& place_filter() const { return place_filter_; }

    // ---- right: the pieces
    size_t piece_count() const { return view_.size(); }
    PieceRow piece_row(size_t row) const;
    uint32_t piece_file(size_t row) const { return pieces_[view_[row]].file; }
    void filter_pieces(const std::string& typed);
    const std::string& piece_filter() const { return piece_filter_; }
    Column column() const { return column_; }
    bool ascending() const { return ascending_; }
    /// In an own playlist this puts the list itself in that order.
    void sort_by(Column column);
    /// A click on a row: alone, with Ctrl one more or less, with Shift all up to it.
    void pick(int row, bool ctrl = false, bool shift = false);
    void pick_all();
    size_t picked_count() const { return picked_.size(); }
    int current() const { return current_; }  ///< the row clicked last, -1
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    std::function<void(int row)> on_shown;    ///< a favorite was picked: that row
    std::string pieces_line() const;          ///< "96 tracks, 5:12:40"
    std::string empty_text() const;
    std::string status() const;
    bool busy() const { return reading_; }
    const LibraryPtr& library() const { return library_; }

    // ---- playing
    void play_row(int row);                   ///< that one, then the rest of the rows
    void play_all();
    void toggle();                            ///< play or pause; with nothing on, the row clicked last or the first
    void next();
    void previous();
    void seek(double seconds);
    void stop();
    Now now() const;
    int volume() const { return volume_; }    ///< 0 .. 100
    void set_volume(int percent, bool keep = true);
    bool shuffle() const { return queue_.shuffle(); }
    void set_shuffle(bool on);
    MusicRepeat repeat() const { return queue_.repeat; }
    void next_repeat();                       ///< off, all, one, off
    /// Pauses as in the game: after a piece it is quiet for as long as its list says, then the next one starts.
    bool pauses() const { return pauses_; }
    void set_pauses(bool on);
    bool sounds() const { return player_->state() == snd::MusicPlayer::State::Playing; }    ///< also the old piece while the new one loads
    bool leaving() const { return leaving_->state() == snd::MusicPlayer::State::Playing; }  ///< the last list's piece fades out

    // ---- own playlists
    const std::vector<MusicList>& lists() const { return lists_.all(); }
    /// A new one, with what is chosen() in it when @p with_chosen. Returns its place.
    size_t new_list(const std::string& name, bool with_chosen);
    void rename_list(size_t list, const std::string& name);
    void remove_list(size_t list);
    void put_chosen(size_t list);
    void take_picked();                       ///< out of the own list on show
    void move_picked(bool up);

    // ---- saving
    /// What is picked, or every row when nothing is.
    Files chosen() const;
    /// A file name for one piece, with its extension: "valleyday01 3 (192345).mp3".
    std::string file_name(uint32_t file) const;
    void save_one(uint32_t file, const std::filesystem::path& path);
    /// Every file of @p files into @p folder, numbered in this order.
    void save_all(const Files& files, const std::filesystem::path& folder);
    bool saving() const { return saving_; }

private:
    struct Impl;
    struct Piece {
        music::Piece piece;
        uint32_t file = 0;
        bool known = true;                    ///< the library has it
    };
    struct Row {
        std::optional<Place> place;           ///< none: a heading
        std::string name;
        bool named = true;
    };
    void emit(unsigned changed);
    void reset();
    void read();
    void read_lengths();
    void tick();
    void fill_places();
    void fill_pieces();
    void arrange();
    void show_waiting();
    void play_now(bool on_its_own);
    void advance(bool failed = false);
    void drop_loading();
    void set_levels();
    double clock_now() const;
    void lists_changed(const std::string& done);
    void run_save(Files files, std::function<std::filesystem::path(size_t)> path, std::string where);
    Piece piece_of(uint32_t file) const;
    std::string title_of(const Piece& p) const;
    std::string plain_name(uint32_t file) const;
    std::string map_name(uint32_t file) const;
    size_t lead_of(uint32_t piece) const;     ///< PlayQueue::set

    Host host_;
    uint64_t archive_ = 0, maps_serial_ = 0;
    std::string dat_path_;
    std::shared_future<std::shared_ptr<Gw2Dat>> dat_;
    std::vector<Map> maps_;
    LibraryPtr library_;
    Lengths lengths_;
    std::string error_, note_;
    FavoriteWait wait_;
    bool reading_ = false, waiting_for_maps_ = false, saving_ = false;

    std::vector<Row> places_;
    Place place_;
    std::string place_filter_, piece_filter_;
    std::vector<Piece> pieces_;
    std::vector<uint32_t> view_;              ///< places in pieces_
    std::set<uint32_t> picked_;               ///< file ids
    int current_ = -1;
    Column column_ = Column::Order;
    bool ascending_ = true;

    /// A piece of the queue, as its row had it, with what the game says of its list.
    struct Queued {
        std::string title;
        uint32_t list = UINT32_MAX;
        float volume = 1, fade_in = 0, fade_out = 0;
        float first_silence[2] = {0, 0}, silence[2] = {0, 0};
    };
    /// Two of them: when another list takes over, the old piece fades out while the new one starts.
    std::unique_ptr<snd::MusicPlayer> player_ = std::make_unique<snd::MusicPlayer>(), leaving_ = std::make_unique<snd::MusicPlayer>();
    PlayQueue queue_;
    std::vector<Queued> queued_;
    Queued on_;                               ///< what player_ has
    float leaving_volume_ = 1;                ///< of the list leaving_ is from
    bool pauses_ = false, quiet_held_ = false;
    double quiet_left_ = 0, quiet_seen_ = 0;  ///< seconds of a pause still to go, and when that was counted
    std::string from_;                        ///< the name of the place that plays
    std::string play_error_;
    bool loading_ = false;
    bool sounding_ = false;                   ///< the player was given a piece, and its end was not seen yet
    int fails_ = 0, volume_ = 80;
    unsigned play_gen_ = 0, read_gen_ = 0;

    MusicLists lists_;
    bool lists_ok_ = true;                    ///< false: the file is damaged and is left alone
    std::unique_ptr<Impl> impl_;              // last: its results use the rest
};

} // namespace castlemist::ui::shell
