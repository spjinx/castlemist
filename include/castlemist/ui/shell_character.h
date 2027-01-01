/// @file
/// @brief The Character Ripper behind the shell's window, with its key manager
///        and its look editor, and the preview of the character being ripped.
/// @ingroup ui
///
/// Three classic dialogs (character_dialog.cpp, character_keys_dialog.cpp,
/// look_dialog.cpp) over castlemist::character and castlemist::ripper; this is the
/// same code under the shell's windows. The key rules are the classic ones: keys
/// come from the app's key store (castlemist/character/key_source.h), the key of
/// a request in flight stays on the UI thread, and no key outlives the tool.
///
/// The preview is the combined character in its in-game look, as Export character writes it with "Hide body
/// under armor" on (off, the file also holds the covered body; part_row says so):
/// ripper::assemble_character_model with the options every export of this tool is
/// given (RipperTool::assembly_options), composed on the tool's worker and drawn
/// by a ModelSurface. It is not a second composition: which body parts an armor
/// piece hides, which weapons are placed and how dyes are baked is decided by
/// castlemist::ripper alone, for the preview as for the file. The look on show
/// is the look exported, saved or not (the classic exports read the saved look;
/// here what is seen is what is written).
///
/// No Slint here. UI thread only.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/character/fetch.h"
#include "castlemist/character/http.h"
#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ui/char_export.h"
#include "castlemist/ui/preview_controls.h"
#include "castlemist/ui/shell_photo.h"
#include "castlemist/ui/shell_dress.h"

namespace castlemist::ui {
class CharacterSounds;
class ModelSurface;
}

namespace castlemist::ui::shell {

/// Who answers the tool's requests to api.guildwars2.com: WinHTTP unless a test or
/// the screenshot tour put canned responses in its place ({} restores WinHTTP).
void set_ripper_http(std::function<std::unique_ptr<castlemist::character::HttpClient>()> factory);
/// Canned responses from @p dir, in the shape of tests/data/character (tokeninfo.json,
/// characters.json, core.json, equipmenttabs.json, items.json, skins.json, colors.json):
/// the account the tests and the screenshot tour rip from. Nothing goes online.
void use_ripper_fixture(const std::string& dir);

// ------------------------------------------------------------------- keys --

/// Manage keys: the named GW2 API keys of the protected store.
class KeysTool {
public:
    /// The one-time move of a plain key file into the store and the load of the
    /// store, with the classic dialog's message boxes over @p owner. False: there is
    /// nothing to edit (the move failed or the file cannot be read).
    static bool prepare(HWND owner);

    /// @p top: the window the key field is a child of (null: no field, the tests).
    explicit KeysTool(HWND top);
    ~KeysTool();
    KeysTool(const KeysTool&) = delete;
    KeysTool& operator=(const KeysTool&) = delete;

    std::function<void()> on_change;        ///< names, selection, name or message changed
    std::function<void()> on_keys_changed;  ///< the store was written (the Ripper refills its list)

    /// Whether a character read with a key that wears guild gear gets its guild's emblem from the web API. On
    /// unless turned off; kept.
    static bool ask_guild_emblem();
    static void set_ask_guild_emblem(bool on);

    std::vector<std::string> names() const;
    int selected() const { return selected_; }
    const std::string& name() const { return name_; }
    const std::string& message() const { return message_; }
    bool shown() const { return shown_; }

    void select(int row);
    void set_name(const std::string& name) { name_ = name; }
    void show_key(bool on);
    void save();
    void rename();
    /// Asks first (message()), removes when called again for the same key.
    void remove();

    /// The key field: a native password field, so that a key is never a string of
    /// the UI toolkit. The window places it over its placeholder.
    void place_field(const RECT& r);
    void hide_field();
    void set_field_colors(uint32_t background_rgb, uint32_t text_rgb);
    void focus_field();
    HWND field() const;
    /// Puts @p text in the field (the tests and the tour; the user types).
    void set_field_text(const std::wstring& text);

private:
    struct Impl;
    bool persist();
    void say(std::string message);
    std::unique_ptr<Impl> impl_;
    int selected_ = -1;
    std::string name_, message_, remove_asked_;
    bool shown_ = false;
};

// ----------------------------------------------------------------- ripper --

class RipperTool {
public:
    enum Change : unsigned {
        Keys = 1, Characters = 2, Pieces = 4, Status = 8, Preview = 16, Look = 32, Options = 64, Palette = 128,
        View = 256,   ///< the View page: armor on show, light, clips, pose
    };
    static constexpr int kLookTabs = 6;      ///< Face, Hair, Ears, Pattern, Face details, Beard
    static constexpr int kColours = 6;       ///< Skin, Hair, Hair 2, Eyes, Pattern, Glow
    static constexpr int kPatternTab = 3, kFaceDetailsTab = 4, kBeardTab = 5;
    static constexpr int kThumb = 112;       ///< a look picture's side until set_look_side() says another, px
    /// How long the options rest before the preview is composed again.
    static constexpr unsigned kPreviewRestMs = 150;

