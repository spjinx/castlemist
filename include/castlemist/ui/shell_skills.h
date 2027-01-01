/// @file
/// @brief Tools > Skill preview behind the shell's window: the skills to pick from, who does the skill, and the
///        clock that plays it.
/// @ingroup ui
///
/// Nothing is read before the window opens. A worker reads the content packs once into a small table
/// (castlemist/skillfx/skill_book.h) and gathers the names; every search runs on a worker too. The 3D view is
/// SkillStage, the sounds are SkillSounds. The window (src/shell/skill_preview_window.cpp) reads the state after each
/// on_change and calls the actions. No Slint here. UI thread only.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/format/content_map.h"
#include "castlemist/format/skill_search.h"
#include "castlemist/skillfx/skill_book.h"
#include "castlemist/ui/bar_page.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/creature_page.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/shell_builds.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/skill_sounds.h"
#include "castlemist/ui/skill_stage.h"
#include "castlemist/ui/wiki_thing.h"

namespace castlemist::ui::shell {

// ---- pure: tested in tests/test_ui_shell_skills.cpp

inline constexpr uint32_t kSkillType = 64, kCreatureType = 67;

/// A skill in the list.
struct SkillEntry {
    uint32_t skill = 0;
    uint32_t creature = 0;       ///< the one that has it; 0 = a player's or nobody's
    std::string name, about;     ///< "Guardian, greatsword 3"
    std::string key;             ///< what the search looks in: the name and `about`, in lower case
    uint16_t professions = 0;    ///< bit 0 Guardian ... 8 Revenant, as BookSlot::profession less one
    uint32_t weapons = 0;        ///< a bit per weapon type number
    bool facts_only = false;     ///< no named preview; show in searches only
    uint16_t order = 0;          ///< its place on the skill bar and in its chain
};
struct SkillList {
    std::shared_ptr<const skills::Table> facts;
    std::vector<SkillEntry> entries;   ///< by name
};
/// What the list needs to know of a name: "" when there is none or it is locked.
using ContentName = std::function<std::string(uint32_t type, uint32_t id)>;
/// @p professions: of a skill, as SkillEntry::professions. Skills without a name and those with nothing to play are
/// left out; a creature's have its name.
SkillList list_skills(const castlemist::skillfx::SkillBook& book, const ContentName& name,
                      const std::function<uint16_t(uint32_t skill)>& professions);

struct SkillQuery {
    enum Who : int { All = 0, Creatures = 10 };   ///< 1 to 9: a profession
    static constexpr int kAnyWeapon = 0, kNoWeapon = 1;   ///< then the weapons of skill_weapons()
    int who = All;
    int weapon = kAnyWeapon;
    std::string typed;    ///< words, an id or a chat link
    std::vector<std::string> filters;
    bool operator==(const SkillQuery&) const = default;
};
/// The weapons the box names, by weapon type number.
struct SkillWeapon {
    uint8_t type = 0;
    const char* name = "";
    char stance = 'w';           ///< the letter of its animations
    bool two_handed = false, off_only = false;
};
const std::vector<SkillWeapon>& skill_weapons();
const SkillWeapon* skill_weapon(uint8_t type);
const char* skill_profession(int profession);   ///< 1 to 9

/// The places in SkillList::entries that fit. A pasted link or an id finds its skill whatever the boxes say.
/// @p id: the skill asked for by number, also when the list does not have it; else 0.
std::vector<uint32_t> find_skills(const SkillList& list, const SkillQuery& query, uint32_t* id = nullptr, bool include_unlisted = false);

/// What goes into the hands for a skill.
struct SkillHands {
    int main = -1, off = -1;     ///< weapon type numbers; -1 = nothing of its own
    char stance = 'u';
};
SkillHands hands_for(const castlemist::skillfx::SkillBook& book, uint32_t skill, int profession);

/// Puts what @p form gives into the hands in place of the own weapons, and how the character stands with it. What the
/// files name no model for stays out.
void hold_form(StageOrder& order, const castlemist::skillfx::BarForm& form);
/// It holds something the files name no model for.
bool form_lacks_model(const castlemist::skillfx::BarForm& form);

/// The clock of the preview: seconds of the show.
struct SkillClock {
    double at = 0, total = 0;
    float speed = 1;
    bool playing = false, loop = true;
    static constexpr double kRest = 0.4;   ///< still time before it starts again
    /// Goes on by @p dt seconds of the wall clock. True when it jumped back to the start.
    bool step(double dt);
};

/// "0.8 s" for the time bar.
std::string skill_seconds(double s);

// ---- the window's model

/// Something to choose for the skill bar: a skill, a weapon skin.
struct BarRow {
    uint32_t id = 0;             ///< what choose_bar() and choose_skin() take
    std::string name, about;
    uint32_t icon_type = 0, icon = 0;   ///< for SkillTool::picture_of()
    bool now = false;
};

class SkillTool {
public:
    /// What an on_change tells the window to read again.
    enum Changed : unsigned { Rows = 1, Detail = 2, Status = 4, Clock = 8, Stage = 16, Top = 32, Options = 64, Page = 128, Reveal = 256, Bar = 512 };   ///< Reveal: scroll to the row picked
    using Icon = char_editor::WardrobeIcon;

