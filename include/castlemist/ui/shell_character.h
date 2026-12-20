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
/// The preview is the combined character exactly as Export character writes it:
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

namespace castlemist::ui {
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
    };
    static constexpr int kLookTabs = 6;      ///< Face, Hair, Ears, Pattern, Face details, Beard
    static constexpr int kColours = 6;       ///< Skin, Hair, Hair 2, Eyes, Pattern, Glow
    static constexpr int kPatternTab = 3, kFaceDetailsTab = 4, kBeardTab = 5;
    static constexpr int kThumb = 112;       ///< a look picture's side, px
    /// How long the options rest before the preview is composed again.
    static constexpr unsigned kPreviewRestMs = 150;

    struct PieceRow {
        std::string slot, item, skin, dyes, status;
        std::vector<uint32_t> dye_rgb;   ///< the known dyes' colours, 0xRRGGBB
        bool ok = false;
    };
    /// One part of the composed character: what the export does with it, and why.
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
    struct SliderRow {
        std::string name;
        int percent = 50;
    };

    explicit RipperTool(HWND top);
    ~RipperTool();
    RipperTool(const RipperTool&) = delete;
    RipperTool& operator=(const RipperTool&) = delete;

    std::function<void(unsigned changes)> on_change;

    /// The classic dialog's first steps: the key store (questions over @p owner),
    /// the key list, the data-status warning.
    void start(HWND owner);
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
    bool busy() const { return busy_; }
    bool has_character() const;
    /// "Name - race gender profession", or "" before a character is fetched.
    std::string title() const;
    bool combine() const { return combine_; }
    bool preview_weapons() const { return preview_weapons_; }
    bool preview_busy() const { return preview_busy_; }
    const std::string& preview_note() const { return preview_note_; }
    ModelSurface* surface() { return surface_.get(); }
    /// How many previews were composed (the tests and the tour).
    unsigned previews_done() const { return previews_done_; }

    // ---- look
    const castlemist::character::CharacterLook& look() const { return look_; }
    bool look_dirty() const { return !(look_ == saved_look_); }
    int look_tab() const { return look_tab_; }
    /// The pictures of the tab on show: null while they render (options_pending()).
    const std::vector<castlemist::ripper::ImageRgba>* options() const;
    bool options_pending() const { return !pending_key_thumbs_.empty(); }
    bool options_have_none() const { return look_tab_ == kPatternTab || look_tab_ == kBeardTab; }
    /// The option chosen on the tab on show (-1: none).
    int option() const;
    std::vector<ColourRow> colours() const;
    /// The palette being picked from (-1: closed) and its cells (cell 0 = default).
    int palette_target() const { return palette_target_; }
    std::vector<PaletteCell> palette() const;
    std::vector<SliderRow> face_sliders() const;
    int glow_percent() const;
    /// 0 = not set, then Physique 1..N.
    std::vector<std::string> physiques() const;
    int physique() const { return look_.physique + 1; }

    // ---- actions
    void select_key(int row);
    void fetch_characters();
    void select_character(int row);
    void select_tab(int row);
    void select_piece(int row) { piece_ = row; }
    void open_model();
    void build_map();
    void set_combine(bool on) { combine_ = on; }
    /// Weapons in the preview as Export character places them (on), or none, as
    /// Export for VRChat writes the avatar (off).
    void set_preview_weapons(bool on);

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
    void set_face_slider(int index, int percent);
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

    std::unique_ptr<Impl> impl_;
    std::unique_ptr<ModelSurface> surface_;
    std::vector<std::string> key_names_, tab_names_;
    std::vector<PieceRow> pieces_;
    std::vector<PartRow> parts_;
    int key_ = -1, character_ = -1, tab_ = -1, piece_ = -1;
    std::string status_, preview_note_;
    bool busy_ = false, combine_ = false, preview_weapons_ = true, preview_busy_ = false;
    unsigned previews_done_ = 0;
    castlemist::character::CharacterLook look_, saved_look_;
    int look_tab_ = 0, palette_target_ = -1, physique_count_ = 0;
    std::string shown_key_thumbs_, pending_key_thumbs_;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);   ///< what outlives this tool asks it first
};

} // namespace castlemist::ui::shell
