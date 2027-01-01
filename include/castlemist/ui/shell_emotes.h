/// @file
/// @brief Tools > Emotes and finishers behind the shell's window: all of them in two lists, and the one picked
///        played on a body with its effects and sounds.
/// @ingroup ui
///
/// Nothing is read before the window opens. One worker reads the content packs into a small table
/// (castlemist/skillfx/emote_book.h) and the moves of the ten bodies a player can have; another then looks which
/// creature has which move. The 3D view and the sounds are the Skill preview's (skill_stage.h, skill_sounds.h).
/// The window (src/shell/emotes_window.cpp) reads the state after each on_change and calls the actions.
/// No Slint here. UI thread only.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/core/job_progress.h"
#include "castlemist/skillfx/emote_show.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_mounts.h"
#include "castlemist/ui/shell_skills.h"
#include "castlemist/ui/skill_sounds.h"
#include "castlemist/ui/skill_stage.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_emotes.cpp

/// The ten bodies a player can have, two for each race: male, female.
inline constexpr size_t kEmoteBodies = 10;
const char* emote_body_name(size_t body);     ///< "Human female"
const char* emote_body_race(size_t body);     ///< "Human"
inline int emote_body_sex(size_t body) { return static_cast<int>(body % 2); }

/// What the archive gave.
struct EmoteContent {
    castlemist::skillfx::EmoteBook book;
    struct Texts {
        std::string says, says_to, unlock;    ///< as the game has them; "" = none, or a locked one
        bool for_players = false;             ///< it lies in the folder of the players' own
    };
    std::vector<Texts> texts;                 ///< by EmoteBook::emotes
    std::shared_ptr<const MountList> finishers;   ///< with names, by the item that gives them
    std::array<std::vector<uint64_t>, kEmoteBodies> moves;   ///< the clips of each body, sorted
    std::vector<castlemist::model::AnimFallback> fallbacks;
    std::vector<uint64_t> goes_round;         ///< whole clips the game's table of emotes has as going round, sorted
    std::string error;
};

/// Which creatures have which clip.
struct CreatureMoves {
    struct Has {
        std::vector<uint32_t> bodies;         ///< places in EmoteBook::bodies, one for each model
        uint8_t parts = 0;                    ///< bits: 1 whole, 2 start, 4 middle, 8 end
    };
    std::unordered_map<uint64_t, Has> of;     ///< by BookEmote::clip
    size_t models = 0;                        ///< looked at
};
/// @p moves the clips of a model file. @p step is called after each model.
CreatureMoves find_creature_moves(const castlemist::skillfx::EmoteBook& book, const std::function<std::vector<uint64_t>(uint32_t model)>& moves,
                                  const std::function<bool()>& stop = {});

/// A row. Emotes that play the very same clip with the same effects are one.
struct EmoteEntry {
    uint32_t id = 0;
    std::vector<uint32_t> ids;                ///< all of them, by number
    size_t at = 0;                            ///< in EmoteBook::emotes or finishers
    std::string name;
    bool by_clip = false;                     ///< the game has no name for it: these are the words of its clip's name
    std::string command;                      ///< "/drink"
    std::string about;
    std::string key;                          ///< what the search looks in, in lower case
    uint16_t bodies = 0;                      ///< a bit for each of the ten that has the clip
    bool for_players = false, goes_on = false, effects = false;
    bool stands_in = false;                   ///< the bodies play another clip for it, as the game does
    size_t creatures = 0;                     ///< how many models of creatures have the clip
    uint32_t icon = 0;
};
struct EmoteList {
    std::vector<EmoteEntry> emotes, finishers;   ///< by name, those named after a clip last
};
/// @p who null: the creatures are not looked through yet.
EmoteList list_emotes(const EmoteContent& content, const CreatureMoves* who);

enum class EmoteFilter : int { All, Players, Bodies, Creatures, Nobody, Effects, GoesOn };
inline constexpr size_t kEmoteFilters = 7;
const char* emote_filter_name(EmoteFilter filter);
bool emote_fits(const EmoteEntry& entry, EmoteFilter filter);
/// The places of the entries that fit; words, or a number.
std::vector<uint32_t> find_emotes(const std::vector<EmoteEntry>& all, EmoteFilter filter, const std::string& typed);

/// What the body and the models of the effects do and when, for the sounds of their clips.
std::vector<BodyClip> act_body_clips(const castlemist::skillfx::ActShow& act);

/// How much of an entry can be shown.
enum class EmoteShown : uint8_t { Whole, NoBody, NotAll, Nothing };
/// NotAll: some of its effects are of a kind the picture does not have.
EmoteShown how_much_shown(const EmoteContent& content, const EmoteEntry& entry, bool finisher);