    struct PieceRow {
        std::string slot, item, skin, dyes, status;
        std::vector<uint32_t> dye_rgb;   ///< the known dyes' colours, 0xRRGGBB
        bool ok = false;
    };
    /// One part of the composed character: what Export character (one file) does with it, and why. The
    /// picture leaves out what armor covers; the file keeps it unless hide_covered() is on.
    struct PartRow {
        std::string name, status, reason;
    };
    struct ColourRow {
        std::string label, name;
        uint32_t rgb = 0;      ///< as the swatch shows it (a glow is shown lit)
        bool set = false;      ///< false: the default (no colour picked)
        bool usable = false;   ///< the race has a palette for it and the content map is there
    };
    struct PaletteCell {
        uint32_t id = 0;       ///< 0: the default
        uint32_t rgb = 0;
        std::string name;
        bool selected = false;
    };
    /// One clip of the preview's moves.
    struct ClipRow {
        std::string name;
        float seconds = 0;
    };
    struct SliderRow {
        std::string name;
        std::string group;     ///< the game's heading ("Eyes") and its name for it there
        std::string label;
        int percent = 50;
        std::string note;      ///< why it does nothing on the character on show ("" when it works)
    };

    explicit RipperTool(HWND top);
    ~RipperTool();
    RipperTool(const RipperTool&) = delete;
    RipperTool& operator=(const RipperTool&) = delete;

    std::function<void(unsigned changes)> on_change;

    /// The classic dialog's first steps: the key store (questions over @p owner),
    /// the key list, the data-status warning.
    void start(HWND owner);
    void archive_changed(bool another);   ///< another archive is open, or its index came or went
    /// The key store was changed elsewhere (Manage keys).
    void reload_keys();

    // ---- state
    const std::vector<std::string>& keys() const { return key_names_; }
    int key() const { return key_; }
    const std::vector<std::string>& characters() const;
    int character() const { return character_; }
    const std::vector<std::string>& tabs() const { return tab_names_; }
    int tab() const { return tab_; }
    const std::vector<PieceRow>& pieces() const { return pieces_; }
    int piece() const { return piece_; }
    const std::vector<PartRow>& parts() const { return parts_; }
    const std::string& status() const { return status_; }
    bool busy() const { return busy_ || exporter_->busy(); }
    bool has_character() const;
    /// "Name - race gender profession", or "" before a character is fetched.
    std::string title() const;
    bool combine() const { return exporter_->combine(); }
    /// "Hide body under armor": the one-file export leaves out what the picture does.
    bool hide_covered() const { return exporter_->hide_covered(); }
    bool preview_weapons() const { return preview_weapons_; }
    bool preview_busy() const { return preview_busy_; }
    const std::string& preview_note() const { return preview_note_; }
    ModelSurface* surface() { return surface_.get(); }
    /// Free, or one of the game's cameras.
    CharacterView::Camera camera() const { return view_->camera(); }
    void set_camera(CharacterView::Camera camera);
    /// How many previews were composed (the tests and the tour).
    unsigned previews_done() const { return previews_done_; }

