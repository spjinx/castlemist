/// @file
/// @brief The armor sets behind the shell's window: the list with its search and
///        filters, the set on show, the body it is worn by, its dyes, the preview
///        and the exports.
/// @ingroup ui
///
/// The sets are castlemist::armor's (armor/sets.h), read from the shared content
/// map; what a set looks like on a race is armor::set_assembly, the same call the
/// CLI's armor-set-export makes, so the preview shows what an export writes.
///
/// Threads (armor/set_assembly.h): set_assembly runs here, on the UI thread, and
/// only while the content map is there and not being built. Reading the sets,
/// composing a preview and exporting run on workers that hold the content map's
/// reader guard until they are done. A newer choice replaces a queued preview and
/// drops the result of a running one.
///
/// No Slint here: the window (src/shell/tool_windows.cpp) reads the state after
/// each on_change and calls the actions. UI thread only.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "castlemist/ui/export_jobs.h"
#include "castlemist/armor/set_assembly.h"
#include "castlemist/armor/sets.h"
#include "castlemist/format/composite.h"
#include "castlemist/ripper/assemble.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/favorite_things.h"
#include "castlemist/ui/list_anchor.h"

namespace castlemist::ui {
class ModelSurface;
}

namespace castlemist::ui::shell {

class ArmorTool {
public:
    /// What an on_change tells the window to read again.
    enum Change : unsigned { Sets = 1, Page = 2, Dyes = 4, Status = 8, Preview = 16, Palette = 32, Icons = 64 };
    enum class Export {
        Character,   ///< body and armor in one .glb
        Pieces,      ///< a folder: body.glb and one .glb per piece
        VRChat,      ///< a folder: .glb, and .fbx with Blender
    };
    using Icon = char_editor::WardrobeIcon;
    /// The content map, as the tool needs it.
    enum class Map { Ready, Building, NeedDat, NeedIndex, InUse };

    static constexpr int kSlots = 7;      ///< the six land slots, then the aquatic helm
    static constexpr int kAquaticRow = 6;
    /// How long the selection rests before its preview loads when it moved by the keyboard.
    static constexpr unsigned kRestMs = 150;

    /// A set on a body: what a preview composes and an export writes.
    struct Work {
        armor::SetRequest request;
        armor::SetAssembly assembly;   ///< the pieces switched on only
        std::string dat_path;
        ExportJob job;                 ///< an export's line; null for the preview
    };
    struct Composed {
        std::shared_ptr<const ModelPreview> model;   ///< null: `error` says why
        std::string error;
        std::map<std::string, std::string> hidden;   ///< slot name -> "Under the Coat": worn, but another piece covers it
    };
    struct Written {
        bool ok = false;
        std::string message;   ///< for the status line, in plain words
    };
    /// What the tool asks the application for. The tests put their own in its place.
    struct Host {
        std::function<std::string()> dat_path;       ///< "" while no archive is open
        std::function<Map(HWND notify)> ensure_map;  ///< starts a build when there is no map
        std::function<bool()> map_ready;             ///< there, of this archive, and not being built
        std::function<Composed(const Work&)> compose;                                  ///< runs on a worker
        std::function<Written(const Work&, Export, const std::string& target)> write;  ///< runs on a worker
        std::function<void()> get_names;             ///< starts the download of the game's names
        std::function<bool()> getting_names;
        std::function<std::vector<uint32_t>(uint32_t skin)> icon_files;   ///< asked while map_ready() only
        std::function<Icon(Gw2Dat* dat, const std::vector<uint32_t>& files, int side)> read_icon;   ///< runs on a worker
        bool needs_view = true;                      ///< no preview without a 3D view
    };
    static Host app_host();

    struct SetRow {
        std::string name, weight;
        int pieces = 0;          ///< filled land slots; an aquatic helm alone counts as one
        bool code_name = false;  ///< no game name: the hidden code stands in
    };
    struct PieceRow {
        std::string slot, name;
        std::string note;         ///< why it is not on or not seen, or ""
        bool in_set = false, fits = false, on = false;
        int options = 0;          ///< how many pieces fit this slot
        uint32_t skin = 0;        ///< the skin named; 0: none
    };
    struct DyeRow {
        std::string name;
        uint32_t rgb = 0;
        bool set = false;    ///< false: each piece keeps its own dye
        bool used = false;   ///< a piece that is on has this channel
    };
    struct DyeCell {
        uint32_t id = 0, rgb = 0;
        std::string name;
    };

