/// @file
/// @brief The NPC catalogue behind the shell's window: the catalogue, its search,
///        the two lists, the preview of the selected NPC, what it uses, what it says
///        and the actions.
/// @ingroup ui
///
/// The classic dialog (npc_dialog.cpp) and this share the catalogue
/// (castlemist::npc), its cache beside the content map's, the minipet names from
/// the public API, and npc::npc_model / npc::export_npc. What this adds:
///   - the preview: the selected NPC composed on a worker by npc::npc_model (the
///     body file, or the race body dressed from the NPC's look, exactly what Open
///     model shows and Export writes as body.glb) and drawn by a ModelSurface;
///   - the game's own names in every language it has, and one search for a name, a
///     number or words an NPC says (shell_npc_find.h);
///   - what the NPC uses (files, scenes, texts) and its voice lines, to read and to
///     play (shell_npc_facts.h, shell_textpack.h).
/// The last two follow the NPC Browser of Ridwan Hidayatullah's Castlemist (MIT).
///
/// No Slint here: the window (src/shell/tool_windows.cpp) reads the state after
/// each on_change and calls the actions. UI thread only.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/media/audio_player.h"
#include "castlemist/npc/catalogue.h"
#include "castlemist/ui/list_anchor.h"
#include "castlemist/ui/shell_npc_find.h"

namespace castlemist::ui {
class ModelSurface;
}

namespace castlemist::ui::shell {

class NpcTool {
public:
    /// What an on_change tells the window to read again.
    enum Change : unsigned { Groups = 1, Npcs = 2, Clips = 4, Status = 8, Preview = 16, Uses = 32, Lines = 64 };
    /// The two lists, for view_of and scroll().
    enum List { Creatures = 0, Npcs_ = 1 };

    /// The key of the first row, which holds every NPC found.
    static constexpr uint32_t kAllKey = 0;
    struct GroupRow {
        uint32_t key = 0;   ///< kAllKey, the body's model fileId, or a hash of its race
        std::string label;  ///< "All bodies", or npc::group_label and a name one of them has
        int npcs = 0;
    };
    struct NpcRow {
        uint32_t id = 0;
        std::string name, codename, race;
        int weapons = 0, skills = 0, lines = 0;
        bool named = false;  ///< `name` is a name, not "Locked (text 12)"
    };
    struct ClipRow {
        std::string name, group;
        float seconds = 0;
    };
    /// One thing the NPC uses.
    struct UseRow {
        std::string what;    ///< "Model", "Texture", "Scene", "Name"
        std::string note;    ///< what is known of it
        uint32_t file = 0;   ///< the file a click opens; 0: none
    };
    /// One line it says, or one said in a scene it is in.
    struct LineRow {
        std::string text;        ///< the words, or "Locked (text 12)"
        uint32_t text_id = 0;    ///< 0: not known
        uint32_t voice = 0;      ///< 0: it has no sound
        uint32_t scene = 0;      ///< the scene's file: who says it there is not known; 0: its own line
        PackVoice state = PackVoice::None;
        bool checked = false;    ///< `state` is known
        bool open = false;       ///< `text` holds the words
        bool found = false;      ///< the search's words are in it
    };

    /// How long the selection rests before its preview loads when it moved by the
    /// keyboard (the main list's own figure). A click loads at once.
    static constexpr unsigned kRestMs = 70;
    /// The most lines of scenes shown for one NPC.
    static constexpr size_t kMaxSceneLines = kMaxNpcSceneLines;

    /// @p top: the window the preview is a child of. Null: no preview surface (the
    /// headless tests); everything else works.
    explicit NpcTool(HWND top);
    ~NpcTool();
    NpcTool(const NpcTool&) = delete;
    NpcTool& operator=(const NpcTool&) = delete;

    std::function<void(unsigned changes)> on_change;
    /// Where a list stands on screen, asked just before its rows change, so the
    /// selection and the view stay on their entries (castlemist/ui/list_anchor.h).
    std::function<anchor::View(List)> view_of;
    /// Plays a decoded line; the tests put their own here (nothing sounds).
    std::function<bool(snd::Pcm&&)> play_sound = [](snd::Pcm&& pcm) { return snd::play_decoded(std::move(pcm)); };