    // ---- view (the View page; never exported)
    const preview::ArmorToggles& armor() const { return armor_; }
    /// Shows or takes off the armor in View slot @p index (preview_controls.h kArmorSlots):
    /// the preview is composed again without it, the body under it bare.
    void set_armor_shown(int index, bool on);
    void set_all_armor(bool on);
    /// An outfit put on by hand over the armor (the account does not say which one is worn): the
    /// preview and the exports wear it. outfits(): (id, name), by name; empty without a content map.
    std::vector<std::pair<uint32_t, std::string>> outfits() const;
    uint32_t outfit() const { return dress_->outfit(); }
    std::string outfit_name() const;
    void set_outfit(uint32_t id);   ///< 0 takes it off
    bool outfit_helm_shown() const { return dress_->outfit_helm(); }
    void show_outfit_helm(bool on);
    /// The parts of the back item on show that the game hides while it is worn. A shown one is in the preview and
    /// the exports; the choice goes with the skin and is not saved. @p row -1: all of them.
    std::vector<castlemist::ripper::BackPart> back_parts() const;
    void show_back_part(int row, bool on);
    const preview::Light& light() const { return light_; }
    void set_light(const preview::Light& light);
    /// The race's moves on the preview (its clips); off by default, as loading them is slow.
    bool preview_moves() const { return moves_ == Moves::All; }
    void set_preview_moves(bool on);
    const std::vector<ClipRow>& clips() const { return clips_; }
    /// Changes when clips() does (the window fills its list again then only).
    unsigned clips_version() const { return clips_version_; }
    const preview::Pose& pose() const { return pose_; }
    /// Plays clip @p row from the start (-1: the bind pose).
    void play_clip(int row);
    void bind_pose();
    /// Plays the race's idle; with no moves loaded, composes again with the idle clips alone first.
    void idle_pose();
    /// Play / pause the clip on show.
    void toggle_playing();
    /// Pauses on frame @p frame (30 a second) of the clip on show.
    void pause_on_frame(int frame);
    int frame_count() const;
    int frame() const;
    /// Plays what the clip passed since the last call, while the sounds are on (model_sounds.h): call it on
    /// every frame of a playing clip, and when the clip or the clothes change.
    void follow_sounds();
    void stop_sounds();
    std::string sound_note() const;
    /// The "Dress up" page. The preview and every export wear what it puts on.
    DressTool& dress() { return *dress_; }
    /// What the exports write: the character's manifest in the look of the Dress up page.
    castlemist::character::CharacterManifest dressed_manifest() const;
    /// The manifest the preview is composed from: the same, less the armor taken off.
    castlemist::character::CharacterManifest preview_manifest() const;
    /// The outfit the preview shows: none with the coat taken off.
    castlemist::character::WornOutfit preview_outfit() const;
    /// Asked to show the character on the Game 1:1 view (Character Creation): the shell opens
    /// that window and builds what the preview shows there, the armor and the outfit over it apart.
    std::function<void(const castlemist::character::CharacterManifest&, const castlemist::ripper::AssemblyOptions& look,
                       const castlemist::character::WornOutfit& outfit)>
        on_open_game11;
    void open_game11();
    /// What open_game11() would build, as a look in the closet of Character Creation (character/closet_store.h).
    /// It is named after the clothes, not after the character. False: the status line says why.
    bool add_to_closet();
    /// Photo mode's subject: the preview, and the same character with every move of the race.
    PhotoSource photo();

    // ---- look
    const castlemist::character::CharacterLook& look() const { return look_; }
    bool look_dirty() const { return !(look_ == saved_look_); }
    int look_tab() const { return look_tab_; }
    /// The pictures of the tab on show, each as high as look_side() and a pattern twice as wide: null until it is known
    /// how many there are. While they render (options_pending()) one that is not there yet is empty, or, after a change
    /// of colour or size, the one from before. on_option tells of each new one.
    const std::vector<castlemist::ripper::ImageRgba>* options() const;
    bool options_pending() const;
    std::function<void(int index)> on_option;
    /// How large the window draws them, px. Another size draws them again.
    int look_side() const { return look_side_; }
    void set_look_side(int side);
    /// The pictures in view (@p first on, @p count of them) are drawn before the others.
    void set_options_in_view(int first, int count);
    /// False: a crossed-out picture (this Gw2.dat has no model for it). It cannot be picked.
    bool option_available(int index) const;
    bool options_have_none() const { return look_tab_ == kPatternTab || look_tab_ == kBeardTab; }
    /// The option chosen on the tab on show (-1: none).
    int option() const;
    std::vector<ColourRow> colours() const;
    /// The palette being picked from (-1: closed) and its cells (cell 0 = default).
    int palette_target() const { return palette_target_; }
    std::vector<PaletteCell> palette() const;
    /// The game's face sliders for the character on show; empty until its preview is made.
    std::vector<SliderRow> face_sliders() const;
    /// How many times the preview's face took new slider values without being composed again.
    unsigned faces_posed() const { return faces_posed_; }
    /// A slider value is still on its way to the preview.
    bool face_busy() const;
    int glow_percent() const;
    /// Why the glow slider does nothing for the look on show ("" when it works).
    std::string glow_note() const;
    /// 0 = not set, then Physique 1..N, then the ones the game has with another skin too.
    std::vector<std::string> physiques() const;
    int physique() const;

