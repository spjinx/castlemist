/// @file
/// @brief Tools > Mounts and more for the shell: the skins of mounts, gliders, jade bots, mail
///        carriers, magic doors, fishing rods, gathering tools and finishers in 3D, to dye, to move,
///        to sit on and to save.
///
/// The lists come from castlemist/format/collectibles.h and more_skins.h. Names, pictures, models,
/// dyes and riders are read on workers; one model is kept at a time.
#pragma once

#include "castlemist/character/favorites_store.h"
#include "castlemist/format/collectibles.h"
#include "castlemist/format/more_skins.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/riders.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_chat_links.h"
#include "castlemist/ui/skill_sounds.h"
#include "castlemist/ui/wiki_thing.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

struct Gw2Dat;
struct ModelPreview;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- pure --

/// The mounts first, in the order of collect::Mount.
enum class MountKind : uint8_t {
    Raptor, Springer, Skimmer, Jackal, Griffon, RollerBeetle, Skyscale, Warclaw, SiegeTurtle, Skiff, Other,
    Glider, JadeBot, MailCarrier, Door, FishingRod, Tool, Finisher
};
inline constexpr size_t kMountKinds = 18;
const char* mount_kind_name(MountKind kind);   ///< "Raptor", "Gliders"
const char* mount_kind_word(MountKind kind);   ///< "Raptor skin", "Glider"
/// Somebody sits on it or hangs from it.
bool mount_rideable(MountKind kind);

/// One skin of any of the kinds.
struct MountThing {
    MountKind kind = MountKind::Raptor;
    std::string use;                   ///< what a gathering tool is: "Axe"
    uint32_t id = 0;
    uint32_t about_text = 0, item = 0, icon = 0;
    std::vector<uint32_t> models;
    std::vector<uint64_t> clips;       ///< by model: the clip the game's effect plays; may be shorter
    std::vector<uint32_t> sounds;      ///< by model: the sound script the skin or its effect names, 0 = none; may be shorter
    std::array<collect::Dye, 4> dyes{};
    std::string no_model;              ///< why there is none
};
struct MountList {
    std::vector<MountThing> list;      ///< by kind, then by id
    std::vector<collect::Name> names;
    std::vector<std::string> keys;     ///< in lower case: the name and the kind
    std::unordered_map<uint32_t, collect::HeldModel> gliders;
};
/// What the packs gave, before it is one list.
struct MountContent {
    collect::Collectibles mounts;      ///< the mount skins and the gliders of these are used
    collect::MoreSkins more;
};
using MountNames = std::vector<collect::Name>;
/// @p names in the order of mount_things(); shorter: no names yet.
std::shared_ptr<const MountList> make_mount_list(const MountContent& content, MountNames names);
/// The names of make_mount_list()'s rows.
MountNames name_mounts(const MountContent& content, const cmap::TextSource& texts,
                       const std::function<std::string(uint32_t type, uint32_t id)>& known, const std::function<bool()>& stop);

inline constexpr int kEveryMountKind = -1, kAllMounts = -2;   ///< MountQuery::kind; else a MountKind
struct MountQuery {
    int kind = kAllMounts;
    LinkSearch search;
};
struct MountView {
    std::vector<uint32_t> rows;
    std::array<size_t, kMountKinds> kinds{};    ///< how many each choice at the left would show
    std::array<size_t, kMountKinds> models{};   ///< how many of them have a model
    size_t count(int kind) const;
    size_t with_model(int kind) const;
};
MountView view_mounts(const MountList& all, const MountQuery& query);

/// The word the favorites file has for a kind, and back. Every mount is a "mount-skin".
const char* mount_favorite_kind(MountKind kind);
/// The first kind with this word; nullopt for a word that is none of this window's.
std::optional<MountKind> mount_kind_of_favorite(const std::string& word);

struct MoveClip {
    std::string name;       ///< as the model has it
    float seconds = 0;
    uint64_t token = 0;     ///< its name token
};
/// Something the model does: one clip, or some that follow each other.
struct MountMove {
    std::string label;      ///< "Walk"
    std::string clip;       ///< the clips' names: "open04, open08"
    std::string group;      ///< "" for the main ones, else what the others go by
    std::vector<int> clips; ///< rows of the model's clips
    bool all_over = false;  ///< after the last one comes the first again; else the last one goes on
    float seconds = 0;
};
/// What a model of @p kind can do: the moves everybody knows first, then every other clip.
/// @p own: the clip the game's effect plays; it is a main one too.
std::vector<MountMove> mount_moves(MountKind kind, const std::vector<MoveClip>& clips, uint64_t own = 0);
/// Shorter clips are one still pose.
inline constexpr float kStillClip = 0.09f;