    /// The one who does the skills.
    struct Who {
        std::string label;       ///< "Zojja from Character Creation"
        StageCaster caster;
    };
    /// What was read of an archive, for the next time the window opens. Some 40 MB; another archive replaces it.
    struct Kept {
        uint64_t archive = 0;
        std::shared_ptr<const castlemist::skillfx::SkillBook> book;   ///< null: nothing is kept
        std::shared_ptr<const castlemist::skillfx::CreatureMinds> minds;
        std::shared_ptr<const castlemist::skillfx::SkillBars> bars;
        std::unordered_map<uint32_t, std::string> bar_texts;
        std::shared_ptr<const skills::Table> facts;
        std::shared_ptr<const BuildTool::Data> builds;
    };
    /// What the tool asks of the app; the tests bring their own.
    struct Host {
        std::shared_ptr<Kept> kept;              ///< outlives the tool; without it every opening reads everything
        std::function<std::string()> dat_path;   ///< "" when none is open
        std::function<uint64_t()> archive;       ///< moves when another one is opened
        std::function<std::unique_ptr<ContentTreeSource>()> source;   ///< its content packs; null without one
        // Capture the archive entry now and read its animation times on the worker.
        std::function<std::function<skills::Times()>()> timing;
        std::function<void(HWND notify)> prepare;                     ///< starts the content map; @p notify when it is done
        std::function<bool()> map_ready;
        std::function<std::shared_ptr<void>()> hold_map;              ///< keeps the content map while a thread reads it
        std::function<void(std::function<void()>)> post;              ///< runs it on the UI thread later; from any thread
        std::function<uint64_t()> names_epoch;
        ContentName name;                                             ///< on a worker
        std::function<uint16_t(uint32_t skill)> professions;          ///< on a worker, while map_ready()
        std::function<std::vector<uint32_t>(uint32_t type, uint32_t id)> files;   ///< while map_ready() only
        std::function<Icon(Gw2Dat* dat, const std::vector<uint32_t>& files, int side)> read_icon;   ///< on a worker
        /// The characters that are open in the other windows, the best first; may be empty.
        std::function<std::vector<Who>()> characters;
        std::function<Who(const std::string& race)> plain_character;  ///< while map_ready() only; no race = a human
        std::function<Who(uint32_t creature)> creature;
        /// A plain weapon of a type for a hand; none when there is no such skin. While map_ready() only.
        std::function<std::optional<castlemist::character::ManifestPiece>(uint8_t type)> weapon;
        std::function<int(uint32_t skin)> weapon_type;                ///< -1: no weapon
        /// The skins of a weapon type, and one of them for a hand. While map_ready() only; may be empty.
        std::function<std::vector<uint32_t>(uint8_t type)> weapon_skins;
        std::function<std::optional<castlemist::character::ManifestPiece>(uint32_t skin)> weapon_of_skin;
        SkillSounds::Env sounds;                                      ///< without `open`: no sounds at all
        std::function<int()> volume;                                  ///< 0 to 100
        std::function<void(int)> set_volume;
        /// A picture of Tools > Builds by its file: of a trait, or the background of a line. On a worker; may be empty.
        std::function<Icon(Gw2Dat* dat, uint32_t file, int side)> build_picture;   ///< BuildTool::Host::picture
        /// What bar_to_text() gives, from one start to the next. Without them nothing is kept.
        std::function<std::string()> read_bar;
        std::function<void(const std::string&)> write_bar;
        std::function<void(uint32_t file)> open_file;
        std::function<void(uint32_t pack, uint32_t offset)> open_object;
    };
    /// Everything but `post`, `characters` and `open_object`, which the shell's window has.
    static Host app_host();