    /// Loads the catalogue: the content map first, then the cache or a build; then the
    /// names, lines and scenes, from their cache or from the game file.
    void start();
    /// Shows @p catalogue as if it had been loaded (the tests' way in).
    void set_catalogue(npc::Catalogue catalogue);
    /// Shows @p facts, @p voices and @p words as if they had been read (the tests' way in).
    void set_facts(NpcFacts facts, NpcVoices voices, NpcWords words, std::vector<std::string> languages);

    const std::vector<GroupRow>& groups() const { return groups_; }
    /// The NPC list's rows, made when asked for: there can be all of them.
    size_t npc_count() const;
    NpcRow npc_row(int row) const;
    const std::vector<ClipRow>& clips() const { return clips_; }
    const std::vector<UseRow>& uses() const { return uses_; }
    const std::vector<LineRow>& lines() const { return lines_; }
    int group() const { return group_; }
    int npc() const { return npc_; }
    int clip() const { return clip_; }
    /// The line that plays or is being read; -1: none.
    int line() const { return line_; }
    /// What the lines list says when it has no rows.
    std::string lines_note() const;
    /// The search found the selected NPC by a line it says, not by its name or number.
    bool found_by_line() const;
    /// The scroll offset the last change of @p list asks for (pixels from the top).
    int64_t scroll(List list) const { return scroll_[list]; }
    const std::string& status() const { return status_; }
    /// A catalogue build, a names fetch or an export is running.
    bool busy() const { return busy_ > 0; }
    /// The names, lines and scenes are being read.
    bool reading() const { return reading_; }
    bool preview_busy() const { return preview_busy_; }
    /// Under the preview: what it shows, or why it shows nothing.
    const std::string& preview_note() const { return preview_note_; }
    /// The NPC the preview shows or is loading (0: none).
    uint32_t preview_id() const { return preview_id_; }
    ModelSurface* surface() { return surface_.get(); }
    const npc::NpcRecord* current() const;

    void set_filter(const std::string& text);
    /// Only NPCs with a name.
    void set_named_only(bool on);
    bool named_only() const { return named_only_; }
    /// The languages the game file has texts in; empty until they are read.
    const std::vector<std::string>& languages() const { return languages_; }
    int language() const { return language_; }
    void set_language(int pick);
    void select_group(int row);
    /// @p at_once: a click; otherwise the preview waits for kRestMs of rest.
    void select_npc(int row, bool at_once);
    /// Plays clip @p row in the preview; the clip playing stops (back to rest).
    void play_clip(int row);
    /// Opens the file of a row of uses() in the main window.
    void open_use(int row);
    /// Plays a line; the line that plays stops.
    void play_line(int row);
    void open_model();
    /// Export and Export to Unity keep the body parts an NPC's armor covers (on unless turned off).
    bool whole_body() const { return whole_body_; }
    void set_whole_body(bool on);
    /// Why Export cannot start now ("" when it can): asked before the folder chooser opens.
    std::string export_blocker() const;
    void export_to(const std::wstring& folder);
    /// Export to Unity...: the selected NPC into the Unity project (unity_export.h); questions
    /// and the message after it belong to @p owner.
    void export_unity(HWND owner);
    void fetch_names();

private:
    bool whole_body_ = true;
    struct Impl;
    void emit(unsigned changes);
    void set_status(std::string s);
    void begin_build(bool use_cache);
    void begin_facts();
    void read_words();
    void rebuild_finder();
    void use_finder(std::shared_ptr<const NpcFinder> finder);
    void refill();
    void show_counts();
    void request_preview(bool at_once);
    void load_preview();
    void fill_clips();
    void fill_uses();
    void fill_lines();
    void check_lines();
    void stop_line();
    const NpcFinder::Row* current_row() const;

    std::unique_ptr<Impl> impl_;
    std::unique_ptr<ModelSurface> surface_;
    std::vector<GroupRow> groups_;
    std::vector<ClipRow> clips_;
    std::vector<UseRow> uses_;
    std::vector<LineRow> lines_;
    std::vector<std::string> languages_;
    int group_ = -1, npc_ = -1, clip_ = -1, line_ = -1, language_ = 0;
    int64_t scroll_[2] = {0, 0};
    std::string status_, preview_note_, filter_;
    int busy_ = 0;
    bool preview_busy_ = false, named_only_ = false, reading_ = false;
    uint32_t preview_id_ = 0;
    std::shared_ptr<int> life_ = std::make_shared<int>(0);   ///< what outlives this tool asks it first
};

} // namespace castlemist::ui::shell