/// What @p move sounds like while it plays on and on, at least @p seconds long: what @p script starts by itself, which goes
/// on, and the sounds it has for the clips. Without clips: only the first.
struct MountHearing {
    ToHear what;
    double again = 0;       ///< at its end it goes on from here: a move that began does not begin again
};
MountHearing mount_hearing(const MountMove& move, const std::vector<MoveClip>& clips, uint32_t script, double seconds = 120);

// ---------------------------------------------------------------- tool --

class MountTool {
public:
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Side = 8, View = 16, Dyes = 32, Palette = 64, Moves = 128 };
    using Picture = ripper::ImageRgba;
    using Model = std::shared_ptr<const ModelPreview>;

    struct ModelAnswer {
        std::shared_ptr<ModelPreview> model;   ///< as the file has it
        std::string note;                      ///< why there is none
    };
    struct RiderAsk {
        uint32_t file = 0;
        bool glider = false;
        collect::HeldModel held;               ///< where a glider hangs
        int who = 0;                           ///< RiderWho
        std::optional<ripper::RiderWish> mine;
        Model model;
    };
    struct RiderAnswer {
        std::shared_ptr<const extract::RiderScene> scene;
        std::string note;                      ///< why there is none
    };
    struct SaveAsk {
        Model model;                           ///< with the dyes on show
        uint32_t file = 0;
        bool fbx = false;
        std::string path;                      ///< the .glb, or the folder the .fbx gets its folder in
        std::string name;
    };
    struct DyeCell {
        uint32_t id = 0, rgb = 0;
        std::string name;
    };
    using DyeChoices = std::array<std::optional<ripper::DyeChoice>, 4>;
    /// The skin the user has on show, with its dyes: what the walker on the map rides.
    struct Kept {
        MountKind kind = MountKind::Raptor;
        uint32_t id = 0, file = 0;             ///< the skin, and its model on show
        collect::HeldModel held;               ///< where a glider hangs
        DyeChoices dyes;
    };

    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;
        std::function<void(HWND notify)> prepare;   ///< starts the content map
        std::function<bool()> map_ready;
        std::function<uint64_t()> names_epoch;
        std::function<std::string(uint32_t type, uint32_t id)> known_name;       ///< on a worker; "" for none
        std::function<Picture(Gw2Dat* dat, uint32_t file, int side, bool model)> picture;   ///< of an icon or a model; on a worker
        std::function<ModelAnswer(Gw2Dat* dat, uint32_t file)> model;            ///< on a worker
        /// A copy of the model with these dyes; on a worker, with the content map held.
        std::function<std::shared_ptr<ModelPreview>(const ModelPreview& model, const DyeChoices& dyes)> dye;
        std::function<std::array<bool, 4>(const ModelPreview& model)> channels;  ///< which dyes show on it; on a worker
        std::function<std::string(Gw2Dat* dat, uint32_t text)> text;             ///< "" when locked; on a worker
        std::function<std::shared_ptr<void>()> hold_map;   ///< keeps the content map as it is while held
        std::function<std::vector<DyeCell>()> palette;     ///< every dye, in the order of the grid
        std::function<std::optional<uint32_t>(uint32_t color, uint32_t material)> swatch;   ///< 0xRRGGBB
        std::function<std::string(uint32_t color)> dye_name;
        std::function<RiderAnswer(Gw2Dat* dat, const RiderAsk& ask)> rider;      ///< on a worker
        std::function<std::optional<ripper::RiderWish>()> my_character;          ///< the one in Character Creation
        std::function<void(const Kept& kept)> keep;       ///< at every pick and dye of the user, once the model is there
        std::function<std::string(const SaveAsk& ask, core::JobProgress& job)> save;   ///< the line to say; on a thread
        std::function<void(uint32_t file)> open_file;
        std::function<void(std::shared_ptr<ModelPreview> model, const std::string& title, const std::string& note)> open_made;
        std::function<SkillSounds::Env()> sounds;          ///< of the archive that is open; empty: no sounds at all
        std::function<int()> volume;                       ///< 0 to 100
        std::function<void(int)> set_volume;
    };
    static Host app_host();

    struct SideRow {
        int kind = kEveryMountKind;
        std::string label;
        size_t count = 0;
        bool current = false;
        bool part = false;       ///< one of the mounts, under their head
    };
    struct Row {
        std::string name, number;
        bool locked = false;     ///< no open name
    };
    struct Picked {
        bool any = false;
        std::string title, line, about;
        std::string files;             ///< "Model file 123 · Icon file 456"
        size_t models = 0, model_at = 0;
        WikiThing wiki;
    };
    struct DyeSlot {
        bool there = false;      ///< the skin has a dye here
        bool shows = false;      ///< the model has a place for it
        bool set = false;        ///< another one than the game's own
        std::string name;
        uint32_t rgb = 0;
    };
    static constexpr size_t kPicturesKept = 600;

    explicit MountTool(Host host);
    ~MountTool();
    MountTool(const MountTool&) = delete;
    MountTool& operator=(const MountTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t at)> on_row;    ///< that row has its picture now
    std::function<void(int row)> on_shown;    ///< what show() asked for is in this row

    void start();
    /// Makes the 3D view, a child of @p top.
    void attach(HWND top);
    ModelSurface* surface() { return surface_.get(); }

    // The list.
    std::vector<SideRow> side() const;
    void pick_side(int kind);
    void search(const std::string& typed);
    size_t row_count() const { return view_.rows.size(); }
    Row row(size_t at) const;
    const MountThing* at(size_t row) const;
    /// The picture of a row on show; null while it is read, without pixels when it has none.
    /// All are read at most @p side pixels wide and high (picture_side.h); another side than before reads them again.
    const Picture* picture(size_t at, int side);
    int picked_row() const { return picked_row_; }
    void pick(int at);
    const Picked& picked() const { return picked_; }
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks one by its number, as soon as the list is read.
    void show(const std::string& favorite_kind, uint32_t id);
    void step_model(int by);

    // The 3D view.
    bool has_view() const { return surface_ && surface_->has_model(); }
    std::string view_text() const;
    void reset_view();
    /// After the view got its place: a new shape of the frame moves the camera, but not one the user turned.
    void view_placed();
    /// What is to know of the model on show.
    std::string view_note() const;
    const Model& model() const { return shown_; }

    // The dyes.
    const std::array<DyeSlot, 4>& dyes() const { return slots_; }
    bool can_dye() const;
    std::string dye_note() const;             ///< why there is nothing to dye
    int dye_slot() const { return slot_; }    ///< the one the palette dyes; -1: the palette is closed
    void open_dye_slot(int slot);
    const std::vector<DyeCell>& palette() const { return shown_palette_; }
    int palette_current() const;
    void set_dye_filter(const std::string& text);
    void pick_dye(int cell);
    void set_dye(int slot, uint32_t color);   ///< 0: the game's own
    void own_dyes();
    bool dyed() const;

    // The moves.
    const std::vector<MountMove>& moves() const { return moves_; }
    int move() const { return move_; }
    void pick_move(int at);
    bool playing() const { return playing_; }
    void set_playing(bool on);
    float move_time() const;                  ///< of the clip that plays, seconds
    float move_length() const;
    void seek(float seconds);                 ///< and stops there

    // The sounds.
    bool has_sounds() const { return sound_script() != 0; }   ///< the one on show has a sound script
    bool sound() const { return sound_on_; }
    void set_sound(bool on);
    int volume() const { return host_.volume ? host_.volume() : 0; }
    void set_volume(int volume);
    const SkillSounds* sounds() const { return sounds_.get(); }   ///< null before the first is read

    // The rider.
    static const std::vector<std::string>& rider_choices();   ///< by RiderWho
    bool can_ride() const;
    int rider() const { return who_; }
    void set_rider(int who);                  ///< kept from one skin to the next
    std::string rider_note() const;
    bool rider_on() const { return rider_scene_ != nullptr; }

    // To the outside.
    bool can_save() const { return shown_ && !waits_for_map_; }
    std::string save_name() const;            ///< a file name without an ending
    void save(bool fbx, const std::string& path);
    bool saving() const { return saving_; }
    void open_model();

    std::string status() const;
    std::string empty_text() const;
    bool busy() const { return reading_ || naming_ || loading_ || dyeing_ || seating_; }
    float progress() const;
    size_t pictures_waiting() const { return wanted_.size() + (drawing_ ? 1 : 0); }
    const MountList* all() const { return all_.get(); }
    struct Times {
        double list = 0, names = 0, model = 0, dye = 0, rider = 0;   ///< of the last of each, milliseconds
    };
    const Times& times() const { return times_; }