    struct Row {
        std::string name, about;
        uint32_t skill = 0, creature = 0;
    };
    struct Part {
        double at = 0;           ///< seconds of the show
        std::string time, what;  ///< "0.40 s"; "Effect on the main hand's weapon"
        uint32_t model = 0;
        bool shown = false;
        int hit = 0;             ///< in the chain, from 0
    };
    struct Info {
        bool any = false;
        std::string name, about;   ///< "Guardian, greatsword 1, 2, 3. Range 130."
        std::string who;           ///< "Done by: ..."
        std::vector<std::string> chain;      ///< the names of the hits, when there are more than one
        std::vector<std::string> notes;      ///< what is missing, a line each
        std::vector<Part> parts;
        WikiThing wiki;            ///< for the button to its page
    };

    explicit SkillTool(Host host);
    ~SkillTool();
    SkillTool(const SkillTool&) = delete;
    SkillTool& operator=(const SkillTool&) = delete;

    std::function<void(unsigned changed)> on_change;
    std::function<void(size_t row)> on_row;            ///< its picture is there now
    std::function<void(StagePicture)> on_picture;

    void start();

    // ---- the list
    const SkillQuery& query() const { return query_; }
    void search(SkillQuery query);
    size_t row_count() const { return rows_.size(); }
    Row row(size_t at) const;
    /// The picture of a row on show; null while it is read, without pixels when it has none.
    /// At most @p side pixels wide and high (picture_side.h).
    const Icon* icon(size_t at, int side);
    int picked_row() const { return picked_row_; }
    void pick(int row);
    void pick_skill(uint32_t skill, uint32_t creature = 0);
    uint32_t picked_skill() const { return skill_; }
    uint32_t picked_creature() const { return creature_; }
    /// What the star is of; nothing while nothing is picked.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the list is read (favorite_things.h). The search and the
    /// filters go when they leave it out.
    void show_favorite(const std::string& kind, int64_t id);

    // ---- what the skills do
    const skills::Skill* facts(uint32_t id) const;
    bool scanning() const { return scanning_; }
    void stop_scan();
    using Counts = std::map<std::string, std::pair<skills::Group, size_t>>;
    const Counts& counts() const { return counts_; }
    void compare(bool on);
    bool comparing() const { return comparing_; }
    uint32_t second() const { return second_; }
    std::string title(uint32_t id) const;

    // ---- who does it
    std::vector<std::string> who_names() const;        ///< the first is what is taken by itself
    int who() const { return who_; }
    void set_who(int who);
    /// Looks again at who is open in the other windows; who_changed() says whether that is worth it.
    void refresh_who();
    bool who_changed() const;
    bool is_creature() const { return creature_ != 0; }
    bool has_chain() const { return book_ && !creature_ && skill_ && book_->chain_of(skill_).size() > 1; }
    bool whole_chain() const { return whole_chain_; }
    void set_whole_chain(bool on);
    /// The effects as an enemy sees them, for the skills that have two looks.
    bool foe() const { return foe_; }
    void set_foe(bool on);
    bool has_two_sides() const;
    /// Every hit is a critical one, for the skills that show those another way.
    bool critical() const { return critical_; }
    void set_critical(bool on);
    bool has_critical() const;
    /// The circles you aim with on the ground, for the skills that have them.
    bool rings() const { return rings_; }
    void set_rings(bool on);
    bool has_rings() const;
    /// The camera shakes with the skill, as in the game. Off at first: it can make people feel sick.
    bool shake() const { return shake_; }
    void set_shake(bool on);
    bool has_shake() const;
    /// The race of the plain character ("Asura"); empty = a human. For the picture tour.
    void set_plain_race(const std::string& race);

    // ---- a creature's own page, in place of the list
    /// Opens it and plays @p skill (or kFightShow, kHideShow, kAppearShow); 0 = nothing yet.
    void open_creature(uint32_t creature, uint32_t skill = 0);
    void close_creature();
    /// Without a creature: the list is on show. Its rows are empty until the files are read.
    const CreaturePage& page() const { return page_; }
    int page_row() const;             ///< the row of the skill that plays now, -1 = none
    void play_page_row(int row);
    bool fighting() const { return skill_ == kFightShow && creature_ == page_.creature; }
    /// On: the fight goes on, or starts. Off: it stops and is back at its start.
    void watch_fight(bool on);
    void set_fight_rank(int rank);
    int fight_stage() const { return page_stage_; }   ///< a place in CreaturePage::stages
    void set_fight_stage(int stage);
    /// Goes on to the start of the next skill of the fight.
    void next_skill();
    /// "Halitosis", or "Runs closer": what the fight shows now.
    std::string fight_now() const;
    /// How far it sees and how far it goes from home, as rings on the ground.
    bool home_rings() const { return home_rings_; }
    void set_home_rings(bool on);