// ---- the reading (shell_emotes_host.cpp), on a worker

struct ContentTreeSource;
/// @p known_name the names of the content map, by type and number; may be empty.
EmoteContent read_emote_content(ContentTreeSource& source, const std::string& dat_path,
                                const std::function<std::string(uint32_t type, uint32_t id)>& known_name, const std::function<bool()>& stop = {});
/// Opens some 2,700 models, on a few threads.
CreatureMoves read_creature_moves(const castlemist::skillfx::EmoteBook& book, const std::string& dat_path, const std::function<bool()>& stop = {});

// ---- the window's model

class EmoteTool {
public:
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Clock = 8, Stage = 16, Options = 32, Reveal = 64, Kinds = 128 };
    using Icon = ripper::ImageRgba;
    using Who = SkillTool::Who;

    struct SaveAsk {
        StageOrder order;            ///< an emote: the body and what it plays
        uint32_t model = 0;          ///< a finisher: its model's file
        bool fbx = false;
        std::string path, name;
        std::shared_ptr<void> hold;  ///< keeps the content map
    };
    struct Made {
        std::shared_ptr<ModelPreview> model;
        std::string why;             ///< why there is none
    };
    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        /// Gathered now, read on a worker. An empty function without an archive.
        std::function<std::function<std::shared_ptr<EmoteContent>(const std::function<bool()>& stop)>()> content;
        std::function<std::function<CreatureMoves(const castlemist::skillfx::EmoteBook&, const std::function<bool()>& stop)>()> creatures;
        std::function<void(HWND notify)> prepare;   ///< starts the content map
        std::function<bool()> map_ready;
        std::function<std::shared_ptr<void>()> hold_map;
        std::function<void(std::function<void()>)> post;              ///< runs it on the UI thread later; from any thread
        std::function<std::string(uint32_t creature)> creature_name;  ///< "" = none
        std::function<std::vector<Who>()> characters;                 ///< open in Character Creation; may be empty
        std::function<Who(size_t body)> person;                       ///< a plain one; while map_ready() only
        std::function<Who(uint32_t creature)> creature;
        std::function<Icon(Gw2Dat* dat, uint32_t file, int side)> picture;      ///< on a worker
        SkillSounds::Env sounds;                                      ///< without `open`: no sounds at all
        std::function<int()> volume;                                  ///< 0 to 100
        std::function<void(int)> set_volume;
        std::function<void(uint32_t file)> open_file;
        std::function<void(std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note)> open_made;
        std::function<Made(const SaveAsk& ask)> make;                 ///< the body with its move; on a thread
        std::function<std::string(const SaveAsk& ask, core::JobProgress& job)> save;   ///< the line to say; on a thread
    };
    /// Everything but `post` and `characters`, which the shell's window has.
    static Host app_host();

    struct Row {
        std::string name, about;
        bool finisher = false, for_players = false, effects = false, goes_on = false;
    };
    struct Part {
        double at = 0;               ///< seconds of the show
        std::string time, what;
        uint32_t file = 0;           ///< to open; 0 = none
        bool shown = true;
        bool plays = true;           ///< false: not here, but on the one who finishes
    };
    struct Info {
        bool any = false, finisher = false;
        std::string name, about, bodies, numbers;
        std::vector<std::string> notes;
        std::vector<Part> parts;
        WikiThing wiki;
    };

    explicit EmoteTool(Host host);
    ~EmoteTool();
    EmoteTool(const EmoteTool&) = delete;
    EmoteTool& operator=(const EmoteTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_row;            ///< its picture is there now
    std::function<void(StagePicture)> on_picture;

    void start();

    // ---- the lists
    bool finishers() const { return finishers_; }
    void set_finishers(bool on);
    EmoteFilter filter() const { return filter_; }
    void set_filter(EmoteFilter filter);
    const std::string& typed() const { return typed_; }
    void search(const std::string& typed);
    size_t count(bool finishers) const;                ///< of all
    size_t count_of(EmoteFilter filter) const;         ///< of the emotes
    size_t row_count() const { return rows_.size(); }
    Row row(size_t at) const;
    /// The picture of a finisher's row; null while it is read, without pixels when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const Icon* icon(size_t at, int side);
    int picked_row() const { return picked_row_; }
    void pick(int row);
    /// The emote or finisher with this number, in its list; the search and the filter go when they leave it out.
    void show(bool finisher, uint32_t id);
    std::optional<character::FavoriteThing> picked_thing() const;
    void show_favorite(const std::string& kind, int64_t id);
    const EmoteEntry* entry() const;
    std::shared_ptr<const EmoteList> list() const { return list_; }
    std::shared_ptr<const EmoteContent> content() const { return content_; }

    // ---- who does it
    std::vector<std::string> who_names() const;
    int who() const;
    void set_who(int who);
    void refresh_who();              ///< looks again at who is open in Character Creation

    // ---- playing
    const SkillClock& clock() const { return clock_; }
    void play(bool on);
    void again();
    /// A move that goes round: after this round its end part plays.
    void stop();
    bool can_stop() const;
    double bar_at() const, bar_total() const;
    void seek(double bar_seconds);
    void set_speed(float speed);
    bool sound() const { return sound_on_; }
    void set_sound(bool on);
    const SkillSounds* sounds() const { return sounds_.get(); }   ///< null before the first is shown
    int volume() const { return host_.volume ? host_.volume() : 0; }
    void set_volume(int volume);
    bool tick(double dt);            ///< the window's clock tick. True: go on ticking
    std::shared_ptr<const castlemist::skillfx::ActShow> act() const { return stage_ ? stage_->act() : nullptr; }

    // ---- the picture
    void resize(int width, int height);
    void turn(float dyaw, float dpitch);
    void zoom(float factor);
    void reset_camera();
    const SkillStageState& stage() const;
    void set_look(castlemist::render::WorldShading look);

    // ---- to the outside
    const Info& detail() const { return detail_; }
    void open_part(size_t at);
    bool can_save() const;
    bool working() const { return saving_ || opening_; }
    std::string save_name() const;
    void save(bool fbx, const std::string& path);
    void open_model();

    std::string status() const;
    std::string empty_text() const;
    bool reading() const { return reading_; }
    bool looking() const { return looking_; }          ///< through the creatures
    double read_ms() const { return read_ms_; }
    double look_ms() const { return look_ms_; }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void look_through();
    void list_again(bool keep_row);
    void find();
    void show_waiting();
    void timer(UINT_PTR id);
    void next_icons();
    const std::vector<EmoteEntry>& entries() const;
    std::vector<uint32_t> creatures_for(const EmoteEntry& entry) const;
    /// Who shows the entry picked: a place in people_ and after them a body, or a place in creatures_.
    void choose_who();
    int body_now() const;            ///< which of the ten shows it; -1 a creature
    std::optional<StageOrder> order() const;
    void open_stage();
    void stage_changed();
    void show_detail();
    void draw();
    uint32_t body_sounds() const;
    void new_act();
    SaveAsk ask() const;

    Host host_;
    std::shared_ptr<const EmoteContent> content_;
    std::shared_ptr<const CreatureMoves> moves_;
    std::shared_ptr<const EmoteList> list_;
    std::vector<uint32_t> rows_;
    bool finishers_ = false;
    EmoteFilter filter_ = EmoteFilter::All;
    std::string typed_, error_, said_;
    FavoriteWait wait_;
    std::optional<std::pair<bool, uint32_t>> want_;
    int picked_row_ = -1;
    uint32_t picked_ = 0;                 ///< its number; 0 = nothing
    bool picked_finisher_ = false;
    // who does it: what was chosen, and who has the move
    std::vector<Who> people_;
    int chosen_ = -1;                     ///< a place in who_names() when a person can do it; -1 = by itself
    int who_ = 0;
    std::vector<uint32_t> creatures_;     ///< of the entry picked, when no player's body has the move
    std::vector<std::string> creature_names_;
    std::string who_note_;
    bool stage_wanted_ = false, stopping_ = false, was_ready_ = false;
    std::shared_ptr<const castlemist::skillfx::ActShow> played_;   ///< whose sounds are read
    Info detail_;
    SkillClock clock_;
    double wall_ = 0;
    bool sound_on_ = true;
    unsigned content_seen_ = 0;
    // the camera
    float yaw_ = 0, pitch_ = 0, zoom_ = 1;
    bool turned_ = false;
    castlemist::render::WorldShading look_ = castlemist::render::WorldShading::InGame;
    int width_ = 0, height_ = 0;
    bool dirty_ = false, drawing_ = false;

    char_editor::RecentCache<Icon> icons_{256};
    int icon_side_ = 0;
    std::vector<uint32_t> wanted_icons_;
    std::unordered_map<uint32_t, size_t> shown_at_;   ///< by icon file
    uint64_t archive_ = 0;
    unsigned read_gen_ = 0;
    bool reading_ = false, looking_ = false, decoding_ = false, icon_timer_ = false, map_was_ready_ = false, saving_ = false, opening_ = false;
    double read_ms_ = 0, look_ms_ = 0;
    std::unique_ptr<SkillStage> stage_;
    std::unique_ptr<SkillSounds> sounds_;
    double sound_wait_ = 0;               ///< seconds the first start may still wait for them
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<Impl> impl_;          // last: its results use the rest
};

} // namespace castlemist::ui::shell