private:
    struct Impl;
    const MountThing* thing() const;
    DyeChoices choices() const;
    void emit(unsigned changed);
    void read();
    void name();
    void list();
    void timer(UINT_PTR id);
    void next_pictures();
    void take(int row, bool by_user);
    void keep();
    void show_picked();
    void load_model();
    void put_on_view(bool again);
    void redye();
    void fill_dyes();
    void fill_palette();
    void filter_palette();
    void find_moves();
    void play_step(size_t step);
    void watch_move();
    uint32_t sound_script() const;
    void read_sounds();
    void hear();
    void load_rider();
    void put_rider(bool fit);
    void fit_view();
    void put_camera();

    Host host_;
    std::shared_ptr<const MountContent> content_;
    std::shared_ptr<const MountList> all_;
    MountQuery query_;
    MountView view_;
    std::string typed_, error_, said_;
    std::optional<std::pair<std::string, uint32_t>> show_;   ///< waits for the list
    int picked_row_ = -1;
    int64_t picked_at_ = -1;       ///< in all_->list
    Picked picked_;
    bool model_by_hand_ = false;   ///< the user stepped to this model
    bool by_user_ = false;         ///< picked, stepped to or dyed by the user; else it is only the first of a list

    std::shared_ptr<const ModelPreview> pristine_, shown_;   ///< as the file has it; with its dyes
    std::string view_note_;
    struct Seen;
    std::unique_ptr<Seen> seen_;   ///< where the camera is
    bool waits_for_map_ = false;   ///< the colours on show are not the game's yet

    std::array<uint32_t, 4> chosen_{};     ///< by slot; 0: the game's own
    std::array<bool, 4> channels_{};
    std::array<DyeSlot, 4> slots_;
    int slot_ = -1;
    std::string dye_filter_;
    std::vector<DyeCell> palette_, shown_palette_;

    std::vector<MoveClip> clips_;  ///< of the model on show
    std::vector<MountMove> moves_;
    int move_ = -1;
    size_t step_ = 0;
    float last_time_ = 0;
    bool playing_ = true, watching_ = false;

    std::unique_ptr<SkillSounds> sounds_;
    RoundClock heard_;             ///< where the move is in what sounds_ plays
    double heard_total_ = 0, heard_again_ = 0;
    float heard_at_ = 0;           ///< in the clip
    double still_ = 0, still_ms_ = 0;   ///< seconds a still pose stands there; when that was counted
    bool sound_on_ = true, hearing_ = false;

    int who_ = 0;
    std::optional<ripper::RiderWish> mine_;
    std::shared_ptr<const extract::RiderScene> rider_scene_;
    std::string rider_note_;

    char_editor::RecentCache<Picture> pictures_{kPicturesKept};
    int side_ = 0;                                     ///< of the pictures
    std::vector<uint32_t> wanted_;                     ///< in all_->list; the newest last
    std::unordered_map<uint32_t, size_t> shown_at_;    ///< where the grid last asked for it
    Times times_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, name_gen_ = 0, model_gen_ = 0, dye_gen_ = 0, rider_gen_ = 0, text_gen_ = 0;
    size_t packs_total_ = 0;
    bool reading_ = false, naming_ = false, loading_ = false, dyeing_ = false, seating_ = false, saving_ = false;
    bool drawing_ = false, picture_timer_ = false, map_was_ready_ = false;
    std::unique_ptr<ModelSurface> surface_;
    std::shared_ptr<ContentTreeSource> source_;
    std::unique_ptr<Impl> impl_;   // last: its results use the rest
};

/// From now on what is picked is not kept for the Map Window of other runs: a picture tour.
void mounts_of_this_run();

} // namespace castlemist::ui::shell