    // ---- the game's skill bar, in place of the list
    void open_bar();
    /// @p stays_closed: the user closed it, so it is not open the next time either.
    void close_bar(bool stays_closed = true);
    bool bar_open() const { return bar_open_; }
    bool bar_ready() const { return bar_open_ && bar_begun_ && bars_; }
    const BarPage& bar() const { return bar_; }
    /// What is chosen now; settled first: a weapon it cannot hold is changed for one it can.
    void set_bar_setup(castlemist::skillfx::BarSetup setup);
    /// Plays the skill of a place, or the next hit of its chain, and does what it does to the bar (a kit, an element).
    void press_bar(int place);
    int bar_place() const;            ///< the place that plays now, -1 = none
    void play_five();                 ///< the weapon skills one after the other
    bool playing_five() const { return skill_ == kFiveShow; }
    std::vector<BarRow> bar_choices(int place) const;   ///< of place 5 to 9
    void choose_bar(int place, uint32_t bar);
    static constexpr uint32_t kOwnSkin = 0, kPlainSkin = 0xFFFFFFFF;   ///< the character's own; a plain weapon
    std::vector<BarRow> bar_skins(bool off_hand) const;                ///< those with effects of their own first
    std::string bar_skin_name(bool off_hand) const;
    void choose_skin(bool off_hand, uint32_t skin);
    /// The three trait lines, as Tools > Builds shows them.
    std::vector<BuildTool::SpecLine> bar_lines() const;
    std::string bar_traits() const;                      ///< the names of the lines; "None"
    std::vector<BarRow> bar_line_choices(size_t line) const;
    void choose_line(size_t line, uint8_t spec);         ///< 0 empties it
    void click_bar_trait(size_t line, size_t at);        ///< a place in SpecLine::majors
    /// For picture_of(): the picture of a trait or a line by its file, and the background of a line.
    static constexpr uint32_t kFilePicture = 1, kBackPicture = 2;
    static uint32_t picture_key(uint32_t type, uint32_t id);   ///< one number for both
    /// The picture of a skill (64), a skin (66) or a file; null while it is read. A Bar change says that new ones are there.
    const Icon* picture_of(uint32_t type, uint32_t id, int side);

    // ---- playing
    const SkillClock& clock() const { return clock_; }
    void play(bool on);
    void to_start();
    void seek(double seconds);
    void set_speed(float speed);
    void set_loop(bool on);
    bool sound() const { return sound_on_; }
    void set_sound(bool on);
    int volume() const { return host_.volume ? host_.volume() : 0; }
    void set_volume(int volume);
    /// The window's clock tick, @p dt seconds after the last. True: go on ticking.
    bool tick(double dt);
    std::shared_ptr<const castlemist::skillfx::SkillShow> show() const { return stage_ ? stage_->show() : nullptr; }

    // ---- the picture
    void resize(int width, int height);
    void turn(float dyaw, float dpitch);
    void zoom(float factor);
    void reset_camera();
    const SkillStageState& stage() const;
    void set_look(castlemist::render::WorldShading look);

    const Info& detail() const { return detail_; }
    void open_part(size_t at);
    void open_skill_object();

    std::string status() const;
    std::string empty_text() const;
    bool reading() const { return reading_; }
    /// The number of skills in the list before a search.
    size_t all_count() const { return list_ ? list_->entries.size() : 0; }

private:
    struct Impl;
    void emit(unsigned changed);
    void read();
    void gather();
    void read_rest(std::shared_ptr<cntc::PackSet> packs, cmap::TextSource source);
    void scan(std::vector<std::shared_ptr<const cntc::Pack>> packs, cmap::TextSource texts);
    void list();
    void show_waiting();
    void timer(UINT_PTR id);
    void next_icons();
    StageOrder order_for(uint32_t skill, uint32_t creature);
    void open_stage();
    void stage_changed();
    void show_detail();
    void draw();
    void build_page();
    void replay();
    void show_own_detail();
    void end_own_show();
    void build_bar();
    void play_from_bar(uint32_t skill, int place);
    StageOrder bar_order(Who who);
    uint32_t bar_skin(bool off_hand) const;
    std::optional<castlemist::character::ManifestPiece> own_weapon(const castlemist::character::CharacterManifest& worn, bool off_hand, int type) const;
    static constexpr uint32_t kSkinIcon = 0x80000000, kFileIcon = 0x40000000, kBackIcon = 0x20000000;
    const Icon* want_icon(uint32_t key, int side);   ///< a skill's number, or another one's as picture_key() makes it
    const castlemist::skillfx::BarForm* bar_form() const;   ///< the kit or form that is on
    void show_form(uint32_t was);          ///< the character as it is now, when it is another one than @p was
    void begin_bar();
    void keep_bar();
    std::string hands_note() const;        ///< why nothing is seen in the hands; ""
    /// How far the camera has gone along with a creature that fights, inches.
    float followed(double seconds) const;