    /// @p top: the window the preview is a child of; null: no preview surface (the tests).
    explicit ArmorTool(HWND top, Host host = app_host());
    ~ArmorTool();
    ArmorTool(const ArmorTool&) = delete;
    ArmorTool& operator=(const ArmorTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    /// Where the list stands on screen, asked just before its rows change.
    std::function<anchor::View()> view_of;

    /// Reads the sets: the content map first (a build when there is none), then the groups.
    /// Also the window's "Try again" button.
    void start();
    /// Shows these sets as if they had been read (the tests' way in). @p comp: which race
    /// has which piece; null = every race has them all.
    void archive_changed();
    void set_catalogue(std::shared_ptr<const armor::Catalogue> sets, std::shared_ptr<const composite::Composite> comp);
    bool loaded() const;

    // ---- the list
    size_t set_count() const;
    SetRow set_row(size_t row) const;
    int row() const { return row_; }                   ///< of the set on show; -1: not in the list
    int64_t scroll() const { return scroll_; }
    /// "339 of 1,384 sets"; "" before they are read.
    std::string count_text() const;
    /// Why the list is empty.
    std::string empty_text() const;
    void set_filter(const std::string& text);
    /// armor::Light, Medium or Heavy; -1: every weight, town clothes too.
    void set_weight(int weight);
    int weight() const { return weight_; }
    void set_full_only(bool on);
    bool full_only() const { return full_only_; }
    const std::string& filter() const { return filter_; }
    /// @p at_once: a click; otherwise the preview waits for kRestMs of rest.
    void select_set(int row, bool at_once);
    /// The first row whose set has this name (any case) and weight (-1: any); -1: none listed.
    int find_row(const std::string& name, int weight = -1) const;
    /// What the star is of. A set has no number: the one kept is made of its key.
    std::optional<character::FavoriteThing> picked_thing() const;
    /// Picks a favorite again, as soon as the sets are read (favorite_things.h). The filters go
    /// when they leave it out; on_shown gets its row.
    void show_favorite(const std::string& kind, int64_t id);
    std::function<void(int row)> on_shown;

    // ---- the set on show
    const armor::ArmorSet* current() const;
    std::string title() const;   ///< "Draconic (Heavy)", "" with none
    const std::vector<PieceRow>& pieces() const { return pieces_; }
    /// The game's icon of the piece; null while it is being read, without pixels when it has none.
    const Icon* piece_icon(int row) const;
    /// They are read at most this many pixels wide and high (picture_side.h); another side than before reads them again.
    void set_icon_side(int side);
    void set_piece_on(int row, bool on);
    std::vector<std::string> piece_options(int row) const;
    int piece_option(int row) const;
    void choose_piece(int row, int option);
    /// Opens the piece's model in the main window.
    void open_piece(int row);

    // ---- the body
    static const std::vector<std::string>& races();
    int race() const { return race_; }
    void set_race(int index);
    bool female() const { return female_; }
    void set_female(bool on);
    /// "Default", then "Body type 1".. of the race.
    std::vector<std::string> body_types() const;
    int body_type() const { return physique_ + 1; }
    void set_body_type(int index);

    // ---- the dyes, kept from set to set
    const std::array<DyeRow, 4>& dyes() const { return dye_rows_; }
    /// The channel a click in the palette dyes; -1: the palette is closed.
    int dye_channel() const { return channel_; }
    void open_channel(int channel);
    const std::vector<DyeCell>& palette() const { return shown_dyes_; }
    /// The palette cell of the open channel's dye; -1: none.
    int palette_current() const;
    void set_dye_filter(const std::string& text);
    void pick_dye(int cell);
    /// Dyes @p channel with the dye @p color_id (armor::kDyeOwn: the pieces' own again).
    void set_dye(int channel, uint32_t color_id);
    void clear_dyes();
    bool dyed() const;

    // ---- preview, status, exports
    ModelSurface* surface() { return surface_.get(); }
    bool preview_busy() const { return preview_busy_; }
    const std::string& preview_note() const { return preview_note_; }
    unsigned previews_done() const { return previews_done_; }
    const std::string& status() const { return status_; }
    bool busy() const { return busy_ > 0; }
    bool names_missing() const;
    void get_names();

    /// Why an export cannot start now ("" when it can): asked before a chooser opens.
    std::string export_blocker(Export kind = Export::Pieces) const;
    /// "Draconic (Heavy) Human Male", as a file name.
    std::wstring file_name() const;
    /// What export_set() writes for this choice: the .glb, or the set's own folder in it.
    std::wstring export_target(Export kind, const std::wstring& chosen) const;
    /// @p target: the .glb, or the folder that gets the set's own folder.
    void export_set(Export kind, const std::wstring& target);

    /// The set on show as it goes to a preview or an export; nullopt when there is none, or
    /// while the content map is not there.
    std::optional<Work> work() const;

private:
    struct Impl;
    struct Entry;
    void emit(unsigned changes);
    void set_status(std::string s);
    void show_waiting();
    static int64_t id_of(const Entry& e);
    void load();
    void refill();
    void fill_page();
    void ask_icons();
    int icon_side_ = char_editor::CharWardrobe::kIconSide;
    void fill_dyes();
    void filter_dyes();
    void changed_look();
    void body_changed();
    void request_preview(bool at_once);
    void load_preview();
    const Entry* entry() const;
    const armor::SetSlot* slot_of(int row) const;
    int fit_count(const Entry& e, int race, bool female) const;
    std::string race_key() const;    ///< "HumanMale"
    std::string body_name() const;   ///< "Human Male"
    armor::SetRequest request() const;
    /// Every piece the body can wear, on or off, the aquatic helm too. Needs map_ready.
    armor::SetAssembly every_piece() const;

    std::unique_ptr<Impl> impl_;
    std::unique_ptr<ModelSurface> surface_;
    Host host_;
    FavoriteWait wait_;
    std::string filter_, dye_filter_, status_, preview_note_, why_empty_;
    std::string kept_key_, kept_variant_;   ///< the set on show in the archive before; "": none
    int weight_ = -1, row_ = -1, race_ = 2, wanted_race_ = 2, physique_ = -1, channel_ = -1, busy_ = 0;
    bool full_only_ = true, female_ = false, wanted_female_ = false, preview_busy_ = false, aquatic_ = false;
    int64_t scroll_ = 0;
    unsigned previews_done_ = 0;
    std::vector<PieceRow> pieces_;
    std::set<uint8_t> off_;                 ///< slots switched off
    std::map<std::string, std::string> hidden_;   ///< Composed::hidden of the preview on show
    std::map<uint8_t, uint32_t> choices_;   ///< slot -> another of its pieces
    std::array<uint32_t, 4> dye_ids_{};     ///< armor::kDyeOwn: the pieces' own
    std::array<DyeRow, 4> dye_rows_;
    std::vector<DyeCell> all_dyes_, shown_dyes_;
};

} // namespace castlemist::ui::shell