    // ---- actions
    void select_key(int row);
    void fetch_characters();
    void select_character(int row);
    void select_tab(int row);
    void select_piece(int row) { piece_ = row; }
    void open_model();
    void build_map();
    void set_combine(bool on) { exporter_->set_combine(on); }
    void set_hide_covered(bool on);
    /// @p part as the parts table shows it, given what the picture's build reported.
    static PartRow part_row(const castlemist::ripper::AssemblyPart& part, bool hide_covered);
    /// Weapons in the preview as Export character places them (on), or none, as
    /// Export for VRChat writes the avatar (off).
    void set_preview_weapons(bool on);

    /// The exports (char_export.h), which Character Creation has too.
    CharacterExporter& exporter() { return *exporter_; }
    /// Why an export cannot start now ("" when it can): asked before a chooser opens.
    std::string export_blocker() const;
    /// The character's name as a file name.
    std::wstring file_name() const;
    void save_manifest(const std::wstring& path);
    void export_pieces(const std::wstring& folder);
    /// @p target: the .glb when combine() is on, else the folder the character's own
    /// folder goes into.
    void export_character(const std::wstring& target);
    void export_vrchat(const std::wstring& folder);
    /// Export to Unity...: the avatar with its GW2 moves into the Unity project
    /// (unity_export.h); questions and the message after it belong to @p owner.
    void export_unity(HWND owner);

    void set_look_tab(int tab);
    /// @p index: a picture of the tab on show (-1: none, where the tab has a none).
    void pick_option(int index);
    void open_palette(int which);
    void pick_colour(int cell);
    void set_glow(int percent);
    void set_physique(int index);
    /// @p final false: a step of a drag. The preview's face follows every step.
    void set_face_slider(int index, int percent, bool final = true);
    /// Every face slider back to the middle.
    void reset_face();
    void save_look();

    /// The options every export of this tool passes to castlemist::ripper, and the
    /// preview with them: the look on show, and no weapons for the VRChat avatar.
    castlemist::ripper::AssemblyOptions assembly_options(bool vrchat) const;

    /// Shows @p result as if it had been fetched (the tests' way in).
    void show_character(castlemist::character::FetchResult result);

private:
    struct Impl;
    void emit(unsigned changes);
    void set_status(std::string s);
    void set_busy(bool on);
    void fetch_character(std::optional<int> tab);
    void fetched();
    void fill_rows();
    void look_changed(const std::string& what, bool thumbs);
    /// @p quiet: the pictures are made ahead (a character was picked, the look page may not
    /// be on show): the status line is left alone unless they fail.
    void start_thumbs(bool quiet = false);
    void request_preview(bool at_once);
    void load_preview();
    void pose_face();
    void match_face_sliders();
    castlemist::ripper::AssemblyOptions preview_options() const;
    void fill_parts();
    castlemist::ripper::AssemblyOptions body_options() const;

    std::unique_ptr<Impl> impl_;
    std::shared_ptr<CharacterView> view_ = std::make_shared<CharacterView>();   // the surface's camera
    std::unique_ptr<ModelSurface> surface_;
    std::unique_ptr<CharacterSounds> sounds_;
    std::unique_ptr<DressTool> dress_;
    std::unique_ptr<CharacterExporter> exporter_;   // after impl_: its host reads that
    std::vector<std::string> key_names_, tab_names_;
    std::vector<PieceRow> pieces_;
    std::vector<PartRow> parts_;
    int key_ = -1, character_ = -1, tab_ = -1, piece_ = -1;
    std::string status_, preview_note_;
    bool busy_ = false, preview_weapons_ = true, preview_busy_ = false;
    unsigned previews_done_ = 0, faces_posed_ = 0;
    preview::ArmorToggles armor_;
    std::set<uint64_t> back_shown_;        ///< AssemblyOptions::back_parts for the skin back_skin_
    uint32_t back_skin_ = 0;
    preview::Light light_;
    preview::Pose pose_;
    std::vector<ClipRow> clips_;
    enum class Moves { None, Idle, All };   ///< which of the race's clips the preview carries
    Moves moves_ = Moves::None;
    bool want_idle_ = false;                ///< idle_pose() waits for the clips
    unsigned clips_version_ = 0;
    void fill_clips();
    bool play_idle();
    castlemist::character::CharacterLook look_, saved_look_;
    int look_tab_ = 0, palette_target_ = -1;
    std::vector<castlemist::ripper::BodyType> body_types_;
    std::vector<castlemist::ripper::BodyType> listed_types() const;
    std::string shown_looks_;               ///< the pictures on show: a key of Impl::looks
    int look_side_ = kThumb;
};

} // namespace castlemist::ui::shell