    Host host_;
    std::shared_ptr<const castlemist::skillfx::SkillBook> book_;
    std::shared_ptr<const castlemist::skillfx::CreatureMinds> minds_;
    CreaturePage page_;
    int page_rank_ = -1, page_stage_ = 0;   ///< -1: the creature's own rank
    bool home_rings_ = false;
    // the skill bar
    struct BarPlay {                       ///< what a click on it plays
        int place = 0;
        uint8_t main = castlemist::skillfx::kNoWeapon, off = castlemist::skillfx::kNoWeapon;
        bool water = false;
        uint32_t form = 0;
        std::array<uint32_t, 2> skins{};
        std::vector<uint32_t> skills;      ///< of "all five"
        bool operator==(const BarPlay&) const = default;
    };
    std::shared_ptr<const castlemist::skillfx::SkillBars> bars_;
    std::unordered_map<uint32_t, std::string> bar_texts_;   ///< names of specializations, pets and boons
    BarPage bar_;
    castlemist::skillfx::BarSetup bar_setup_;
    std::map<int, uint32_t> bar_skins_;    ///< by weapon type, + 256 for the off hand
    BarPlay bar_play_;
    std::vector<int> five_;
    int bar_place_ = -1;
    bool bar_open_ = false, bar_begun_ = false, from_bar_ = false;
    std::shared_ptr<const BuildTool::Data> builds_;   ///< the trait lines
    BarKept kept_;
    std::shared_ptr<const SkillList> list_;
    SkillQuery query_;
    std::shared_ptr<const skills::Table> facts_;
    Counts counts_;
    bool scanning_ = false, comparing_ = false;
    uint32_t second_ = 0;
    std::vector<uint32_t> rows_;          ///< places in SkillList::entries
    std::string error_;
    FavoriteWait wait_;
    bool reveal_ = false;                 ///< the list on its way scrolls to the row picked
    int picked_row_ = -1;
    uint32_t skill_ = 0, creature_ = 0;
    std::string skill_name_;
    std::vector<uint32_t> chain_;
    bool whole_chain_ = true, stage_wanted_ = false, foe_ = false, critical_ = false, rings_ = true, shake_ = false;
    std::string plain_race_;
    std::vector<Who> people_;             ///< the open characters, then the plain one when it is known
    int who_ = 0;
    std::string plays_;                   ///< who of them
    Info detail_;
    SkillClock clock_;
    double wall_ = 0;
    bool sound_on_ = true;
    unsigned content_ = 0;
    bool was_ready_ = false;
    // the camera
    static constexpr float kPitch = 0.18f;
    float yaw_ = 0, pitch_ = kPitch, zoom_ = 1;
    StageView view_{.aim = {}, .away = 0};   ///< away 0: to be set up
    float view_distance_ = 0, view_tall_ = 0, view_aspect_ = 0, extra_yaw_ = 0;
    castlemist::render::WorldShading look_ = castlemist::render::WorldShading::InGame;
    int width_ = 0, height_ = 0;
    bool dirty_ = false, drawing_ = false;

    char_editor::RecentCache<Icon, uint64_t> icons_{512};   ///< by sized_key()
    std::vector<std::pair<uint64_t, std::vector<uint32_t>>> wanted_icons_;
    mutable std::unordered_map<uint32_t, size_t> shown_at_;
    uint64_t archive_ = 0, epoch_ = 0;
    unsigned read_gen_ = 0, list_gen_ = 0;
    bool reading_ = false, naming_ = false, decoding_ = false, icon_timer_ = false, map_was_ready_ = false;
    std::unique_ptr<SkillStage> stage_;
    std::unique_ptr<SkillSounds> sounds_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::unique_ptr<Impl> impl_;          // last: its results use the rest
};

/// A person in a coat and leggings most players know. While the content map is there only.
SkillTool::Who plain_person(const std::string& race, bool female);

} // namespace castlemist::ui::shell
