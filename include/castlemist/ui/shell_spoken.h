/// @file
/// @brief Tools > Spoken lines: the window's model. Finds a spoken line by its words, says who says it,
///        plays it and saves it.
/// @ingroup ui
///
/// The lists and the search are castlemist/ui/shell_spoken_list.h; the archive is read through the
/// text pack's reader (castlemist/ui/shell_textpack.h). This holds the state between them: what is
/// read, asked for, picked and playing. Reading runs in the background, in three parts that each show
/// as soon as they are there: the texts, who says them, and which sounds play. The last two are kept
/// in a cache (Host::cache) and read again only after a game update.
///
/// No Slint here: the window (src/shell/spoken_window.cpp) reads the state after each on_change and
/// calls the actions. UI thread only.

#pragma once

#include "castlemist/media/audio_player.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_spoken_list.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

class SpokenTool {
public:
    /// What an on_change tells the window to read again. Top: the list is another one, show its start.
    enum Change : unsigned { Rows = 1, Marks = 2, Picked = 4, Status = 8, Languages = 16, Top = 32, Reveal = 64 };   ///< Reveal: scroll to the line picked

    /// The application around the window; the tests put their own.
    struct Host {
        std::function<std::string()> dat_path;             ///< "" while no archive is open
        std::function<std::string()> revision;             ///< the archive's, for the cache
        std::function<uint64_t()> archive;                 ///< changes when another archive is opened
        std::function<std::vector<uint32_t>()> scenes;     ///< the cutscene files
        std::function<std::filesystem::path(uint32_t language)> cache;   ///< the facts' file for the voices of a language
        std::function<void(uint32_t file)> open_file;      ///< in the main window
        /// Reads a voice's sound, on a worker. None: out of the open archive. (For the tests.)
        std::function<PackVoice(uint32_t voice, snd::Pcm&)> sound;
        std::function<bool(snd::Pcm&&)> play;
        std::function<bool()> playing;
        std::function<void()> stop;
        std::function<uint64_t()> player;                  ///< changes when another view takes the player
    };
    static Host app_host();

    struct Row {
        std::string line, who, voice;
        std::string length;          ///< "0:04"; "Encrypted" or "No sound" where nothing plays; "" while not known
        bool open = false;           ///< `line` is the text, not a reason
        bool known = false;          ///< `who` says who it is
        PackVoice state = PackVoice::None;
        bool checked = false;        ///< `state` is known
        bool playing = false;        ///< it plays, or is being read to play
    };
    /// Everything of the picked line.
    struct Detail {
        bool any = false;
        std::string line, who, voice;
        std::string who_note;        ///< what "Not named" and the like mean here; may be ""
        std::string sound;           ///< "Plays, 0:04", or why it can't be played
        std::string ids;             ///< the numbers, one a line
        bool open = false;           ///< the text can be copied
        bool plays = false, playing = false;
        bool has_file = false;       ///< the voice file can be opened
        std::string npc;             ///< what to search the NPC catalogue for; "": no NPC
    };

    explicit SpokenTool(Host host);
    ~SpokenTool();
    SpokenTool(const SpokenTool&) = delete;
    SpokenTool& operator=(const SpokenTool&) = delete;

    std::function<void(unsigned changes)> on_change;

    /// Reads the open archive, from the cache where there is one.
    void start();
    /// Shows @p list as if it had been read (the tests' way in).
    void show(SpokenList list, std::vector<std::string> languages);

    size_t count() const { return found_.size(); }
    Row row(int at) const;
    /// Place of the picked line in the list; -1: none, or the search dropped it.
    int picked() const { return place_of(picked_); }
    Detail detail() const;
    const SpokenList& list() const { return list_; }
    const std::vector<uint32_t>& found() const { return found_; }

    const SpokenQuery& query() const { return query_; }
    void search(SpokenQuery query);
    const std::vector<std::string>& languages() const { return languages_; }
    int language() const { return language_; }
    void set_language(int pick);

    void pick(int at);
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);
    /// Picks the line and plays it; the line that plays stops instead.
    void play(int at);
    /// Plays the lines on show one after another, from the picked one, or from the first.
    void play_all();
    bool playing_all() const { return all_; }
    /// Place of the line that plays, or is being read to play; -1: none on show.
    int playing_at() const { return place_of(playing_); }
    void stop();

    /// The picked line's numbers, for the clipboard: "text 12, voice 34, voice file 56".
    std::string ids_line() const;
    void open_voice_file();
    /// The name the picked line's sound is saved under, with its extension; "" when it can't be saved.
    std::string save_name() const;
    void save_picked(const std::filesystem::path& file);
    /// Saves every line on show that plays, each as a file in @p folder.
    void save_all(const std::filesystem::path& folder);
    /// How many lines on show play.
    size_t can_save() const { return shown_.plays; }

    /// What goes on, or how the last action went. "" when there is nothing to say.
    const std::string& status() const { return status_; }
    /// "291,419 lines, 5,565 with text, ...": of all lines, or of those on show.
    std::string counts() const;
    /// What the empty list says.
    std::string empty_text() const;
    /// The archive did not read.
    bool failed() const { return !error_.empty(); }
    bool reading() const { return reading_ != 0; }
    /// 0..1 of the reading; -1 where it counts nothing.
    float progress() const { return progress_; }
    /// What the last reading of the texts took, in ms.
    struct Times {
        double open = 0, scenes = 0, facts = 0, texts = 0;
    };
    const Times& times() const { return times_; }

private:
    static constexpr uint32_t kNone = UINT32_MAX;
    enum Part : unsigned { Texts = 1, Who = 2, Sounds = 4 };
    struct Impl;
    void emit(unsigned changes);
    void say(std::string s);
    int place_of(uint32_t row) const;
    void read_texts();
    void read_who();
    void check_sounds();
    void part_done(unsigned part);
    void use(SpokenList list, bool same_rows);
    void refill(bool top);
    void show_waiting();
    void play_row(uint32_t row);
    void next();
    void tick();
    void step_text();

    Host host_;
    std::unique_ptr<Impl> impl_;
    SpokenList list_;
    std::vector<uint32_t> found_;
    SpokenCounts all_counts_, shown_;
    SpokenQuery query_;
    std::vector<std::string> languages_;
    int language_ = 0;
    uint32_t picked_ = kNone, playing_ = kNone;
    bool all_ = false;          ///< the next line follows by itself
    bool sounding_ = false;     ///< the player has our line
    unsigned reading_ = 0;      ///< the parts still being read
    float progress_ = -1;
    Times times_;
    std::string status_, error_;
    FavoriteWait wait_;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);
};

} // namespace castlemist::ui::shell
